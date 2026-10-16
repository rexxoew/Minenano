param(
    # The default run is the fast gate: the correctness tests that answer "did
    # this change break anything", in about a minute on a warm tree.
    #
    # -Deep adds the expensive correctness gates: whole-world generation
    # sweeps, the floating-structure census, the LOD streaming/temporal
    # contract, the reach census and the scripted player session. Their heavy,
    # independent runs execute in parallel (see Add-DeepTest / Invoke-DeepTests).
    #
    # -Audit adds the report-only instruments — the LOD2 prototype benchmark
    # and image/safety classification, and the BETA173 lighting/fog reports.
    # They measure and print; a change is not gated on them, and together they
    # are the single largest cost in the tree (LOD2 is default-OFF in
    # shipping). Run them when a report is wanted, not on every change.
    [switch]$Deep,
    [switch]$Audit
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the host game-logic checks.' }
# Compiler invocation with transient-flake retries. The Windows zig 0.13.0
# driver intermittently fails a healthy translation unit with a bare
# "error: Unexpected" (no diagnostic; the identical command passes on
# retry), in bursts that track real-time scanning of freshly written
# objects — environmental rather than a source break. Retry a failing
# compile several times with a backoff before calling it a build failure:
# a genuinely broken TU fails every attempt and still throws at the
# caller's LASTEXITCODE check below; test EXECUTION is never retried.
function Invoke-Zig {
    for ($attempt = 1; $attempt -le 5; ++$attempt) {
        & $zig.Source @args
        if ($LASTEXITCODE -eq 0) { return }
        if ($attempt -lt 5) { Start-Sleep -Milliseconds 1500 }
    }
}
& python (Join-Path $root 'tests\test_texture_atlas.py')
if ($LASTEXITCODE -ne 0) { throw 'Atlas crack-mask checks failed.' }
& python (Join-Path $root 'tests\test_visual_catalog.py')
if ($LASTEXITCODE -ne 0) { throw 'Visual-catalog checks failed.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null

# ---------------------------------------------------------------------------
# Per-step timing. The suite is long enough that "which step is slow" has to be
# answerable from its own output rather than by bisecting it. `Step` is called
# at the section boundaries; the final total is printed at the end.
# ---------------------------------------------------------------------------
$script:stepTotal = [System.Diagnostics.Stopwatch]::StartNew()
$script:lastStep = [System.Diagnostics.Stopwatch]::StartNew()
function Step {
    param([string]$Name)
    $ms = $script:lastStep.ElapsedMilliseconds
    $script:lastStep.Restart()
    # Write-Output, not Write-Host: the suite is usually run with stdout
    # redirected to a file, and Write-Host goes to the information stream,
    # which that redirect does not capture.
    Write-Output ("[{0,7} ms  total {1,6:N1} s] {2}" -f $ms,
                  ($script:stepTotal.Elapsed.TotalSeconds), $Name)
}

# ---------------------------------------------------------------------------
# Deferred parallel execution for the expensive Deep tests.
#
# The Deep tier is dominated by whole-world sweeps (worldgen integrity, the
# floating-structure census, the LOD2 cache) and the raycaster matrix. They are
# independent, single-threaded, and CPU-bound, so running several at once on a
# multi-core host is the cheapest way to shorten the tier without dropping a
# single check. Each deferred test gets its own working directory (run.cmd,
# stdout/stderr logs and a private MINENANO_SAVE_DIR) so no two can shadow each
# other's region files — the hermeticity rule the sequential runner enforces by
# hand.
# ---------------------------------------------------------------------------
$script:deepTests = New-Object System.Collections.ArrayList
function Add-DeepTest {
    param([string]$Name, [string]$Exe,
          [string[]]$Arguments = @(), [hashtable]$EnvVars = @{})
    $directory = Join-Path $testDir ("par\" + $Name)
    New-Item -ItemType Directory -Force -Path $directory | Out-Null
    # Every deferred test is isolated: its own save directory (region files are
    # keyed by seed and would otherwise shadow a sibling's) and the shared
    # $HOME the sequential tier uses for anything that ignores the override.
    $envEffective = $EnvVars.Clone()
    if (-not $envEffective.ContainsKey('HOME')) {
        $envEffective['HOME'] = $testDir
    }
    if (-not $envEffective.ContainsKey('MINENANO_SAVE_DIR')) {
        $envEffective['MINENANO_SAVE_DIR'] = $directory
    }
    [void]$script:deepTests.Add([pscustomobject]@{
        Name = $Name; Exe = $Exe; Args = $Arguments
        Env = $envEffective; Dir = $directory
    })
}

function Invoke-DeepTests {
    if ($script:deepTests.Count -eq 0) { return }
    $throttle = [Environment]::ProcessorCount
    if ($throttle -lt 2) { $throttle = 2 }
    if ($throttle -gt 6) { $throttle = 6 }
    Write-Output ("[deep] {0} test(s), up to {1} in parallel" -f `
                  $script:deepTests.Count, $throttle)
    $sweep = [System.Diagnostics.Stopwatch]::StartNew()
    $queue = New-Object System.Collections.Queue
    foreach ($t in $script:deepTests) { $queue.Enqueue($t) }
    $running = New-Object System.Collections.ArrayList
    $failures = New-Object System.Collections.ArrayList
    while ($queue.Count -gt 0 -or $running.Count -gt 0) {
        while ($running.Count -lt $throttle -and $queue.Count -gt 0) {
            $t = $queue.Dequeue()
            $cmdPath = Join-Path $t.Dir 'run.cmd'
            $lines = @('@echo off', ('cd /d "{0}"' -f $t.Dir))
            foreach ($k in $t.Env.Keys) {
                $lines += ('set "{0}={1}"' -f $k, $t.Env[$k])
            }
            $argLine = ($t.Args | ForEach-Object { '"' + $_ + '"' }) -join ' '
            $lines += ('"{0}" {1}' -f $t.Exe, $argLine)
            # Record the exit code to a file: Start-Process -PassThru does not
            # reliably surface ExitCode for a redirected child on PowerShell
            # 5.1, but the shell that ran the test knows it exactly.
            $lines += ('(echo %ERRORLEVEL%)>"{0}"' -f (Join-Path $t.Dir 'exit.txt'))
            Set-Content -Path $cmdPath -Value $lines -Encoding ASCII
            $out = Join-Path $t.Dir 'stdout.log'
            $err = Join-Path $t.Dir 'stderr.log'
            $p = Start-Process -FilePath $cmdPath -NoNewWindow -PassThru `
                -RedirectStandardOutput $out -RedirectStandardError $err
            [void]$running.Add([pscustomobject]@{
                Proc = $p; Task = $t; Out = $out; Err = $err
                Start = $sweep.Elapsed.TotalSeconds
            })
        }
        Start-Sleep -Milliseconds 200
        for ($i = $running.Count - 1; $i -ge 0; $i--) {
            if (-not $running[$i].Proc.HasExited) { continue }
            $running[$i].Proc.WaitForExit()
            $exitFile = Join-Path $running[$i].Task.Dir 'exit.txt'
            $code = -1
            if (Test-Path $exitFile) {
                $parsed = 0
                if ([int]::TryParse(
                        ((Get-Content $exitFile -ErrorAction SilentlyContinue) -join '').Trim(),
                        [ref]$parsed)) {
                    $code = $parsed
                }
            }
            $t = $running[$i].Task
            $elapsed = $sweep.Elapsed.TotalSeconds - $running[$i].Start
            if ($code -eq 0) {
                Write-Output ("  [ok]   {0,-34} {1,6:N1}s" -f $t.Name, $elapsed)
            } else {
                Write-Output ("  [FAIL] {0,-34} {1,6:N1}s (exit {2})" -f `
                              $t.Name, $elapsed, $code)
                [void]$failures.Add([pscustomobject]@{
                    Task = $t; Code = $code
                })
            }
            $running.RemoveAt($i)
        }
    }
    $sweep.Stop()
    Write-Output ("[deep] {0} test(s) finished in {1:N1}s" -f `
                  $script:deepTests.Count, $sweep.Elapsed.TotalSeconds)
    foreach ($f in $failures) {
        Write-Output ("--- {0} (exit {1}) stdout tail ---" -f `
                      $f.Task.Name, $f.Code)
        if (Test-Path $f.Task.Out) {
            Get-Content $f.Task.Out -Tail 40 | ForEach-Object { Write-Output $_ }
        }
        $errPath = Join-Path $f.Task.Dir 'stderr.log'
        if ((Test-Path $errPath) -and (Get-Item $errPath).Length -gt 0) {
            Write-Output ("--- {0} stderr tail ---" -f $f.Task.Name)
            Get-Content $errPath -Tail 40 | ForEach-Object { Write-Output $_ }
        }
    }
    if ($failures.Count -gt 0) {
        throw "$($failures.Count) deep test(s) failed."
    }
}

# ---------------------------------------------------------------------------
# Shared objects, built once.
#
# Every test binary used to be handed the full source list, so `game.c` was
# compiled 19 times, `worldgen.c` 22 times and `voxel_renderer.c` 10 times in a
# single run — about 200 translation-unit compiles where 14 would do. The
# eleven shared sources are now compiled once into two archives and every test
# links against the one it needs.
#
# Two archives, not one, because the testing flag reaches different files in
# each variant: game-side sources read it too (game.c's scripted stream clock),
# and platform/renderer sources expose the audio fill inspection and the
# testing hooks. Each variant therefore builds its own objects.
#
# Compilation is skipped when the object is newer than its source, so a second
# run after editing one file rebuilds one object and relinks.
# ---------------------------------------------------------------------------
$zigCcArgs = @('-target', 'x86_64-windows-gnu', '-O2', '-Wall', '-Wextra')
$includeArgs = @('-I', (Join-Path $root 'include'),
                 '-I', (Join-Path $root 'src\game'),
                 '-I', (Join-Path $root 'src\renderer'))
$gameSources = @('shapes', 'game', 'save', 'world', 'region_store', 'worldgen',
                 'lod', 'lod2', 'calib', 'mobs', 'farming', 'world_sim') |
    ForEach-Object { Join-Path $root "src\game\$_.c" }
$rendererSources = @('sky', 'voxel_renderer', 'mob_model') |
    ForEach-Object { Join-Path $root "src\renderer\$_.c" }
# The input tests link these; they are self-contained (their own headers plus
# string.h/stdio.h) and read no MINENANO_TESTING, so they share the game-side
# objects in both archive variants.
$platformSources = @('input_map', 'input_events', 'audio') |
    ForEach-Object { Join-Path $root "src\platform\rg_nano\$_.c" }

function Build-Object {
    param([string]$Source, [string]$Directory, [bool]$Testing)
    $object = Join-Path $Directory ((Split-Path -Leaf $Source) -replace '\.c$', '.o')
    # Header tracking: several version/registry constants live in headers
    # (MINENANO_WORLDGEN_VERSION, block/item enums), so a header-only bump
    # must rebuild every object that includes it. The old rule compared the
    # object against its own .c only, which left stale constants baked into
    # untouched objects — a worldgen bump then produced a mixed tree (save
    # stamping v7 while generation guarded v8) and phantom test failures.
    $headers = @()
    foreach ($dir in @((Join-Path $root 'src\game'),
                       (Join-Path $root 'src\renderer'),
                       (Join-Path $root 'src\platform\rg_nano'),
                       (Join-Path $root 'include'))) {
        if (Test-Path $dir) {
            $headers += Get-ChildItem -Path $dir -Filter *.h -File |
                ForEach-Object { $_.FullName }
        }
    }
    if (Test-Path $object) {
        $objectTime = (Get-Item $object).LastWriteTime
        $stale = (Get-Item $Source).LastWriteTime -gt $objectTime
        if (-not $stale) {
            foreach ($header in $headers) {
                if ((Get-Item $header).LastWriteTime -gt $objectTime) {
                    $stale = $true
                    break
                }
            }
        }
        if (-not $stale) { return $object }
    }
    # One array, splatted once. Splatting three arrays where one is empty makes
    # PowerShell 5.1 pass a null argument, which shifts everything after it:
    # the compiler then sees two input files and reports
    # "coff does not support linking multiple objects into one".
    $arguments = @($zigCcArgs)
    if ($Testing) { $arguments += '-DMINENANO_TESTING' }
    $arguments += $includeArgs
    $arguments += @('-c', $Source, '-o', $object)
    Invoke-Zig cc @arguments
    if ($LASTEXITCODE -ne 0) { throw "Shared-object build failed: $Source" }
    return $object
}

function Build-Archive {
    param([string]$Variant, [bool]$Testing)
    $directory = Join-Path $testDir "obj-$Variant"
    New-Item -ItemType Directory -Force -Path $directory | Out-Null
    $objects = @()
    foreach ($source in $gameSources) {
        # game.c reads MINENANO_TESTING (game_set_stream_clock); building the
        # game objects with the flag off made -lminenano_testing miss it.
        $objects += Build-Object $source $directory $Testing
    }
    # Platform objects honor the testing flag too (the audio fill inspection
    # lives in audio.c); game sources never do, in either archive.
    foreach ($source in $platformSources) {
        $objects += Build-Object $source $directory $Testing
    }
    foreach ($source in $rendererSources) {
        $objects += Build-Object $source $directory $Testing
    }
    # `lib$Variant.a`, not `libminenano-$Variant.a`: the test blocks link
    # `-lminenano` / `-lminenano_testing`, so the file has to be named for that.
    $archive = Join-Path $testDir "lib$Variant.a"
    $stale = $true
    if (Test-Path $archive) {
        $stale = $false
        foreach ($object in $objects) {
            if ((Get-Item $object).LastWriteTime -gt (Get-Item $archive).LastWriteTime) {
                $stale = $true
            }
        }
    }
    if ($stale) {
        $archiveArguments = @('rcs', $archive) + $objects
        Invoke-Zig ar @archiveArguments
        if ($LASTEXITCODE -ne 0) { throw "Archive build failed: $Variant" }
    }
    return $archive
}

Build-Archive 'minenano' $false | Out-Null
Build-Archive 'minenano_testing' $true | Out-Null
Step 'shared objects and archives'
# Block-shape geometry: cell-local collision boxes for the partial blocks
# (slabs, stairs, fences, doors, beds, snow layers, cake, torch) plus the
# solid/passable classification. Pure table lookups with no world state, so it
# links nothing but itself.
# The game-logic tests resolve their save directory from $HOME. Point it at the
# test directory for the whole run: this used to sit inside the test_game block,
# which moved behind -Deep, and every later test that writes a save then went to
# the real home directory. Only $HOME is set here — the tests that need a
# specific save directory (cave lighting, the playtest) set their own.
$env:HOME = $testDir
# Hermetic run: renderer/scene harnesses share the default save directory,
# and staged scenes write resident edits that the streamer flushes to the
# region store keyed by (seed, generator version). Without isolation, one
# capture's edits shadow the next harness's generation with the same key
# (a sea camera was found standing inside grass written by an older grass
# capture). Every run starts from an empty suite directory; tests that pin
# their own directory are unaffected.
$suiteSave = Join-Path $testDir 'suite-save'
Remove-Item -Recurse -Force $suiteSave -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $suiteSave | Out-Null
$env:MINENANO_SAVE_DIR = $suiteSave

$shapesExe = Join-Path $testDir 'test_shapes.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_shapes.c') `
    -L $testDir -lminenano -lm -o $shapesExe
if ($LASTEXITCODE -ne 0) { throw 'Block-shape test build failed.' }
& $shapesExe
if ($LASTEXITCODE -ne 0) { throw "Block-shape checks failed (exit $LASTEXITCODE)." }
if ($Deep) {
    $exe = Join-Path $testDir 'test_game.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -I (Join-Path $root 'src\game') `
        (Join-Path $root 'tests\test_game.c') `
        -L $testDir -lminenano -lm -o $exe
    if ($LASTEXITCODE -ne 0) { throw 'Game-logic test build failed.' }
    Add-DeepTest 'test_game' $exe
}
# Crafting by recipe: select, confirm, consume, produce. The grid is a picture
# and must never be something the player fills in, so the test drives only the
# recipe index and the two inventory arrays.
if ($Deep) {
    $craftExe = Join-Path $testDir 'test_craft_recipe.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -I (Join-Path $root 'src\game') `
        (Join-Path $root 'tests\test_craft_recipe.c') `
        -L $testDir -lminenano -lm -o $craftExe
    if ($LASTEXITCODE -ne 0) { throw 'Craft-recipe test build failed.' }
    Add-DeepTest 'test_craft_recipe' $craftExe
}
# Furnace slot labels. The renderer resolved a slot id without knowing which
# slot it was and ended in a catch-all "GOLD", so sand, cobblestone, glass and
# stone all displayed as GOLD. The labels now live in game.c
# (game_furnace_slot_label / game_item_name) because the three slots read
# overlapping id vocabularies — BLOCK_PLANKS and ITEM_STICK are both 6,
# BLOCK_WOOD and ITEM_IRON_INGOT are both 4 — and this pins every id plus the
# property that an id a slot cannot hold has no label rather than a wrong one.
$furnaceExe = Join-Path $testDir 'test_furnace_labels.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_furnace_labels.c') `
    -L $testDir -lminenano -lm -o $furnaceExe
if ($LASTEXITCODE -ne 0) { throw 'Furnace-label test build failed.' }
& $furnaceExe
if ($LASTEXITCODE -ne 0) { throw "Furnace-label checks failed (exit $LASTEXITCODE)." }
# Furnace smelt chain: pork, clay, logs and cactus in, cooked pork, brick,
# charcoal and dye out, charcoal burning as fuel, and a pork smelt across a
# save/load with its kind packing intact. Private save directory like the
# survival pass below.
$smeltExe = Join-Path $testDir 'test_furnace_smelt.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_furnace_smelt.c') `
    -L $testDir -lminenano -lm -o $smeltExe
if ($LASTEXITCODE -ne 0) { throw 'Furnace-smelt test build failed.' }
$smeltSave = Join-Path $testDir 'smelt-save'
try { Remove-Item -Recurse -Force $smeltSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $smeltSave | Out-Null
$prevSmeltDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $smeltSave
& $smeltExe
$smeltCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevSmeltDir
if ($smeltCode -ne 0) { throw "Furnace-smelt checks failed (exit $smeltCode)." }
# Recipe catalog integrity: 105 enums, 105 table entries, 105 identities, checked
# field by field, plus the thirteen recipes docs/CRAFTING_RECIPES.md documents.
$catalogExe = Join-Path $testDir 'test_recipe_catalog.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_recipe_catalog.c') `
    -L $testDir -lminenano -lm -o $catalogExe
if ($LASTEXITCODE -ne 0) { throw 'Recipe-catalog test build failed.' }
& $catalogExe
if ($LASTEXITCODE -ne 0) { throw "Recipe-catalog checks failed (exit $LASTEXITCODE)." }
# Assignable hotbar: defaults, cycling, pinning, persistence.
$hotbarExe = Join-Path $testDir 'test_hotbar.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_hotbar.c') `
    -L $testDir -lminenano -lm -o $hotbarExe
if ($LASTEXITCODE -ne 0) { throw 'Hotbar test build failed.' }
& $hotbarExe
if ($LASTEXITCODE -ne 0) { throw "Hotbar checks failed (exit $LASTEXITCODE)." }
# Plant targeting: crosshair must stop on geometry-less plants (tall grass,
# mushrooms) and the click must break them; slabs keep the geometry rule.
# Regression guard for the shapes targeting change.
$plantsExe = Join-Path $testDir 'test_target_plants.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_target_plants.c') `
    -L $testDir -lminenano -lm -o $plantsExe
if ($LASTEXITCODE -ne 0) { throw 'Plant-target test build failed.' }
& $plantsExe
if ($LASTEXITCODE -ne 0) { throw "Plant-target checks failed (exit $LASTEXITCODE)." }
# New self-contained modules: mob simulation, farming rules, the best-effort
# beeper and the crafting-browser contract. Pure-logic unit tests that touch
# no saves, linked against the archive like the shapes check above.
foreach ($name in @('test_mobs', 'test_mob_life', 'test_mob_shapes', 'test_farming',
                    'test_craft_browser',
                    'test_inventory_slots')) {
    $moduleExe = Join-Path $testDir "$name.exe"
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\platform\rg_nano') `
        (Join-Path $root "tests\$name.c") `
        -L $testDir -lminenano -lm -o $moduleExe
    if ($LASTEXITCODE -ne 0) { throw "$name build failed." }
    & $moduleExe
    if ($LASTEXITCODE -ne 0) { throw "$name checks failed (exit $LASTEXITCODE)." }
}
# The beeper links the testing archive: its fill inspection (lengths, bytes)
# only exists in objects built with MINENANO_TESTING.
$audioExe = Join-Path $testDir 'test_audio.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_audio.c') `
    -L $testDir -lminenano_testing -lm -o $audioExe
if ($LASTEXITCODE -ne 0) { throw 'test_audio build failed.' }
& $audioExe
if ($LASTEXITCODE -ne 0) { throw "test_audio checks failed (exit $LASTEXITCODE)." }
# Inventory + hotbar + crafting as one experience: the §17 usage script
# driven through the real input path (game_update) — open, identify, equip,
# select, mark/move/split/drop, craft, and a save/load of a fragmented pool
# plus a fragmented hotbar. It writes a save, so it takes a private save
# directory and hands the previous one back afterwards (same rule as the cave
# and render harnesses below).
$flowExe = Join-Path $testDir 'test_inventory_flow.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_inventory_flow.c') `
    -L $testDir -lminenano -lm -o $flowExe
if ($LASTEXITCODE -ne 0) { throw 'Inventory-flow test build failed.' }
$flowSave = Join-Path $testDir 'inv-flow-save'
try { Remove-Item -Recurse -Force $flowSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $flowSave | Out-Null
$prevSaveDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $flowSave
& $flowExe
$flowCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevSaveDir
if ($flowCode -ne 0) { throw "Inventory-flow checks failed (exit $flowCode)." }
# The survival pass: chest storage, armor, buckets, arrows, sand/gravel
# gravity, leaf decay and the bed spawn, driven through real button edges.
# It writes a save (the chest round-trip), so it gets a private directory.
$survivalExe = Join-Path $testDir 'test_survival_pass.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_survival_pass.c') `
    -L $testDir -lminenano -lm -o $survivalExe
if ($LASTEXITCODE -ne 0) { throw 'Survival-pass test build failed.' }
$survivalSave = Join-Path $testDir 'survival-save'
try { Remove-Item -Recurse -Force $survivalSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $survivalSave | Out-Null
$prevSurvivalDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $survivalSave
& $survivalExe
$survivalCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevSurvivalDir
if ($survivalCode -ne 0) { throw "Survival-pass checks failed (exit $survivalCode)." }
# Feel pass: Beta-paced jump and fall, look acceleration, the four
# difficulties (damage scaling, peaceful regen and despawn) and creative
# flight. Private save directory like the survival pass above.
$feelExe = Join-Path $testDir 'test_feel_pass.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_feel_pass.c') `
    -L $testDir -lminenano -lm -o $feelExe
if ($LASTEXITCODE -ne 0) { throw 'Feel-pass test build failed.' }
$feelSave = Join-Path $testDir 'feel-save'
try { Remove-Item -Recurse -Force $feelSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $feelSave | Out-Null
$prevFeelDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $feelSave
& $feelExe
$feelCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevFeelDir
if ($feelCode -ne 0) { throw "Feel-pass checks failed (exit $feelCode)." }
# Plant growth: saplings become oaks, cane and cactus climb to three,
# bonemeal fertilizes — direct rules and through game_update.
$plantExe = Join-Path $testDir 'test_plant_growth.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_plant_growth.c') `
    -L $testDir -lminenano -lm -o $plantExe
if ($LASTEXITCODE -ne 0) { throw 'Plant-growth test build failed.' }
$plantSave = Join-Path $testDir 'plant-save'
try { Remove-Item -Recurse -Force $plantSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $plantSave | Out-Null
$prevPlantDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $plantSave
& $plantExe
$plantCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevPlantDir
if ($plantCode -ne 0) { throw "Plant-growth checks failed (exit $plantCode)." }
# Thunderstorms: plain rain never strikes, a storm strikes every few
# seconds, lightning fire follows the difficulty, the flash lifts the sky.
$stormExe = Join-Path $testDir 'test_storms.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_storms.c') `
    -L $testDir -lminenano -lm -o $stormExe
if ($LASTEXITCODE -ne 0) { throw 'Storm test build failed.' }
$stormSave = Join-Path $testDir 'storm-save'
try { Remove-Item -Recurse -Force $stormSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $stormSave | Out-Null
$prevStormDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $stormSave
& $stormExe
$stormCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevStormDir
if ($stormCode -ne 0) { throw "Storm checks failed (exit $stormCode)." }
# Mining feel: Beta hardness table, the pickaxe effective list, gold
# harvesting like wood and only a pickaxe harvesting the stone family.
$miningExe = Join-Path $testDir 'test_mining_feel.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_mining_feel.c') `
    -L $testDir -lminenano -lm -o $miningExe
if ($LASTEXITCODE -ne 0) { throw 'Mining-feel test build failed.' }
$miningSave = Join-Path $testDir 'mining-save'
try { Remove-Item -Recurse -Force $miningSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $miningSave | Out-Null
$prevMiningDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $miningSave
& $miningExe
$miningCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevMiningDir
if ($miningCode -ne 0) { throw "Mining-feel checks failed (exit $miningCode)." }
# Nether crossing: portal ignition, 8:1 travel both ways, arrival
# ring, dimension persistence across save/load. Private save
# directory like the survival pass above.
$netherExe = Join-Path $testDir 'test_nether.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_nether.c') `
    -L $testDir -lminenano -lm -o $netherExe
if ($LASTEXITCODE -ne 0) { throw 'Nether test build failed.' }
$netherSave = Join-Path $testDir 'nether-save'
try { Remove-Item -Recurse -Force $netherSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $netherSave | Out-Null
$prevNetherDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $netherSave
& $netherExe
$netherCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevNetherDir
if ($netherCode -ne 0) { throw "Nether checks failed (exit $netherCode)." }
# TNT: the era fuse, the blast hole, the refusal without a second spend, the
# self-cancel when the block is mined first, and the chain lit by a blast.
$tntExe = Join-Path $testDir 'test_tnt.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_tnt.c') `
    -L $testDir -lminenano -lm -o $tntExe
if ($LASTEXITCODE -ne 0) { throw 'TNT test build failed.' }
$tntSave = Join-Path $testDir 'tnt-save'
try { Remove-Item -Recurse -Force $tntSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $tntSave | Out-Null
$prevTntDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $tntSave
& $tntExe
$tntCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevTntDir
if ($tntCode -ne 0) { throw "TNT checks failed (exit $tntCode)." }
# Vehicles: cart placement onto rails, boarding, riding, detector power,
# dismount, and a boat sailing and shattering. Private save directory like
# the TNT test above.
$vehiclesExe = Join-Path $testDir 'test_vehicles.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_vehicles.c') `
    -L $testDir -lminenano -lm -o $vehiclesExe
if ($LASTEXITCODE -ne 0) { throw 'Vehicles test build failed.' }
$vehiclesSave = Join-Path $testDir 'vehicles-save'
try { Remove-Item -Recurse -Force $vehiclesSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $vehiclesSave | Out-Null
$prevVehiclesDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $vehiclesSave
& $vehiclesExe
$vehiclesCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevVehiclesDir
if ($vehiclesCode -ne 0) { throw "Vehicles checks failed (exit $vehiclesCode)." }
# Era rules: sword/fist damage, tool speeds, ceil falls, trampling, lava and
# burn, cactus and suffocation, plates, note edge, repeater cycle and delay,
# cake slices, wool dyeing, snowball shove, ladders and sneak. Private save
# directory like the vehicles test above.
$eraExe = Join-Path $testDir 'test_era_rules.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_era_rules.c') `
    -L $testDir -lminenano -lm -o $eraExe
if ($LASTEXITCODE -ne 0) { throw 'Era-rules test build failed.' }
$eraSave = Join-Path $testDir 'era-save'
try { Remove-Item -Recurse -Force $eraSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $eraSave | Out-Null
$prevEraDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $eraSave
& $eraExe
$eraCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevEraDir
if ($eraCode -ne 0) { throw "Era-rules checks failed (exit $eraCode)." }
# Streaming wall-clock budget: over-budget world units defer the LOD slice,
# cheap ones run it, and the legacy default never reads the clock. Links the
# testing archive: the scripted clock only exists in objects built with
# MINENANO_TESTING.
$budgetExe = Join-Path $testDir 'test_stream_budget.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_stream_budget.c') `
    -L $testDir -lminenano_testing -lm -o $budgetExe
if ($LASTEXITCODE -ne 0) { throw 'Stream-budget test build failed.' }
$budgetSave = Join-Path $testDir 'budget-save'
try { Remove-Item -Recurse -Force $budgetSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $budgetSave | Out-Null
$prevBudgetDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $budgetSave
& $budgetExe
$budgetCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevBudgetDir
if ($budgetCode -ne 0) { throw "Stream-budget checks failed (exit $budgetCode)." }

$worldExe = Join-Path $testDir 'test_world.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_world.c') `
    -L $testDir -lminenano -lm -o $worldExe
if ($LASTEXITCODE -ne 0) { throw 'World test build failed.' }
& $worldExe
if ($LASTEXITCODE -ne 0) { throw "World checks failed (exit $LASTEXITCODE)." }
# Functional lighting: sky occlusion, torch propagation, edit relight and the
# on/off switch, against a synthetic flat world with a carved tunnel. Links the
# world cache only, so it stays independent of the game registry.
$lightExe = Join-Path $testDir 'test_light.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_light.c') `
    -L $testDir -lminenano -lm -o $lightExe
if ($LASTEXITCODE -ne 0) { throw 'Lighting test build failed.' }
& $lightExe
if ($LASTEXITCODE -ne 0) { throw "Lighting checks failed (exit $LASTEXITCODE)." }
# Cave darkness on real generated terrain: an enclosed cave goes dark with
# lighting on, the surface above stays at full sky, a placed torch relights
# the cave locally, and the settings toggle round-trips. Links the real game
# layer so the shipping attenuation/emission tables are under test.
$caveExe = Join-Path $testDir 'test_cave_light.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_cave_light.c') `
    -L $testDir -lminenano -lm -o $caveExe
if ($LASTEXITCODE -ne 0) { throw 'Cave-lighting test build failed.' }
$env:MINENANO_SAVE_DIR = Join-Path $testDir 'minenano-cave-test'
New-Item -ItemType Directory -Force -Path $env:MINENANO_SAVE_DIR | Out-Null
& $caveExe
if ($LASTEXITCODE -ne 0) { throw "Cave-lighting checks failed (exit $LASTEXITCODE)." }
# Best-effort cleanup. The try/catch is not decoration: `-ErrorAction
# SilentlyContinue` suppresses a PowerShell error but not a terminating one
# raised by a host-level guard that refuses the delete (a safe-delete
# interceptor, for instance), and that used to abort the whole suite here. The
# intent of this line is "the suite must not fail because a scratch directory
# could not be removed", so it is stated in a form that actually holds. The
# directory lives under build/, which is not tracked.
try { Remove-Item -Recurse -Force $env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue } catch { }
Remove-Item Env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
$regionExe = Join-Path $testDir 'test_region_store.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_region_store.c') `
    -L $testDir -lminenano -lm -o $regionExe
if ($LASTEXITCODE -ne 0) { throw 'Region-store test build failed.' }
& $regionExe
if ($LASTEXITCODE -ne 0) { throw "Region-store checks failed (exit $LASTEXITCODE)." }
# The persistence test exercises the real game save path end to end: edits ->
# game_save -> region files on disk -> close storage -> fresh game_alloc ->
# game_load -> byte-identical columns, three sessions deep. It is the proof the
# in-memory region-store test above cannot give.
$persistenceExe = Join-Path $testDir 'test_persistence.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_persistence.c') `
    -L $testDir -lminenano -lm -o $persistenceExe
if ($LASTEXITCODE -ne 0) { throw 'Persistence test build failed.' }
& $persistenceExe
if ($LASTEXITCODE -ne 0) { throw "Persistence checks failed (exit $LASTEXITCODE)." }
# World slots: migration of a single-slot root world into slot 1, create /
# list / select / delete, and the SELECT WORLD screens driven through
# game_update. Private save directory, cleaned by the test itself.
$slotsExe = Join-Path $testDir 'test_world_slots.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_world_slots.c') `
    -L $testDir -lminenano -lm -o $slotsExe
if ($LASTEXITCODE -ne 0) { throw 'World-slot test build failed.' }
$slotsSave = Join-Path $testDir 'world-slots-save'
try { Remove-Item -Recurse -Force $slotsSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $slotsSave | Out-Null
$prevSlotsDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $slotsSave
& $slotsExe
$slotsCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevSlotsDir
if ($slotsCode -ne 0) { throw "World-slot checks failed (exit $slotsCode)." }
# Chunk-crossing contract (P0): while the terrain a move needs is not ready,
# walking, falling, boating and carting hold at the border — never an
# artificial fall, never transition-only damage — and resume when the chunk
# lands. Real worldgen plus the real game loop, private save directory like
# the survival pass (arena edits flush to region files keyed by seed).
$crossingExe = Join-Path $testDir 'test_chunk_crossing.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_chunk_crossing.c') `
    -L $testDir -lminenano -lm -o $crossingExe
if ($LASTEXITCODE -ne 0) { throw 'Chunk-crossing test build failed.' }
$crossingSave = Join-Path $testDir 'crossing-save'
try { Remove-Item -Recurse -Force $crossingSave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $crossingSave | Out-Null
$prevCrossingDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $crossingSave
& $crossingExe
$crossingCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevCrossingDir
if ($crossingCode -ne 0) { throw "Chunk-crossing checks failed (exit $crossingCode)." }
# Stream failure recovery (P1): transient faults heal inside bounded retries
# with no ERROR event; persistent faults park the column (cause latched,
# healthy columns keep streaming, window completes with holes, the HUD shows
# LOAD FAILED distinctly); clear and evict-and-return recover. Corrupts a
# real region file mid-run, so it takes a private save directory like the
# tests above.
$recoveryExe = Join-Path $testDir 'test_stream_recovery.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_stream_recovery.c') `
    -L $testDir -lminenano -lm -o $recoveryExe
if ($LASTEXITCODE -ne 0) { throw 'Stream-recovery test build failed.' }
$recoverySave = Join-Path $testDir 'recovery-save'
try { Remove-Item -Recurse -Force $recoverySave -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $recoverySave | Out-Null
$prevRecoveryDir = $env:MINENANO_SAVE_DIR
$env:MINENANO_SAVE_DIR = $recoverySave
& $recoveryExe
$recoveryCode = $LASTEXITCODE
$env:MINENANO_SAVE_DIR = $prevRecoveryDir
if ($recoveryCode -ne 0) { throw "Stream-recovery checks failed (exit $recoveryCode)." }
# LOD2 visual-only contract: save -> close -> fresh alloc -> load rebuilds a
# byte-identical distant representation (LOD2 is never persisted itself).
# Own TEMP directory, like the persistence test above.
if ($Deep) {
    $lod2SaveExe = Join-Path $testDir 'test_lod2_save.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        (Join-Path $root 'tests\test_lod2_save.c') `
        -L $testDir -lminenano_testing -lm -o $lod2SaveExe
    if ($LASTEXITCODE -ne 0) { throw 'LOD2 save test build failed.' }
    Add-DeepTest 'test_lod2_save' $lod2SaveExe
}
if ($Deep) {
    $worldgenExe = Join-Path $testDir 'test_worldgen.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -I (Join-Path $root 'src\game') `
        (Join-Path $root 'tests\test_worldgen.c') `
        -L $testDir -lminenano -lm -o $worldgenExe
    if ($LASTEXITCODE -ne 0) { throw 'Worldgen test build failed.' }
    Add-DeepTest 'test_worldgen' $worldgenExe
}
$lodExe = Join-Path $testDir 'test_lod.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_lod.c') `
    -L $testDir -lminenano -lm -o $lodExe
if ($LASTEXITCODE -ne 0) { throw 'LOD test build failed.' }
& $lodExe
if ($LASTEXITCODE -ne 0) { throw "LOD checks failed (exit $LASTEXITCODE)." }

# Chunk slicing equivalence: one binary, A = one slice per chunk (the monolithic
# policy) and B = 4/8/16 slices, run interleaved on the same seeds and windows.
# Hashes every chunk's bytes and section flags through the public views and
# requires B to be byte-identical to A, so a slicing change can never alter the
# distant world. Fast enough for the gate; the hitch numbers live in the report.
$sliceEquivExe = Join-Path $testDir 'slice_equiv.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\slice_equiv.c') `
    -L $testDir -lminenano -lm -o $sliceEquivExe
if ($LASTEXITCODE -ne 0) { throw 'Slice-equivalence build failed.' }
& $sliceEquivExe (Join-Path $testDir 'slice_equiv.csv')
if ($LASTEXITCODE -ne 0) { throw "Slice equivalence failed (exit $LASTEXITCODE)." }

# test_worldgen_integrity shares the LOD-worldgen build line: it needs the
# generator, the world cache and the LOD1 derivation, and nothing else. It
# proves what the phase asks for and the existing pair do not: coordinate math
# including negatives, the oracle against every block of every section, five
# generation orders producing one hash, unload/reload byte equality, seam steps
# against interior steps, the floating detector, and 54 stress seeds.
if ($Deep) {
foreach ($name in @('test_lod_invalidation', 'test_lod_worldgen',
                    'test_lod_streaming', 'test_lod2', 'test_worldgen_integrity',
                    'test_floating_structures')) {
    $exe = Join-Path $testDir "$name.exe"
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -I (Join-Path $root 'src\game') `
        (Join-Path $root "tests\$name.c") `
        -L $testDir -lminenano -lm -o $exe
    if ($LASTEXITCODE -ne 0) { throw "$name build failed." }
    Add-DeepTest $name $exe
}
}

# Streaming-order independence: six load paths reach one window/pose; hashes
# and rendered frames must agree byte for byte. Needs the renderer and takes
# the atlas like the visual probes; the save dir is pinned to the test tree.
if ($Deep) {
    $streamingExe = Join-Path $testDir 'test_streaming_order.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        (Join-Path $root 'tests\test_streaming_order.c') `
        -L $testDir -lminenano_testing -lm -o $streamingExe
    if ($LASTEXITCODE -ne 0) { throw 'Streaming-order test build failed.' }
    Add-DeepTest 'test_streaming_order' $streamingExe `
        @((Join-Path $testDir 'par\test_streaming_order'),
          (Join-Path $root 'assets\minenano-atlas.ppm'))
}

# Transient black-region gate: the same fixed sprint route with scheduler OFF
# and ON must render no exact-black pixel in either arm. Permanent guard for
# the LOD1 cutout-alpha fix — the route's frame 272 reproduced the artifact
# before it — and the binary exits non-zero if any frame goes black, which
# throws here and fails the suite. The default run plays a 400-frame-per-leg
# canary whose first leg contains frame 272 (~20 s); -Deep plays the full
# 1.300-frame route (~60 s). Captures land under build\tests\streaming-black-ab
# either way.
$blackAbExe = Join-Path $testDir 'streaming_black_ab.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\streaming_black_ab.c') `
    -L $testDir -lminenano_testing -lm -o $blackAbExe
if ($LASTEXITCODE -ne 0) { throw 'Streaming-black A/B build failed.' }
$blackAbDir = Join-Path $testDir 'streaming-black-ab'
# The route pins its own save directories under the output root; start from
# nothing so a previous run's region files cannot shadow this one's
# generation (same isolation rule as the playtest). Best-effort delete: a
# host-level guard refusing it must not abort the suite.
try { Remove-Item -Recurse -Force $blackAbDir -ErrorAction SilentlyContinue } catch { }
New-Item -ItemType Directory -Force -Path $blackAbDir | Out-Null
if ($Deep) {
    & $blackAbExe (Join-Path $root 'assets\minenano-atlas.ppm') $blackAbDir
} else {
    & $blackAbExe (Join-Path $root 'assets\minenano-atlas.ppm') $blackAbDir 400
}
if ($LASTEXITCODE -ne 0) { throw "Streaming-black A/B rendered black pixels (exit $LASTEXITCODE)." }

# Substep-streaming decision gate (§8 of docs/UX_GAMEPLAY_REVIEW_APPLIED.md):
# the shipping policy — one streaming unit per simulation substep — against one
# unit per frame, in the device's own frame-cost regime. The binary exits 1 if
# either premise of the refusal stops holding, which throws here and fails the
# suite: the alternative must not block the player less during the walk, and
# the shipping policy must make the window resident in strictly fewer frames.
# The whole A/B is ~4 s, so both tiers run the full 3.000-frame walk; it needs
# no renderer, no atlas and writes nothing.
$substepExe = Join-Path $testDir 'substep_stream_ab.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\substep_stream_ab.c') `
    -L $testDir -lminenano -lm -o $substepExe
if ($LASTEXITCODE -ne 0) { throw 'Substep-streaming A/B build failed.' }
& $substepExe
if ($LASTEXITCODE -ne 0) { throw "Substep-streaming gate failed (exit $LASTEXITCODE)." }

# Temporal LOD transition: fixed camera, moving boundary. Measures the switch
# magnitude, requires every transient frame to equal one of the settled states
# exactly, and times the horizon refill at the real one-chunk-per-frame pace.
if ($Deep) {
    $temporalExe = Join-Path $testDir 'test_lod_temporal.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        (Join-Path $root 'tests\test_lod_temporal.c') `
        -L $testDir -lminenano_testing -lm -o $temporalExe
    if ($LASTEXITCODE -ne 0) { throw 'Temporal LOD test build failed.' }
    Add-DeepTest 'test_lod_temporal' $temporalExe `
        @((Join-Path $testDir 'par\test_lod_temporal'),
          (Join-Path $root 'assets\minenano-atlas.ppm'))
}

# The completeness and transition probes run the real raycaster, so they need
# the renderer and the atlas path like the renderer smoke test does.
# sky_probe renders the yaw/pitch/preset/LOD/camera matrix and measures the
# framebuffer against the renderer's own per-pixel provenance: every pixel must
# be terrain, water or sky, and a pixel that is none of those must carry the sky
# its ray would have shown. It shares this build line, and takes the atlas the
# same way.
if ($Deep) {
    foreach ($name in @('test_lod_complete', 'test_lod_transition', 'sky_probe')) {
        $exe = Join-Path $testDir "$name.exe"
        Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
            -DMINENANO_TESTING `
            -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
            -I (Join-Path $root 'src\renderer') `
            (Join-Path $root "tests\$name.c") `
            -L $testDir -lminenano_testing -lm -o $exe
        if ($LASTEXITCODE -ne 0) { throw "$name build failed." }
        Add-DeepTest $name $exe @((Join-Path $root 'assets\minenano-atlas.ppm'))
    }
}
# LOD1 reach census: the prune's permanent regression guard. Re-measures that
# the 2x2 fully-inside chunks are never probed (152 positions, shipping FAR
# preset, fully resident windows) and fails on any interior probe. Slow
# (minutes), so it lives behind -Deep with the other raycaster sweeps.
if ($Deep) {
    $censusExe = Join-Path $testDir 'lod1_reach_census.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        (Join-Path $root 'tests\lod1_reach_census.c') `
        -L $testDir -lminenano_testing -lm -o $censusExe
    if ($LASTEXITCODE -ne 0) { throw 'LOD1 reach-census build failed.' }
    Add-DeepTest 'lod1_reach_census' $censusExe `
        @((Join-Path $root 'assets\minenano-atlas.ppm'))
}
# The calibration self-test links calib.c, which the renderer deliberately does
# not depend on: the panel reads the struct only. It measures the same twelve
# primitives the device screen measures, and checks that a stage which cannot
# run is reported rather than zeroed.
$calibExe = Join-Path $testDir 'test_calib.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\test_calib.c') `
    -L $testDir -lminenano -lm -o $calibExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile the calibration self-test.' }
& $calibExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'PERFORMANCE CALIBRATION checks failed.' }

