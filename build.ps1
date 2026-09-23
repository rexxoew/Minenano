$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = Join-Path $root 'build\armv7'
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig 0.13+ is required. Install Zig and add zig.exe to PATH.' }
$output = Join-Path $buildDir 'minenano'
$sources = @(
    (Join-Path $root 'src\main.c'),
    (Join-Path $root 'src\game\game.c'),
    (Join-Path $root 'src\game\save.c'),
    (Join-Path $root 'src\platform\rg_nano\fbdev.c'),
    (Join-Path $root 'src\renderer\voxel_renderer.c')
)
& $zig.Source cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG -Wall -Wextra `
    -static '-Wl,--strip-all' -I (Join-Path $root 'include') `
    -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'src\game') `
    @sources -lm -o $output
if ($LASTEXITCODE -ne 0) { throw "ARM build failed (exit $LASTEXITCODE)." }
Write-Host "Built ARMv7 static executable: $output"
