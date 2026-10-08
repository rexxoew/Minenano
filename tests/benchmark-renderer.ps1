$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the renderer benchmark.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$atlas = Join-Path $root 'assets\minenano-atlas.ppm'
$frames = 1000
$rows = @('day_phase,width,height,frames,average_ms,median_ms,p95_ms,average_fps')
Write-Host "Host CPU: $env:PROCESSOR_IDENTIFIER"
$exe = Join-Path $testDir 'benchmark_renderer.exe'
# The internal resolution is a runtime setting now, so one binary covers every
# step of the adaptive ladder.
& $zig.Source cc -std=c11 -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\benchmark_renderer.c') `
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
if ($LASTEXITCODE -ne 0) { throw 'Benchmark build failed.' }
foreach ($phase in @(0.00,0.25,0.50,0.75)) {
    foreach ($resolution in @(240,200,176,160)) {
        $phaseArg = $phase.ToString([System.Globalization.CultureInfo]::InvariantCulture)
        $row = & $exe $atlas $frames $resolution $phaseArg
        if ($LASTEXITCODE -ne 0) { throw "Benchmark run failed at phase $phase, ${resolution}x${resolution}." }
        $rows += $row
        Write-Host $row
    }
}
$result = Join-Path $root 'build\renderer-benchmark.csv'
[System.IO.File]::WriteAllLines($result, $rows, [System.Text.Encoding]::ASCII)
Write-Host "Saved host benchmark: $result"