$skyExe = Join-Path $testDir 'test_sky.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_sky.c') `
    -L $testDir -lminenano -lm -o $skyExe
if ($LASTEXITCODE -ne 0) { throw 'Sky test build failed.' }
& $skyExe
if ($LASTEXITCODE -ne 0) { throw "Sky checks failed (exit $LASTEXITCODE)." }
$rendererExe = Join-Path $testDir 'test_renderer.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\test_renderer.c') `
    -L $testDir -lminenano_testing -lm -o $rendererExe
if ($LASTEXITCODE -ne 0) { throw 'Renderer smoke-test build failed.' }
& $rendererExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'Voxel renderer smoke checks failed.' }
# Mob rendering under occlusion (audit §6): behind a wall, partially hidden by
# a step edge, in a roofed pocket, buried in rock, on open ground, and two mobs
# overlapping on one screen column resolving by depth rather than pool order.
# Each case renders the frame with and without the mob and counts differing
# pixels (colour-agnostic: cuboid faces shade per orientation), and the
# obscured cases assert the feet/head rays the renderer actually uses. Hermetic save directory like the other staged tests:
# the arena writes resident edits the streamer would otherwise flush.
$mobRenderExe = Join-Path $testDir 'test_mob_render.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\test_mob_render.c') `
    -L $testDir -lminenano_testing -lm -o $mobRenderExe
if ($LASTEXITCODE -ne 0) { throw 'Mob-render check build failed.' }
$mobRenderSave = Join-Path $testDir 'mob-render-save'
Remove-Item -Recurse -Force $mobRenderSave -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $mobRenderSave | Out-Null
$env:MINENANO_SAVE_DIR = $mobRenderSave
& $mobRenderExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'Mob-render checks failed.' }
Remove-Item Env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
# Mob 3D animation and visual/collision consistency: IDLE determinism, WALK /
# HURT / ATTACK silhouette changes, dead mobs drawing nothing, and every
# model's rest bounds against its collider. Same hermetic save rule.
$mobAnimExe = Join-Path $testDir 'test_mob_anim.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\test_mob_anim.c') `
    -L $testDir -lminenano_testing -lm -o $mobAnimExe
