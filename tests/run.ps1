param(
    # The default run is the fast gate: the correctness tests that answer "did
    # this change break anything".
    #
    # -Deep adds the expensive correctness gates: whole-world generation
    # sweeps, the floating-structure census, the LOD streaming/temporal
    # contract, the reach census, the scripted player session and the
    # autonomous diagnostic battery.
    #
    # -Audit adds the report-only instruments - the LOD2 prototype benchmark
    # and image/safety classification, and the BETA173 lighting/fog reports.
    # They measure and print; a change is not gated on them. Run them when a
    # report is wanted, not on every change.
    #
    # -Jobs caps how many processes run at once (default: the logical core
    # count, at most 8 test runs and 12 compiles).
    [switch]$Deep,
    [switch]$Audit,
    [int]$Jobs = 0
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the host game-logic checks.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$atlas = Join-Path $root 'assets\minenano-atlas.ppm'

# ---------------------------------------------------------------------------
# How the suite is scheduled.
#
# Every test is declared (Add-Test) before anything runs, then the suite
# executes in four phases: shared objects (parallel), archives, test binaries
# (parallel), test runs (parallel, then the timing-sensitive ones alone).
#
# The suite used to compile and run its fast tier one test at a time, so a
# 12-core host spent ~6 minutes using one core. Every test was already
# independent: each one now runs in its own working directory
# (build\tests\par\<name>) with a private, freshly emptied MINENANO_SAVE_DIR,
# so no two can shadow each other's region files (they are keyed by seed).
#
# Runs are started longest-first using the durations recorded by the previous
# run (build\tests\timings.json), which keeps the makespan close to the single
# longest test instead of whatever happened to be queued last.
#
# Tests that gate on wall-clock time (the mob raster tripwire, the calibration
# panel) are declared -Serial and run alone after the pool, so contention from
# their neighbours can never fail them.
# ---------------------------------------------------------------------------
$cores = [Environment]::ProcessorCount
if ($Jobs -gt 0) {
    $runThrottle = $Jobs
    $buildThrottle = $Jobs
} else {
    $runThrottle = [Math]::Max(2, [Math]::Min($cores, 8))
    $buildThrottle = [Math]::Max(2, [Math]::Min($cores, 12))
}

# Progress goes straight to the process stdout: Write-Host lands on the
# information stream, which a plain `> file` redirect does not capture, and
# Write-Output inside a function would become part of its return value.
function Say {
    param([string]$Text)
    [Console]::Out.WriteLine($Text)
}

$script:stepTotal = [System.Diagnostics.Stopwatch]::StartNew()
$script:lastStep = [System.Diagnostics.Stopwatch]::StartNew()
function Step {
    param([string]$Name)
    $ms = $script:lastStep.ElapsedMilliseconds
    $script:lastStep.Restart()
    Say("[{0,7} ms  total {1,6:N1} s] {2}" -f $ms,
                  ($script:stepTotal.Elapsed.TotalSeconds), $Name)
}

function Test-Tier {
    param([string]$Tier)
    switch ($Tier) {
        'fast'  { return $true }
        'deep'  { return [bool]$Deep }
        'audit' { return [bool]$Audit }
        default { throw "unknown tier: $Tier" }
    }
}

function Remove-Scratch {
    # Best-effort delete: a host-level guard refusing it (a safe-delete
    # interceptor, for instance) must not abort the suite. Everything removed
    # here lives under build\, which is not tracked.
    param([string]$Path)
    try { Remove-Item -Recurse -Force $Path -ErrorAction SilentlyContinue } catch { }
}

# ---------------------------------------------------------------------------
# Process pool.
#
# Each job runs through a small .cmd wrapper (cd, environment, command, exit
# code to a file): Start-Process -PassThru does not reliably surface ExitCode
# for a redirected child on PowerShell 5.1, but the shell that ran it knows it
# exactly.
#
# Compiles are retried. The Windows zig 0.13.0 driver intermittently fails a
# healthy translation unit with a bare "error: Unexpected" (no diagnostic; the
# identical command passes on retry), in bursts that track real-time scanning
# of freshly written objects - environmental rather than a source break. A
# genuinely broken TU fails every attempt. Test EXECUTION is never retried.
# ---------------------------------------------------------------------------
function New-PoolJob {
    param([string]$Name, [string]$Exe, [string[]]$Arguments, [string]$Dir,
          [string]$Stem, [hashtable]$EnvVars = @{}, [int]$MaxAttempts = 1)
    New-Item -ItemType Directory -Force -Path $Dir | Out-Null
    return [pscustomobject]@{
        Name = $Name; Exe = $Exe; Args = $Arguments; Dir = $Dir
        Stem = $Stem; Env = $EnvVars; MaxAttempts = $MaxAttempts
        Attempt = 0; NotBefore = 0.0
        Out = (Join-Path $Dir "$Stem.out.log")
        Err = (Join-Path $Dir "$Stem.err.log")
        ExitFile = (Join-Path $Dir "$Stem.exit")
        Seconds = 0.0
    }
}

function Start-PoolJob {
    param($Job)
    $cmdPath = Join-Path $Job.Dir "$($Job.Stem).cmd"
    $lines = @('@echo off', ('cd /d "{0}"' -f $Job.Dir))
    foreach ($k in $Job.Env.Keys) {
        $lines += ('set "{0}={1}"' -f $k, $Job.Env[$k])
    }
    $argLine = ($Job.Args | ForEach-Object { '"' + $_ + '"' }) -join ' '
    $lines += ('"{0}" {1}' -f $Job.Exe, $argLine)
    $lines += ('(echo %ERRORLEVEL%)>"{0}"' -f $Job.ExitFile)
    Set-Content -Path $cmdPath -Value $lines -Encoding ASCII
    Remove-Item -Force $Job.ExitFile -ErrorAction SilentlyContinue
    $Job.Attempt++
    return Start-Process -FilePath $cmdPath -NoNewWindow -PassThru `
        -RedirectStandardOutput $Job.Out -RedirectStandardError $Job.Err
}

function Get-LastLine {
    param([string]$Path)
    if (-not (Test-Path $Path)) { return '' }
    $tail = Get-Content $Path -Tail 6 -ErrorAction SilentlyContinue |
        Where-Object { $_.Trim().Length -gt 0 }
    if (-not $tail) { return '' }
    $last = @($tail)[-1].Trim()
    if ($last.Length -gt 90) { $last = $last.Substring(0, 87) + '...' }
    return $last
}

function Invoke-Pool {
    # Runs every job, at most $Throttle at once. Returns the failed jobs.
    param([object[]]$PoolJobs, [int]$Throttle, [switch]$Report)
    $failures = New-Object System.Collections.ArrayList
    if (-not $PoolJobs -or $PoolJobs.Count -eq 0) { return ,$failures }
    $clock = [System.Diagnostics.Stopwatch]::StartNew()
    $pending = New-Object System.Collections.ArrayList
    foreach ($j in $PoolJobs) { [void]$pending.Add($j) }
    $running = New-Object System.Collections.ArrayList
    while ($pending.Count -gt 0 -or $running.Count -gt 0) {
        $now = $clock.Elapsed.TotalSeconds
        $i = 0
        while ($running.Count -lt $Throttle -and $i -lt $pending.Count) {
            $j = $pending[$i]
            if ($j.NotBefore -gt $now) { ++$i; continue }
            $pending.RemoveAt($i)
            $p = Start-PoolJob $j
            [void]$running.Add([pscustomobject]@{ Proc = $p; Job = $j; Start = $now })
        }
        Start-Sleep -Milliseconds 50
        for ($r = $running.Count - 1; $r -ge 0; $r--) {
            $entry = $running[$r]
            if (-not $entry.Proc.HasExited) { continue }
            $entry.Proc.WaitForExit()
            $running.RemoveAt($r)
            $j = $entry.Job
            $code = -1
            if (Test-Path $j.ExitFile) {
                $parsed = 0
                if ([int]::TryParse(
                        ((Get-Content $j.ExitFile -ErrorAction SilentlyContinue) -join '').Trim(),
                        [ref]$parsed)) {
                    $code = $parsed
                }
            }
            $j.Seconds = $clock.Elapsed.TotalSeconds - $entry.Start
            if ($code -ne 0 -and $j.Attempt -lt $j.MaxAttempts) {
                Say ("  [retry] {0} (exit {1}, attempt {2})" -f $j.Name, $code, $j.Attempt)
                $j.NotBefore = $clock.Elapsed.TotalSeconds + 1.5
                [void]$pending.Add($j)
                continue
            }
            if ($code -eq 0) {
                if ($Report) {
                    Say ("  [ok]   {0,-30} {1,6:N1}s  {2}" -f $j.Name, $j.Seconds,
                                  (Get-LastLine $j.Out))
                }
            } else {
                Say ("  [FAIL] {0,-30} {1,6:N1}s (exit {2})" -f $j.Name, $j.Seconds, $code)
                [void]$failures.Add($j)
            }
        }
    }
    return ,$failures
}

function Show-Failures {
    param($Failed, [string]$What)
    if (-not $Failed -or $Failed.Count -eq 0) { return }
    foreach ($j in $Failed) {
        foreach ($log in @($j.Out, $j.Err)) {
            if ((Test-Path $log) -and (Get-Item $log).Length -gt 0) {
                Say ("--- {0}: {1} ---" -f $j.Name, (Split-Path -Leaf $log))
                Get-Content $log -Tail 40 | ForEach-Object { Say $_ }
            }
        }
    }
    throw "$($Failed.Count) $What failed: $(($Failed | ForEach-Object { $_.Name }) -join ', ')"
}

# ---------------------------------------------------------------------------
# Shared objects, built once.
#
# Every test binary used to be handed the full source list, so `game.c` was
# compiled 19 times in a single run. The shared sources are compiled once into
# two archives and every test links against the one it needs.
#
# Two archives, not one, because the testing flag reaches different files in
# each variant: game-side sources read it too (game.c's scripted stream clock),
# and platform/renderer sources expose the audio fill inspection and the
# testing hooks. Each variant therefore builds its own objects.
#
# Compilation is skipped when the object is newer than its source and every
# header, so a second run after editing one file rebuilds one object.
# ---------------------------------------------------------------------------
$zigCcArgs = @('-target', 'x86_64-windows-gnu', '-O2', '-Wall', '-Wextra')
# One include set for every test. No header name appears in two of these
# directories, so the superset resolves every #include exactly as the old
# per-test lists did.
$includeArgs = @('-I', (Join-Path $root 'include'),
                 '-I', (Join-Path $root 'src\game'),
                 '-I', (Join-Path $root 'src\renderer'),
                 '-I', (Join-Path $root 'src\platform\rg_nano'),
                 '-I', (Join-Path $root 'tests'))
$gameSources = @('shapes', 'game', 'save', 'world', 'region_store', 'worldgen',
                 'lod', 'lod2', 'calib', 'mobs', 'farming', 'world_sim') |
    ForEach-Object { Join-Path $root "src\game\$_.c" }
$rendererSources = @('sky', 'voxel_renderer', 'mob_model') |
    ForEach-Object { Join-Path $root "src\renderer\$_.c" }
$platformSources = @('input_map', 'input_events', 'audio') |
    ForEach-Object { Join-Path $root "src\platform\rg_nano\$_.c" }

# Header tracking: several version/registry constants live in headers
# (MINENANO_WORLDGEN_VERSION, block/item enums), so a header-only bump must
# rebuild every object that includes it.
$newestHeader = [DateTime]::MinValue
foreach ($dir in @((Join-Path $root 'src\game'), (Join-Path $root 'src\renderer'),
                   (Join-Path $root 'src\platform\rg_nano'), (Join-Path $root 'include'))) {
    if (Test-Path $dir) {
        foreach ($h in (Get-ChildItem -Path $dir -Filter *.h -File)) {
            if ($h.LastWriteTime -gt $newestHeader) { $newestHeader = $h.LastWriteTime }
        }
    }
}

$objectJobs = New-Object System.Collections.ArrayList
$archives = @{}
foreach ($variant in @(@{ Name = 'minenano'; Testing = $false },
                       @{ Name = 'minenano_testing'; Testing = $true })) {
    $directory = Join-Path $testDir "obj-$($variant.Name)"
    New-Item -ItemType Directory -Force -Path $directory | Out-Null
    $objects = @()
    foreach ($source in (@($gameSources) + @($platformSources) + @($rendererSources))) {
        $object = Join-Path $directory ((Split-Path -Leaf $source) -replace '\.c$', '.o')
        $objects += $object
        if (Test-Path $object) {
            $objectTime = (Get-Item $object).LastWriteTime
            if ((Get-Item $source).LastWriteTime -le $objectTime -and
                $newestHeader -le $objectTime) { continue }
        }
        $zargs = @('cc') + $zigCcArgs
        if ($variant.Testing) { $zargs += '-DMINENANO_TESTING' }
        $zargs += $includeArgs
        $zargs += @('-c', $source, '-o', $object)
        $stem = (Split-Path -Leaf $source) -replace '\.c$', ''
        [void]$objectJobs.Add((New-PoolJob "$($variant.Name)/$stem" $zig.Source $zargs `
            (Join-Path $directory 'logs') $stem @{} 5))
    }
    $archives[$variant.Name] = $objects
}

