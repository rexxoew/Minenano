param(
    [double]$Yaw = 0.0,
    [double]$Pitch = -0.18,
    [string]$OutputName = 'renderer-preview'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the renderer preview.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$exe = Join-Path $testDir 'render_preview.exe'
$ppm = Join-Path $root "build\$OutputName.ppm"
$png = Join-Path $root "build\$OutputName.png"
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\render_preview.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\renderer\voxel_renderer.c') -lm -o $exe
if ($LASTEXITCODE -ne 0) { throw 'Renderer preview build failed.' }
$yawArg = $Yaw.ToString([System.Globalization.CultureInfo]::InvariantCulture)
$pitchArg = $Pitch.ToString([System.Globalization.CultureInfo]::InvariantCulture)
& $exe $ppm (Join-Path $root 'assets\minenano-atlas.ppm') $yawArg $pitchArg
if ($LASTEXITCODE -ne 0) { throw 'Renderer preview failed.' }
python (Join-Path $root 'scripts\ppm_to_png.py') $ppm $png
if ($LASTEXITCODE -ne 0) { throw 'Renderer preview PNG conversion failed.' }