if ($LASTEXITCODE -ne 0) { throw 'Mob-anim check build failed.' }
$mobAnimSave = Join-Path $testDir 'mob-anim-save'
Remove-Item -Recurse -Force $mobAnimSave -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $mobAnimSave | Out-Null
$env:MINENANO_SAVE_DIR = $mobAnimSave
& $mobAnimExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'Mob-anim checks failed.' }
Remove-Item Env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
# Mob 3D cost: full frames with 0/1/4/8/16/24 visible mobs, with the stage
# split and the 8-mob tripwire. Same hermetic save rule.
$mobBenchExe = Join-Path $testDir 'mob3d_bench.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\mob3d_bench.c') `
    -L $testDir -lminenano_testing -lm -o $mobBenchExe
if ($LASTEXITCODE -ne 0) { throw 'Mob3d-bench build failed.' }
$mobBenchSave = Join-Path $testDir 'mob3d-bench-save'
Remove-Item -Recurse -Force $mobBenchSave -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $mobBenchSave | Out-Null
$env:MINENANO_SAVE_DIR = $mobBenchSave
& $mobBenchExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'Mob3d-bench gates failed.' }
Remove-Item Env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
# Partial-shape image gate (FASE shapes): slabs/stairs/fences draw real
# geometry (documented pixel difference vs shapeless, byte-identical control
# without partial blocks) plus the interleaved cost A/B. Same hermetic save
# rule.
$shapesGateExe = Join-Path $testDir 'shapes_image_gate.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\shapes_image_gate.c') `
    -L $testDir -lminenano_testing -lm -o $shapesGateExe
