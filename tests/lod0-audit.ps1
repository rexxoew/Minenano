param(
    [string]$Out = 'lod0-audit.csv',
    [int]$Res = 240
)
# This harness always runs all three diagnostic configurations (shipping,
# HUD-off, water-passthrough) so the numbers stay comparable; use -Out to
# rename the base CSV.
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the LOD0 audit.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$atlas = Join-Path $root 'assets\minenano-atlas.ppm'
$exe = Join-Path $testDir 'lod0_audit.exe'

# Same build line as tests/lod-benchmark.ps1: MINENANO_TESTING keeps the
# counters and the stage clock out of every production build.
& $zig.Source cc -std=c11 -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\lod0_audit.c') `
    (Join-Path $root 'tests\preview_scenes.c') `
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\mobs.c') `
    (Join-Path $root 'src\game\farming.c') `
    (Join-Path $root 'src\game\world_sim.c') `
    (Join-Path $root 'src\game\save.c') `
    (Join-Path $root 'src\game\world.c') `
    (Join-Path $root 'src\game\region_store.c') `
    (Join-Path $root 'src\game\worldgen.c') `
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c') `
    (Join-Path $root 'src\renderer\sky.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') `
    (Join-Path $root 'src\renderer\mob_model.c') -lm -o $exe
if ($LASTEXITCODE -ne 0) { throw 'LOD0 audit build failed.' }

# One binary, five runs: the single-state shipping audit plus four interleaved
# A/B diagnostics (HUD on/off, water on/off, frame-column cache on/off, water
# re-cast continuation on/off). Sequential single-state runs drifted with
# temperature, so the comparisons interleave. `cacheab` and `resumeab` exit 1
# on a single differing pixel: both switches claim to be pixel-identical, and
# the run is the gate that proves it.
$configs = @(
    @{ Args = @($atlas, (Join-Path $root "build\$Out"), '1', '0', 'audit', "$Res");
       Log = Join-Path $root 'build\lod0-audit.log' },
    @{ Args = @($atlas, (Join-Path $root 'build\lod0-hudab.csv'), '1', '0', 'hudab');
       Log = Join-Path $root 'build\lod0-hudab.log' },
    @{ Args = @($atlas, (Join-Path $root 'build\lod0-waterab.csv'), '1', '0', 'waterab');
       Log = Join-Path $root 'build\lod0-waterab.log' },
    @{ Args = @($atlas, (Join-Path $root 'build\lod0-cacheab.csv'), '1', '0', 'cacheab');
       Log = Join-Path $root 'build\lod0-cacheab.log' },
    @{ Args = @($atlas, (Join-Path $root 'build\lod0-resumeab.csv'), '1', '0', 'resumeab');
       Log = Join-Path $root 'build\lod0-resumeab.log' }
)
foreach ($cfg in $configs) {
    Write-Host "LOD0 audit: $($cfg.Args[4])"
    & $exe @($cfg.Args) | Tee-Object -FilePath $cfg.Log
    if ($LASTEXITCODE -ne 0) { throw "LOD0 audit failed (exit $LASTEXITCODE)." }
}
Write-Host "Saved LOD0 cast audit: $(Join-Path $root "build\$Out")"