& python (Join-Path $root 'tests\test_texture_atlas.py')
if ($LASTEXITCODE -ne 0) { throw 'Atlas crack-mask checks failed.' }
& python (Join-Path $root 'tests\test_visual_catalog.py')
if ($LASTEXITCODE -ne 0) { throw 'Visual-catalog checks failed.' }
Step 'python atlas and catalog checks'

Show-Failures (Invoke-Pool $objectJobs $buildThrottle) 'shared-object compile(s)'
foreach ($name in $archives.Keys) {
    # `lib$name.a`: the tests link `-lminenano` / `-lminenano_testing`.
    $archive = Join-Path $testDir "lib$name.a"
    $stale = -not (Test-Path $archive)
    if (-not $stale) {
        $archiveTime = (Get-Item $archive).LastWriteTime
        foreach ($object in $archives[$name]) {
            if ((Get-Item $object).LastWriteTime -gt $archiveTime) { $stale = $true; break }
        }
    }
    if ($stale) {
        Remove-Item -Force $archive -ErrorAction SilentlyContinue
        for ($attempt = 1; $attempt -le 5; ++$attempt) {
            & $zig.Source ar rcs $archive @($archives[$name])
            if ($LASTEXITCODE -eq 0) { break }
            Start-Sleep -Milliseconds 1500
        }
        if ($LASTEXITCODE -ne 0) { throw "Archive build failed: $name" }
    }
}
Step ("shared objects and archives ({0} compiled)" -f $objectJobs.Count)