if ($LASTEXITCODE -ne 0) { throw 'Shapes-gate build failed.' }
$shapesGateSave = Join-Path $testDir 'shapes-gate-save'
Remove-Item -Recurse -Force $shapesGateSave -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $shapesGateSave | Out-Null
$env:MINENANO_SAVE_DIR = $shapesGateSave
& $shapesGateExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'Shapes-gate checks failed.' }
Remove-Item Env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
# LOD1 interior-prune gate (E.1): prune OFF vs ON over the same poses must
# produce byte-identical rays, exactly 4 fewer resident chunks and 64 KiB
# fewer bytes, and a window shift must regenerate the un-suppressed chunks.
# Fast: three poses, no full frames.
$pruneGateExe = Join-Path $testDir 'lod1_prune_gate.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\lod1_prune_gate.c') `
    -L $testDir -lminenano_testing -lm -o $pruneGateExe
if ($LASTEXITCODE -ne 0) { throw 'LOD1 prune-gate build failed.' }
& $pruneGateExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'LOD1 prune-gate checks failed.' }
# LOD3/LOD4 pure derivation + sampling: aggregation against 8x LOD2,
# determinism, bounds, an LOD3 terrain hit byte-equal to the derivation and
# a full-budget LOD3+LOD4 walk over open sky. Same build line and atlas
# argument as the prune gate. Fast: derivations plus a few debug casts.
$lod34Exe = Join-Path $testDir 'test_lod34.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'tests\test_lod34.c') `
    -L $testDir -lminenano_testing -lm -o $lod34Exe
