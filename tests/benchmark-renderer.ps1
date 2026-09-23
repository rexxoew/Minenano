$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the renderer benchmark.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$atlas = Join-Path $root 'assets\minenano-atlas.ppm'
$frames = 40
$rows = @('width,height,frames,average_ms,median_ms,p95_ms,average_fps')
Write-Host "Host CPU: $env:PROCESSOR_IDENTIFIER"
foreach ($resolution in @(240,200,180,160)) {
    $exe = Join-Path $testDir "benchmark_$resolution.exe"
    & $zig.Source cc -std=c11 -target x86_64-windows-gnu -O2 -Wall -Wextra `
        "-DRENDER_WIDTH=$resolution" "-DRENDER_HEIGHT=$resolution" `
        -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
        -I (Join-Path $root 'src\renderer') `
        (Join-Path $root 'tests\benchmark_renderer.c') `
        (Join-Path $root 'src\game\game.c') `
        (Join-Path $root 'src\renderer\voxel_renderer.c') -lm -o $exe
    if ($LASTEXITCODE -ne 0) { throw "Benchmark build failed at ${resolution}x${resolution}." }
    $row = & $exe $atlas $frames
    if ($LASTEXITCODE -ne 0) { throw "Benchmark run failed at ${resolution}x${resolution}." }
    $rows += $row
    Write-Host $row
}
$result = Join-Path $root 'build\renderer-benchmark.csv'
[System.IO.File]::WriteAllLines($result, $rows, [System.Text.Encoding]::ASCII)
Write-Host "Saved host benchmark: $result"
