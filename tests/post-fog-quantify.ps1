param(
    [int]$Pairs = 60,
    [string]$Out = 'post-fog-quantify.csv'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig is required to build the post-fog quantification.' }
$testDir = Join-Path $root 'build\tests'
New-Item -ItemType Directory -Force -Path $testDir | Out-Null
$atlas = Join-Path $root 'assets\minenano-atlas.ppm'
$exe = Join-Path $testDir 'post_fog_quantify.exe'

# Same build line as tests/lod-benchmark.ps1: MINENANO_TESTING keeps the
# counters and the stage clock out of every production build.
& $zig.Source cc -std=c11 -target x86_64-windows-gnu -O2 -Wall -Wextra `
    -DMINENANO_TESTING `
    -I (Join-Path $root 'include') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\renderer') `
    (Join-Path $root 'tests\post_fog_quantify.c') `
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
if ($LASTEXITCODE -ne 0) { throw 'Post-fog quantification build failed.' }

$csv = Join-Path $root "build\$Out"
$log = Join-Path $root 'build\post-fog-quantify.log'
$pairArg = $Pairs.ToString()
# Informational lines go to stdout; a native stderr line would be turned into
# an ErrorRecord and, under $ErrorActionPreference = 'Stop', abort the run.
& $exe $atlas $pairArg $csv | Tee-Object -FilePath $log
if ($LASTEXITCODE -ne 0) {
    throw "Post-fog quantification failed (exit $LASTEXITCODE); see $log"
}
Write-Host "Saved post-fog cap quantification: $csv (log: $log)"