if ($LASTEXITCODE -ne 0) { throw 'LOD3/LOD4 test build failed.' }
$lod34Save = Join-Path $testDir 'lod34-save'
Remove-Item -Recurse -Force $lod34Save -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $lod34Save | Out-Null
$env:MINENANO_SAVE_DIR = $lod34Save
& $lod34Exe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'LOD3/LOD4 checks failed.' }
Remove-Item Env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
# Shade gate: the geometry half of the face-lighting change. Per pixel it
# compares the landing map (block, distance, cell and struck face) and the
# source map (MISS / LOD0 / LOD1 / HAZE / WATER) against the invariants that
# make them meaningful, and requires the renderer to be deterministic: the same
# pose drawn twice must give the same frame, the same hits and the same
# provenance. Run the same build twice and the printed `land`/`src`/`sky`/`haze`
# hashes must match, which is how a change to the shading is shown not to have
# moved a single hit or touched a sky or haze pixel.
$shadeGateExe = Join-Path $testDir 'shade_gate.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'tests') `
    (Join-Path $root 'tests\shade_gate.c') `
    (Join-Path $root 'tests\preview_scenes.c') `
    -L $testDir -lminenano_testing -lm -o $shadeGateExe
if ($LASTEXITCODE -ne 0) { throw 'Shade-gate build failed.' }
# Hermetic gate: staged scenes write resident edits that the streamer flushes
# to the region store keyed by (seed, generator version). A shared directory
# lets one run's edits shadow the next run's generation.
$shadeSave = Join-Path $testDir 'shade-save'
Remove-Item -Recurse -Force $shadeSave -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $shadeSave | Out-Null
$env:MINENANO_SAVE_DIR = $shadeSave
& $shadeGateExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'Shade-gate checks failed.' }
Remove-Item Env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue
# BETA173 lighting report: the mean luminance received per face orientation,
# with the fog pinned off so the blend cannot mask the shading being measured.
# `diff` mode draws each pose twice in one process, once with each factor set,
# and requires the top-face pixels to be byte-identical (the top factor is 1.00
# in both sets) and the sky/haze pixels to be untouched. Report-generating, so
# it lives behind -Audit like the other report instruments.
if ($Audit) {
    $lightingExe = Join-Path $testDir 'lighting_report.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'tests') `
        (Join-Path $root 'tests\lighting_report.c') `
        (Join-Path $root 'tests\preview_scenes.c') `
        -L $testDir -lminenano_testing -lm -o $lightingExe
    if ($LASTEXITCODE -ne 0) { throw 'Lighting-report build failed.' }
    Add-DeepTest 'lighting_report' $lightingExe `
        @((Join-Path $root 'assets\minenano-atlas.ppm'), '240', '1', 'diff')
    # BETA173 fog report: how much of each scene the haze actually claims, in
    # colour distance from the horizon colour rather than in fog-law units, so
    # the same instrument reports both sides of a law change. Run for the
    # shipping law and for the pre-pass one.
    $fogExe = Join-Path $testDir 'fog_report.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'tests') `
        (Join-Path $root 'tests\fog_report.c') `
        (Join-Path $root 'tests\preview_scenes.c') `
        -L $testDir -lminenano_testing -lm -o $fogExe
    if ($LASTEXITCODE -ne 0) { throw 'Fog-report build failed.' }
    Add-DeepTest 'fog_report_prepass' $fogExe `
        @((Join-Path $root 'assets\minenano-atlas.ppm'), '240', '1')
    Add-DeepTest 'fog_report_shipping' $fogExe `
        @((Join-Path $root 'assets\minenano-atlas.ppm'), '240', '0')
    # BETA173 fog-distance cost instrument: the interleaved A/B that decided the
    # NORMAL fog end, plus the frame-identity checks that say what each ray
    # budget buys. One binary, arms alternated block by block; the headline is
    # the median of the per-repetition differences. Report-generating, so it
    # lives behind -Deep like the other audit instruments. Small repetitions on
    # purpose: the full run (7 x 6) is what the report quotes.
    $fogDistExe = Join-Path $testDir 'fog_distance_ab.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'tests') `
        (Join-Path $root 'tests\fog_distance_ab.c') `
        (Join-Path $root 'tests\preview_scenes.c') `
        -L $testDir -lminenano_testing -lm -o $fogDistExe
    if ($LASTEXITCODE -ne 0) { throw 'Fog-distance A/B build failed.' }
    Add-DeepTest 'fog_distance_ab' $fogDistExe `
        @((Join-Path $root 'assets\minenano-atlas.ppm'), '240', '3', '5')
}
$postFogCapExe = Join-Path $testDir 'test_lod_post_fog_cap.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    -I (Join-Path $root 'tests') `
    (Join-Path $root 'tests\lod_post_fog_cap.c') `
    (Join-Path $root 'tests\preview_scenes.c') `
    -L $testDir -lminenano_testing -lm -o $postFogCapExe
if ($LASTEXITCODE -ne 0) { throw 'LOD1 post-fog cap test build failed.' }
& $postFogCapExe (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'LOD1 post-fog cap checks failed.' }
# LOD2 prototype gates (PROTOTYPE, default off in shipping): image/safety
# classification over the twelve preview scenes (steady gap-fill-only plus
# starved no-gap proof) and the interleaved OFF/ON benchmark/census. Both
# take the atlas like the probes above.
if ($Audit) {
foreach ($name in @('lod2_image', 'lod2_benchmark', 'lod2_early',
                    'lod2_replace')) {
    $exe = Join-Path $testDir "$name.exe"
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        -I (Join-Path $root 'tests') `
        (Join-Path $root "tests\$name.c") `
        (Join-Path $root 'tests\preview_scenes.c') `
        -L $testDir -lminenano_testing -lm -o $exe
    if ($LASTEXITCODE -ne 0) { throw "$name build failed." }
    Add-DeepTest $name $exe @((Join-Path $root 'assets\minenano-atlas.ppm'))
}
# System-cost report for the phase's new systems (audit §10): mob simulation,
# the shipping game path with real LOS, drops, entity/UI frames, the inventory
# pool and the audio events. Report-generating only — host numbers are not a
# gate and not a device measurement.
$mobCostExe = Join-Path $testDir 'mob_cost.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\mob_cost.c') `
    -L $testDir -lminenano_testing -lm -o $mobCostExe
if ($LASTEXITCODE -ne 0) { throw 'Mob-cost report build failed.' }
Add-DeepTest 'mob_cost' $mobCostExe `
    @((Join-Path $root 'assets\minenano-atlas.ppm'))
# Post-audit hardening device harness: host build and one smoke run so it
# cannot rot between device passes. Report-generating only — the host numbers
# are desktop numbers; the device run and its record sheet are in
# docs/POST_AUDIT_HARDENING.md.
$deviceHardeningExe = Join-Path $testDir 'device_hardening.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\device_hardening.c') `
    -L $testDir -lminenano_testing -lm -o $deviceHardeningExe
if ($LASTEXITCODE -ne 0) { throw 'Device-hardening harness build failed.' }
Add-DeepTest 'device_hardening' $deviceHardeningExe `
    @((Join-Path $root 'assets\minenano-atlas.ppm'), '40', '240')
}
$inputExe = Join-Path $testDir 'test_input_map.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_input_map.c') `
    -L $testDir -lminenano -o $inputExe
if ($LASTEXITCODE -ne 0) { throw 'RG Nano input-mapper test build failed.' }
& $inputExe
if ($LASTEXITCODE -ne 0) { throw 'RG Nano input-mapper checks failed.' }

$inputEventsExe = Join-Path $testDir 'test_input_events.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_input_events.c') `
    -L $testDir -lminenano -o $inputEventsExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile input-event tests.' }
& $inputEventsExe
if ($LASTEXITCODE -ne 0) { throw 'Input-event tests failed.' }

$tapHoldExe = Join-Path $testDir 'test_input_tap_hold.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_input_tap_hold.c') `
    -L $testDir -lminenano -o $tapHoldExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile L tap/hold tests.' }
& $tapHoldExe
if ($LASTEXITCODE -ne 0) { throw 'L tap/hold tests failed.' }

$lodInputExe = Join-Path $testDir 'test_lod_input.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_lod_input.c') `
    -L $testDir -lminenano -o $lodInputExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile the LOD input scenario.' }
& $lodInputExe
if ($LASTEXITCODE -ne 0) { throw 'LOD input scenario failed.' }

# The scripted session drives the shipping chain through real button presses:
# cold start, new world, walk, mine, place, craft, save, relaunch, a fall, a
# drowning and a creative build. Every other suite here calls game functions;
# this one is the only check that fails when the *player's* path breaks. Its
# captures are written to build\tests\playtest for inspection, and the save
# directory is pinned so a session cannot leak into the test tree.
if ($Deep) {
    $playtestExe = Join-Path $testDir 'playtest_session.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        -I (Join-Path $root 'src\platform\rg_nano') `
        -I (Join-Path $root 'tests') `
        (Join-Path $root 'tests\playtest_session.c') `
        (Join-Path $root 'tests\preview_scenes.c') `
        -L $testDir -lminenano_testing -lm -o $playtestExe
    if ($LASTEXITCODE -ne 0) { throw 'Playtest session build failed.' }
    $playtestDir = Join-Path $testDir 'par\playtest'
    $playtestSave = Join-Path $playtestDir 'save'
    # The session's scenarios chain through one save directory and its first-run
    # probes require a cold start; a leftover save from a previous suite run turns
    # `first-run` and the survival probes into false defects. Start from nothing.
    # Best-effort cleanup: a host-level guard refusing the delete must not abort.
    try { Remove-Item -Recurse -Force $playtestSave -ErrorAction SilentlyContinue } catch { }
    New-Item -ItemType Directory -Force -Path $playtestSave | Out-Null
    Add-DeepTest 'playtest_session' $playtestExe `
        @((Join-Path $root 'assets\minenano-atlas.ppm'), $playtestDir, 'all') `
        @{ MINENANO_SAVE_DIR = $playtestSave; MINENANO_SEED = '0x51ed2701' }
}

$controlsExe = Join-Path $testDir 'test_controls_integration.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    (Join-Path $root 'tests\test_controls_integration.c') `
    -L $testDir -lminenano -lm -o $controlsExe
if ($LASTEXITCODE -ne 0) { throw 'Could not compile menu/inventory integration tests.' }
& $controlsExe
if ($LASTEXITCODE -ne 0) { throw 'Menu/inventory integration tests failed.' }

# ---------------------------------------------------------------------------
# MineNano Auto Debug Version: the autonomous diagnostics battery, driven on
# the host exactly as the OPK drives it on the device (real world, real
# streaming, real persistence, real renderer), then its artifacts validated.
#
# Fast gate first: the shared AUTO controller (ladder, hysteresis, interval,
# budget scaling) driven with controlled samples -- no hardware timing, so it
# belongs in the minute-scale gate and proves the diagnostic battery reuses
# the shipping policy instead of a second copy.
$adaptExe = Join-Path $testDir 'test_adapt_resolution.exe'
Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_adapt_resolution.c') `
    -o $adaptExe
if ($LASTEXITCODE -ne 0) { throw 'Adapt-resolution controller test build failed.' }
& $adaptExe
if ($LASTEXITCODE -ne 0) { throw 'Adapt-resolution controller tests failed.' }

# Deep-tier, not fast: the battery needs the whole engine compiled with
# -DMINENANO_AUTO_DEBUG (a second full build of the game, ~40 s), and the
# --render variant raycaster at 240x240 costs about three minutes. The fast
# gate exists to answer "did this change break anything" in a minute, and a
# second engine build does not belong in it. Run this file alone for a quick
# loop: tests\test_autodebug.exe [--render].
#
# Both runs are hermetic: their own artifact root under the test directory,
# and the test itself plants a decoy save directory and asserts afterwards that
# it is byte-identical, which is what "the diagnostic build never touches your
# saves" means when it is machine-checked rather than asserted in prose.
if ($Deep) {
    $autodebugSources = @($gameSources) + @($rendererSources) + @(
        (Join-Path $root 'src\game\autodebug.c'))
    $autodebugExe = Join-Path $testDir 'test_autodebug.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -I (Join-Path $root 'include') `
        -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        -I (Join-Path $root 'src\platform\rg_nano') `
        -DMINENANO_TESTING -DMINENANO_AUTO_DEBUG `
        (Join-Path $root 'tests\test_autodebug.c') `
        @autodebugSources -lm -o $autodebugExe
    if ($LASTEXITCODE -ne 0) { throw 'Autodebug battery test build failed.' }
    Add-DeepTest 'test_autodebug' $autodebugExe @('--out', 'autodebug-artifacts')
    Add-DeepTest 'test_autodebug_render' $autodebugExe `
        @('--render', '--out', 'autodebug-render',
          (Join-Path $root 'assets\minenano-atlas.ppm'))
}

# Everything above built its binary and, for the Deep/Audit tiers, queued the
# run. Execute the queued tests now, several at once.
if ($Deep -or $Audit) { Invoke-DeepTests }

$mode = if ($Audit) { 'audit' } elseif ($Deep) { 'deep' } else { 'fast' }
Write-Output ("suite ($mode) passed in {0:N1} s" -f $script:stepTotal.Elapsed.TotalSeconds)
if (-not $Deep -and -not $Audit) {
    Write-Output 'run with -Deep for the world/LOD correctness gates'
    Write-Output 'run with -Audit for the report instruments (LOD2, lighting, fog)'
}
