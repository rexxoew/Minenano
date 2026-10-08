$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the showcase demo.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$exe = Join-Path $testDir 'render_demo_scene.exe'
$ppm = Join-Path $root 'build\minenano-demo-all-blocks.ppm'
$png = Join-Path $root 'build\minenano-demo-all-blocks.png'

& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DRENDER_WIDTH=240 -DRENDER_HEIGHT=240 `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\render_demo_scene.c') `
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
if ($LASTEXITCODE -ne 0) { throw 'Demo scene build failed.' }

& $exe $ppm (Join-Path $root 'assets\minenano-atlas.ppm')
if ($LASTEXITCODE -ne 0) { throw 'Demo scene rendering failed.' }

python (Join-Path $root 'scripts\ppm_to_png.py') $ppm $png
if ($LASTEXITCODE -ne 0) { throw 'PNG conversion failed.' }
if (Test-Path $ppm) { Remove-Item -LiteralPath $ppm -Force }
Write-Host "Generated reference demonstration screenshot: $png"