# ---------------------------------------------------------------------------
# Declarations.
# ---------------------------------------------------------------------------
$script:builds = [ordered]@{}
# Newest of the inputs every test binary shares: the headers (including the
# test-side ones) and this script.
$newestInput = $newestHeader
foreach ($f in @(Get-ChildItem -Path (Join-Path $root 'tests') -Filter *.h -File) +
               @(Get-Item $PSCommandPath)) {
    if ($f.LastWriteTime -gt $newestInput) { $newestInput = $f.LastWriteTime }
}
$script:runs = New-Object System.Collections.ArrayList

# Queue one test binary. Sources without a directory are files in tests\.
# -Link names the archive ('minenano' / 'minenano_testing'), or '' for a
# binary that compiles everything it needs itself.
function Add-Build {
    param([string]$Name, [string[]]$Sources, [string]$Link = 'minenano',
          [switch]$Testing, [string[]]$Defines = @())
    $exe = Join-Path $testDir "$Name.exe"
    if ($script:builds.Contains($Name)) { return $exe }
    $zargs = @('cc') + $zigCcArgs
    if ($Testing) { $zargs += '-DMINENANO_TESTING' }
    $zargs += $Defines
    $zargs += $includeArgs
    $inputs = @()
    foreach ($s in $Sources) {
        if ([System.IO.Path]::IsPathRooted($s)) { $inputs += $s }
        else { $inputs += (Join-Path $root "tests\$s") }
    }
    $zargs += $inputs
    if ($Link) { $zargs += @('-L', $testDir, "-l$Link") }
    # Up to date when the binary is newer than its sources, the archive it
    # links, every header and this script (which owns the flags).
    if (Test-Path $exe) {
        $exeTime = (Get-Item $exe).LastWriteTime
        $fresh = $newestInput -le $exeTime
        if ($fresh -and $Link) {
            $fresh = (Get-Item (Join-Path $testDir "lib$Link.a")).LastWriteTime -le $exeTime
        }
        if ($fresh) {
            foreach ($i in $inputs) {
                if ((Get-Item $i).LastWriteTime -gt $exeTime) { $fresh = $false; break }
            }
        }
        if ($fresh) {
            $script:builds[$Name] = $null
            return $exe
        }
    }
    $zargs += @('-lm', '-o', $exe)
    $script:builds[$Name] = New-PoolJob $Name $zig.Source $zargs `
        (Join-Path $testDir "par\$Name") 'compile' @{} 5
    return $exe
}

# Queue one run of a built binary in its own directory with its own empty
# save directory ($HOME stays the shared test directory for anything that
# ignores the override). -EnvVars overrides either.
function Add-Run {
    param([string]$Name, [string]$Exe, [string[]]$Arguments = @(),
          [hashtable]$EnvVars = @{}, [switch]$Serial)
    $directory = Join-Path $testDir "par\$Name"
    $envEffective = $EnvVars.Clone()
    if (-not $envEffective.ContainsKey('HOME')) { $envEffective['HOME'] = $testDir }
    if (-not $envEffective.ContainsKey('MINENANO_SAVE_DIR')) {
        $save = Join-Path $directory 'save'
        Remove-Scratch $save
        New-Item -ItemType Directory -Force -Path $save | Out-Null
        $envEffective['MINENANO_SAVE_DIR'] = $save
    }
    $job = New-PoolJob $Name $Exe $Arguments $directory 'run' $envEffective 1
    $job | Add-Member -NotePropertyName Serial -NotePropertyValue ([bool]$Serial)
    [void]$script:runs.Add($job)
}

# Build + run, in the tier the test belongs to.
function Add-Test {
    param([string]$Name, [string[]]$Sources = @(), [string]$Link = 'minenano',
          [switch]$Testing, [string[]]$Defines = @(), [string[]]$Arguments = @(),
          [hashtable]$EnvVars = @{}, [string]$Tier = 'fast', [switch]$Serial)
    if (-not (Test-Tier $Tier)) { return }
    if ($Sources.Count -eq 0) { $Sources = @("$Name.c") }
    $exe = Add-Build $Name $Sources $Link -Testing:$Testing -Defines $Defines
    Add-Run $Name $exe $Arguments $EnvVars -Serial:$Serial
}

# --- Game logic -------------------------------------------------------------
# Block-shape geometry: cell-local collision boxes for the partial blocks plus
# the solid/passable classification.
Add-Test 'test_shapes'
# The game-logic suite and crafting by recipe: each call of their new_game()
# streams the real generator for a whole 5x5 window, so they are deep gates.
Add-Test 'test_game' -Tier deep
Add-Test 'test_craft_recipe' -Tier deep
# Furnace slot labels: every id each slot can hold has its label, and an id a
# slot cannot hold has none rather than a wrong one.
Add-Test 'test_furnace_labels'
# Furnace smelt chain, including a pork smelt across a save/load.
Add-Test 'test_furnace_smelt'
# Recipe catalog integrity, field by field, plus the documented recipes.
Add-Test 'test_recipe_catalog'
# Assignable hotbar: defaults, cycling, pinning, persistence.
Add-Test 'test_hotbar'
# Plant targeting: the crosshair stops on geometry-less plants.
Add-Test 'test_target_plants'
# Self-contained modules: mob simulation, farming rules, the crafting-browser
# contract and the slot pool.
foreach ($name in @('test_mobs', 'test_mob_life', 'test_mob_shapes', 'test_farming',
                    'test_craft_browser', 'test_inventory_slots')) {
    Add-Test $name
}
# The beeper links the testing archive: its fill inspection only exists in
# objects built with MINENANO_TESTING.
Add-Test 'test_audio' -Testing -Link 'minenano_testing'
# Inventory + hotbar + crafting as one experience, through game_update.
Add-Test 'test_inventory_flow'
# Survival pass: chests, armor, buckets, arrows, gravity, leaf decay, bed.
Add-Test 'test_survival_pass'
# Mechanics pass: chain piston, fire rates, bed obstruction, crush damage.
Add-Test 'test_mechanics_pass'
# Feel pass: Beta-paced jump and fall, look acceleration, difficulties, flight.
Add-Test 'test_feel_pass'
# Opening pose: beside a tree on grass, with the sand fallback intact and a
# census over generated seed starts. Its pick hook lives behind MINENANO_TESTING.
Add-Test 'test_spawn_bias' -Testing -Link 'minenano_testing'
# Beta 1.7.3 compliance ledger (F-14): value rows locked against the study
# plus two measured era rows (food never drains, zombie drops feathers).
Add-Test 'test_beta_compliance'
# Plant growth: saplings, cane, cactus, bonemeal.
Add-Test 'test_plant_growth'
# Thunderstorms: strikes, lightning fire by difficulty, the sky flash.
Add-Test 'test_storms'
# Mining feel: hardness table, the pickaxe effective list, harvest rules.
Add-Test 'test_mining_feel'
# Nether crossing: ignition, 8:1 travel, arrival ring, persistence.
Add-Test 'test_nether'
# TNT: fuse, blast hole, refusal, self-cancel, chains.
Add-Test 'test_tnt'
# Vehicles: carts on rails, boarding, detector power, boats.
Add-Test 'test_vehicles'
# Era rules: combat, tools, falls, redstone details, ladders and sneak.
Add-Test 'test_era_rules'
# Streaming wall-clock budget: links the testing archive (scripted clock).
Add-Test 'test_stream_budget' -Testing -Link 'minenano_testing'

# --- World, persistence and streaming ---------------------------------------
Add-Test 'test_world'
# Functional lighting against a synthetic flat world with a carved tunnel.
Add-Test 'test_light'
# Cave darkness on real generated terrain, torch relight, settings toggle.
Add-Test 'test_cave_light'
Add-Test 'test_region_store'
# The real save path end to end, three sessions deep.
Add-Test 'test_persistence'
# World slots: migration into slot 1, create/list/select/delete, the screens.
Add-Test 'test_world_slots'
# Chunk-crossing contract: movement holds at the border while terrain is not
# ready - never an artificial fall - and resumes when the chunk lands.
Add-Test 'test_chunk_crossing'
# Stream failure recovery: transient faults heal, persistent ones park.
Add-Test 'test_stream_recovery'
# LOD2 visual-only contract across save -> close -> load.
Add-Test 'test_lod2_save' -Testing -Link 'minenano_testing' -Tier deep
Add-Test 'test_worldgen' -Tier deep
# Generator memos (height, biome, feature cell, tree list): memo ON must be
# byte-identical to memo OFF for sections, LOD1 cells and oracle cells.
Add-Test 'test_worldgen_memo'
# Generator v10 rules measured against Beta 1.7.3: ore ranges and counts,
# bedrock floor, cave lava, rare surface lava, trees per biome, desert and
# cold ground.
Add-Test 'test_worldgen_beta'
# Monster dungeons (generator v11): deterministic placement, the room's oracle
# and section agreement, the spawner's activation rules, dungeon loot, and the
# chest record surviving a save and reload.
Add-Test 'test_dungeons'
Add-Test 'test_lod'
# Chunk slicing equivalence: 4/8/16 slices byte-identical to one slice.
Add-Test 'slice_equiv' -Arguments @((Join-Path $testDir 'slice_equiv.csv'))
# The LOD1 contracts, the 54-seed worldgen integrity sweep and the
# floating-structure census.
foreach ($name in @('test_lod_invalidation', 'test_lod_worldgen', 'test_lod_streaming',
                    'test_lod2', 'test_worldgen_integrity', 'test_floating_structures')) {
    Add-Test $name -Tier deep
}
# Streaming-order independence: six load paths, one window, byte-equal frames.
Add-Test 'test_streaming_order' -Testing -Link 'minenano_testing' -Tier deep `
    -Arguments @((Join-Path $testDir 'par\test_streaming_order'), $atlas)

# Transient black-region gate: the fixed sprint route with the scheduler OFF
# and ON must render no exact-black pixel. The fast tier plays a 400-frame
# canary whose first leg contains frame 272 (the frame that reproduced the
# artifact); -Deep plays the full 1.300-frame route.
$blackAbDir = Join-Path $testDir 'streaming-black-ab'
Remove-Scratch $blackAbDir
New-Item -ItemType Directory -Force -Path $blackAbDir | Out-Null
if ($Deep) {
    Add-Test 'streaming_black_ab' -Testing -Link 'minenano_testing' `
        -Arguments @($atlas, $blackAbDir)
} else {
    Add-Test 'streaming_black_ab' -Testing -Link 'minenano_testing' `
        -Arguments @($atlas, $blackAbDir, '400')
}
# Substep-streaming decision gate: the full 3.000-frame walk in both tiers.
Add-Test 'substep_stream_ab'
# Temporal LOD transition: fixed camera, moving boundary.
Add-Test 'test_lod_temporal' -Testing -Link 'minenano_testing' -Tier deep `
    -Arguments @((Join-Path $testDir 'par\test_lod_temporal'), $atlas)

# --- Renderer ---------------------------------------------------------------
# Completeness/transition probes and the sky provenance matrix.
foreach ($name in @('test_lod_complete', 'test_lod_transition', 'sky_probe')) {
    Add-Test $name -Testing -Link 'minenano_testing' -Tier deep -Arguments @($atlas)
}
# LOD1 reach census: the prune's permanent regression guard (minutes).
Add-Test 'lod1_reach_census' -Testing -Link 'minenano_testing' -Tier deep -Arguments @($atlas)
# Calibration self-test: the twelve primitives the device screen measures.
# Serial: it times them.
Add-Test 'test_calib' -Arguments @($atlas) -Serial
Add-Test 'test_sky'
Add-Test 'test_renderer' -Testing -Link 'minenano_testing' -Arguments @($atlas)
# Mob rendering under occlusion, and mob animation/collider consistency.
Add-Test 'test_mob_render' -Testing -Link 'minenano_testing' -Arguments @($atlas)
Add-Test 'test_mob_anim' -Testing -Link 'minenano_testing' -Arguments @($atlas)
# Mob 3D cost with the 8-mob stage tripwire (< 60 us/mob, wall clock), so it
# runs alone.
Add-Test 'mob3d_bench' -Testing -Link 'minenano_testing' -Arguments @($atlas) -Serial
# Partial-shape image gate.
Add-Test 'shapes_image_gate' -Testing -Link 'minenano_testing' -Arguments @($atlas)
# LOD1 interior-prune gate: byte-identical rays with the prune on.
Add-Test 'lod1_prune_gate' -Testing -Link 'minenano_testing' -Arguments @($atlas)
# LOD3/LOD4 pure derivation + sampling.
Add-Test 'test_lod34' -Testing -Link 'minenano_testing' -Arguments @($atlas) `
    -Sources @((Join-Path $root 'src\game\shapes.c'), 'test_lod34.c')
# Shade gate: landing/source maps and renderer determinism.
Add-Test 'shade_gate' -Testing -Link 'minenano_testing' -Arguments @($atlas) `
    -Sources @('shade_gate.c', 'preview_scenes.c')
Add-Test 'test_lod_post_fog_cap' -Testing -Link 'minenano_testing' -Arguments @($atlas) `
    -Sources @('lod_post_fog_cap.c', 'preview_scenes.c')

# --- Report instruments (-Audit) --------------------------------------------
if ($Audit) {
    # BETA173 lighting report, fog report (shipping and pre-pass law) and the
    # fog-distance cost A/B.
    Add-Test 'lighting_report' -Testing -Link 'minenano_testing' -Tier audit `
        -Sources @('lighting_report.c', 'preview_scenes.c') `
        -Arguments @($atlas, '240', '1', 'diff')
    $fogExe = Add-Build 'fog_report' @('fog_report.c', 'preview_scenes.c') `
        'minenano_testing' -Testing
    Add-Run 'fog_report_prepass' $fogExe @($atlas, '240', '1')
    Add-Run 'fog_report_shipping' $fogExe @($atlas, '240', '0')
    Add-Test 'fog_distance_ab' -Testing -Link 'minenano_testing' -Tier audit `
        -Sources @('fog_distance_ab.c', 'preview_scenes.c') `
        -Arguments @($atlas, '240', '3', '5')
    # LOD2 prototype gates (default off in shipping).
    foreach ($name in @('lod2_image', 'lod2_benchmark', 'lod2_early', 'lod2_replace')) {
        Add-Test $name -Testing -Link 'minenano_testing' -Tier audit `
            -Sources @("$name.c", 'preview_scenes.c') -Arguments @($atlas)
    }
    # System-cost report and the post-audit device harness smoke.
    Add-Test 'mob_cost' -Testing -Link 'minenano_testing' -Tier audit -Arguments @($atlas)
    # Fire budget: us per deferred batch with 0-256 live flames (report only).
    Add-Test 'fire_budget_bench' -Tier audit -Defines @('-DBENCH_FIRE_NOTE')
    Add-Test 'device_hardening' -Testing -Link 'minenano_testing' -Tier audit `
        -Arguments @($atlas, '40', '240')
    # Generator cost: per-section and per-LOD1-chunk timing with the byte
    # hash that gates an optimisation, and the new-world loading-screen cost.
    Add-Test 'worldgen_bench' -Tier audit
    Add-Test 'lod_derive_bench' -Tier audit
    Add-Test 'load_time_bench' -Tier audit
}

# --- Input and the player's path --------------------------------------------
Add-Test 'test_input_map'
Add-Test 'test_input_events'
Add-Test 'test_input_tap_hold'
Add-Test 'test_lod_input'
# The scripted session drives the shipping chain through real button presses.
# Its scenarios chain through one save directory and its first-run probes
# require a cold start, so the directory is emptied first; the seed is pinned
# so the session is reproducible.
if ($Deep) {
    $playtestDir = Join-Path $testDir 'par\playtest'
    $playtestSave = Join-Path $playtestDir 'save'
    Remove-Scratch $playtestSave
    New-Item -ItemType Directory -Force -Path $playtestSave | Out-Null
    Add-Test 'playtest_session' -Testing -Link 'minenano_testing' -Tier deep `
        -Sources @('playtest_session.c', 'preview_scenes.c') `
        -Arguments @($atlas, $playtestDir, 'all') `
        -EnvVars @{ MINENANO_SAVE_DIR = $playtestSave; MINENANO_SEED = '0x51ed2701' }
}
Add-Test 'test_controls_integration'

