param(
    [int]$Frames = 60,
    [int]$Width = 240,
    [double]$DayPhase = 0.35,
    [string[]]$Scenes = @('relief', 'flat', 'water'),
    [string]$Out = 'lod-benchmark.csv'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the LOD benchmark.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$atlas = Join-Path $root 'assets\minenano-atlas.ppm'
$exe = Join-Path $testDir 'lod_benchmark.exe'

# MINENANO_TESTING keeps the debug cast and the cell counters out of every
# production build; this harness is the only consumer.
& $zig.Source cc -std=c11 -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\lod_benchmark.c') `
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
if ($LASTEXITCODE -ne 0) { throw 'LOD benchmark build failed.' }

$frameArg = $Frames.ToString()
$widthArg = $Width.ToString()
$phaseArg = $DayPhase.ToString([System.Globalization.CultureInfo]::InvariantCulture)
$rows = @()
foreach ($scene in $Scenes) {
    Write-Host "LOD A/B scene: $scene"
    # yaw=0 pitch=0 render_dist=2 scene [ab-prefix] — the scene name picks the
    # camera; the prefix makes the harness dump the LOD equivalence images
    # (both frames, the detail-band mask, the detail-band difference) and the
    # occupancy-skip A/B frame.
    $abPrefix = Join-Path $root "build\lod-$scene"
    $lines = @(& $exe $atlas $frameArg $widthArg $phaseArg 0 0 2 $scene $abPrefix)
    if ($LASTEXITCODE -ne 0) { throw "LOD benchmark failed for scene '$scene'." }
    foreach ($suffix in @('lod-off', 'lod-on', 'lod0-band', 'lod0-diff')) {
        $src = "$abPrefix-$suffix.ppm"
        if (Test-Path $src) {
            python (Join-Path $root 'scripts\ppm_to_png.py') $src `
                (Join-Path $root "build\lod-$scene-$suffix.png") | Out-Null
        }
    }
    if ($rows.Count -gt 0 -and $lines.Count -gt 0) {
        $lines = $lines | Select-Object -Skip 1
    }
    foreach ($line in $lines) {
        Write-Host $line
        $rows += [string]$line
    }
}

$result = Join-Path $root "build\$Out"
[System.IO.File]::WriteAllLines($result, $rows, [System.Text.Encoding]::ASCII)
Write-Host "Saved host LOD benchmark (DESKTOP BENCHMARK): $result"
