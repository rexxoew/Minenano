param(
    # The default run is the fast gate: the correctness tests that answer "did
    # this change break anything", in about a minute on a warm tree. -Deep adds
    # the expensive world-building tests and the audit/benchmark instruments —
    # the ones that render hundreds of 240x240 frames or stream dozens of
    # generated worlds. Those produce reports; they are not what a change is
    # gated on. See docs/TESTING.md.
    [switch]$Deep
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
# Shared objects, built once.
#
# Every test binary used to be handed the full source list, so `game.c` was
# compiled 19 times, `worldgen.c` 22 times and `voxel_renderer.c` 10 times in a
# single run — about 200 translation-unit compiles where 14 would do. The
# eleven shared sources are now compiled once into two archives and every test
# links against the one it needs.
#
# Two archives, not one, because only `sky.c` and `voxel_renderer.c` read
# MINENANO_TESTING (verified: no game-side source does). The game-side objects
# are therefore shared between both variants.
#
# Compilation is skipped when the object is newer than its source, so a second
# run after editing one file rebuilds one object and relinks.
# ---------------------------------------------------------------------------
$zigCcArgs = @('-target', 'x86_64-windows-gnu', '-O2', '-Wall', '-Wextra')
$includeArgs = @('-I', (Join-Path $root 'include'),
                 '-I', (Join-Path $root 'src\game'),
                 '-I', (Join-Path $root 'src\renderer'))
$gameSources = @('shapes', 'game', 'save', 'world', 'region_store', 'worldgen',
                 'lod', 'lod2', 'calib') |
    ForEach-Object { Join-Path $root "src\game\$_.c" }
$rendererSources = @('sky', 'voxel_renderer') |
    ForEach-Object { Join-Path $root "src\renderer\$_.c" }
# The input tests link these; they are self-contained (their own headers plus
# string.h/stdio.h) and read no MINENANO_TESTING, so they share the game-side
# objects in both archive variants.
$platformSources = @('input_map', 'input_events') |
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
        $objects += Build-Object $source $directory $false
    }
    foreach ($source in $platformSources) {
        $objects += Build-Object $source $directory $false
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
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "Game-logic checks failed (exit $LASTEXITCODE)." }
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
    & $craftExe
    if ($LASTEXITCODE -ne 0) { throw "Craft-recipe checks failed (exit $LASTEXITCODE)." }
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
# Recipe catalog integrity: 46 enums, 46 table entries, 46 identities, checked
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
    & $lod2SaveExe
    if ($LASTEXITCODE -ne 0) { throw "LOD2 save checks failed (exit $LASTEXITCODE)." }
}
if ($Deep) {
    $worldgenExe = Join-Path $testDir 'test_worldgen.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -I (Join-Path $root 'src\game') `
        (Join-Path $root 'tests\test_worldgen.c') `
        -L $testDir -lminenano -lm -o $worldgenExe
    if ($LASTEXITCODE -ne 0) { throw 'Worldgen test build failed.' }
    & $worldgenExe
    if ($LASTEXITCODE -ne 0) { throw "Worldgen checks failed (exit $LASTEXITCODE)." }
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
    & $exe
    if ($LASTEXITCODE -ne 0) { throw "$name failed (exit $LASTEXITCODE)." }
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
    $env:MINENANO_SAVE_DIR = Join-Path $testDir 'streaming-save'
    & $streamingExe $testDir (Join-Path $root 'assets\minenano-atlas.ppm')
    Remove-Item Env:MINENANO_SAVE_DIR
    if ($LASTEXITCODE -ne 0) { throw "Streaming-order checks failed (exit $LASTEXITCODE)." }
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
    $env:MINENANO_SAVE_DIR = $testDir
    & $temporalExe $testDir (Join-Path $root 'assets\minenano-atlas.ppm')
    if ($LASTEXITCODE -ne 0) { throw "Temporal LOD checks failed (exit $LASTEXITCODE)." }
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
        & $exe (Join-Path $root 'assets\minenano-atlas.ppm')
        if ($LASTEXITCODE -ne 0) { throw "$name failed (exit $LASTEXITCODE)." }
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
    & $censusExe (Join-Path $root 'assets\minenano-atlas.ppm')
    if ($LASTEXITCODE -ne 0) { throw 'LOD1 reach-census checks failed.' }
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
# it lives behind -Deep like the other audit instruments.
if ($Deep) {
    $lightingExe = Join-Path $testDir 'lighting_report.exe'
    Invoke-Zig cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
        -DMINENANO_TESTING `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'tests') `
        (Join-Path $root 'tests\lighting_report.c') `
        (Join-Path $root 'tests\preview_scenes.c') `
        -L $testDir -lminenano_testing -lm -o $lightingExe
    if ($LASTEXITCODE -ne 0) { throw 'Lighting-report build failed.' }
    & $lightingExe (Join-Path $root 'assets\minenano-atlas.ppm') 240 1 diff
    if ($LASTEXITCODE -ne 0) { throw 'Lighting-report checks failed.' }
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
    & $fogExe (Join-Path $root 'assets\minenano-atlas.ppm') 240 1
    if ($LASTEXITCODE -ne 0) { throw 'Fog-report (pre-pass law) checks failed.' }
    & $fogExe (Join-Path $root 'assets\minenano-atlas.ppm') 240 0
    if ($LASTEXITCODE -ne 0) { throw 'Fog-report (shipping law) checks failed.' }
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
    & $fogDistExe (Join-Path $root 'assets\minenano-atlas.ppm') 240 3 5
    if ($LASTEXITCODE -ne 0) { throw 'Fog-distance A/B checks failed.' }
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
if ($Deep) {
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
    & $exe (Join-Path $root 'assets\minenano-atlas.ppm')
    if ($LASTEXITCODE -ne 0) { throw "$name failed (exit $LASTEXITCODE)." }
}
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
    $playtestDir = Join-Path $testDir 'playtest'
    New-Item -ItemType Directory -Force -Path $playtestDir | Out-Null
    $env:MINENANO_SAVE_DIR = Join-Path $playtestDir 'save'
    # The session's scenarios chain through one save directory and its first-run
    # probes require a cold start; a leftover save from a previous suite run turns
    # `first-run` and the survival probes into false defects. Start from nothing.
    # Best-effort cleanup. The try/catch is not decoration: `-ErrorAction
    # SilentlyContinue` suppresses a PowerShell error but not a terminating one
    # raised by a host-level guard that refuses the delete (a safe-delete
    # interceptor, for instance), and that used to abort the whole suite here. The
    # intent of this line is "the suite must not fail because a scratch directory
    # could not be removed", so it is stated in a form that actually holds. The
    # directory lives under build/, which is not tracked.
    try { Remove-Item -Recurse -Force $env:MINENANO_SAVE_DIR -ErrorAction SilentlyContinue } catch { }
    New-Item -ItemType Directory -Force -Path $env:MINENANO_SAVE_DIR | Out-Null
    & $playtestExe (Join-Path $root 'assets\minenano-atlas.ppm') $playtestDir all
    Remove-Item Env:MINENANO_SAVE_DIR
    if ($LASTEXITCODE -ne 0) { throw "Playtest session reported $LASTEXITCODE defect(s)." }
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

$mode = if ($Deep) { 'deep' } else { 'fast' }
Write-Output ("suite ($mode) passed in {0:N1} s" -f $script:stepTotal.Elapsed.TotalSeconds)
if (-not $Deep) {
    Write-Output 'run with -Deep for the world-building tests and the audit instruments'
}