# --- MineNano Auto Debug Version --------------------------------------------
# The shared AUTO controller driven with controlled samples: no hardware
# timing, so it belongs in the fast gate.
Add-Test 'test_adapt_resolution' -Link ''
# The battery needs the whole engine compiled with -DMINENANO_AUTO_DEBUG and
# the --render variant runs the raycaster at 240x240 for minutes, so it is
# deep. Both runs are hermetic: their own artifact root, and the test plants a
# decoy save directory and asserts afterwards that it is byte-identical.
if ($Deep) {
    $autodebugExe = Add-Build 'test_autodebug' `
        (@('test_autodebug.c') + @($gameSources) + @($rendererSources) +
         @((Join-Path $root 'src\game\autodebug.c'))) '' `
        -Testing -Defines @('-DMINENANO_AUTO_DEBUG')
    Add-Run 'test_autodebug' $autodebugExe @('--out', 'autodebug-artifacts')
    Add-Run 'test_autodebug_render' $autodebugExe `
        @('--render', '--out', 'autodebug-render', $atlas)
}

# ---------------------------------------------------------------------------
# Execution.
# ---------------------------------------------------------------------------
$timingFile = Join-Path $testDir 'timings.json'
$previous = @{}
if (Test-Path $timingFile) {
    try {
        $parsed = Get-Content $timingFile -Raw | ConvertFrom-Json
        foreach ($p in $parsed.PSObject.Properties) { $previous[$p.Name] = [double]$p.Value }
    } catch { }
}
function Get-Expected {
    # Unknown durations sort first: a new test is as likely to be long as not.
    param([string]$Name)
    if ($previous.ContainsKey($Name)) { return $previous[$Name] }
    return 1e6
}

$buildJobs = @($script:builds.Values | Where-Object { $_ } | Sort-Object { Get-Expected ('build:' + $_.Name) } -Descending)
Say ("[build] {0} test binaries, up to {1} at once" -f $buildJobs.Count, $buildThrottle)
Show-Failures (Invoke-Pool $buildJobs $buildThrottle) 'test build(s)'
Step 'test binaries'

$parallel = @($script:runs | Where-Object { -not $_.Serial } |
    Sort-Object { Get-Expected $_.Name } -Descending)
$serial = @($script:runs | Where-Object { $_.Serial })
Say ("[run] {0} test(s), up to {1} at once" -f $parallel.Count, $runThrottle)
$failed = New-Object System.Collections.ArrayList
foreach ($f in (Invoke-Pool $parallel $runThrottle -Report)) { [void]$failed.Add($f) }
Step 'parallel tests'
if ($serial.Count -gt 0) {
    Say ("[run] {0} timing-sensitive test(s), one at a time" -f $serial.Count)
    foreach ($f in (Invoke-Pool $serial 1 -Report)) { [void]$failed.Add($f) }
    Step 'serial tests'
}

foreach ($j in $buildJobs) { $previous['build:' + $j.Name] = [Math]::Round($j.Seconds, 2) }
foreach ($j in $script:runs) {
    if ($failed -notcontains $j) { $previous[$j.Name] = [Math]::Round($j.Seconds, 2) }
}
try { $previous | ConvertTo-Json | Set-Content -Path $timingFile -Encoding ASCII } catch { }

Show-Failures $failed 'test(s)'

$slowest = @($script:runs | Sort-Object Seconds -Descending | Select-Object -First 5)
Say ('slowest: ' + (($slowest | ForEach-Object {
    '{0} {1:N1}s' -f $_.Name, $_.Seconds }) -join ', '))
$mode = if ($Audit) { 'audit' } elseif ($Deep) { 'deep' } else { 'fast' }
Say ("suite ($mode) passed in {0:N1} s: {1} test run(s)" -f `
              $script:stepTotal.Elapsed.TotalSeconds, $script:runs.Count)
if (-not $Deep -and -not $Audit) {
    Say 'run with -Deep for the world/LOD correctness gates'
    Say 'run with -Audit for the report instruments (LOD2, lighting, fog)'
}
