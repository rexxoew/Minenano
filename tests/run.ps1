$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the host game-logic checks.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$exe = Join-Path $testDir 'test_game.exe'
$env:HOME = $testDir
& $zig.Source cc -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -I (Join-Path $root 'src\game') `
    (Join-Path $root 'tests\test_game.c') `
    (Join-Path $root 'src\game\game.c') `
    (Join-Path $root 'src\game\save.c') -lm -o $exe
if ($LASTEXITCODE -ne 0) { throw 'Game-logic test build failed.' }
& $exe
if ($LASTEXITCODE -ne 0) { throw "Game-logic checks failed (exit $LASTEXITCODE)." }
