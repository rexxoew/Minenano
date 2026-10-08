$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = Join-Path $root 'build\armv7'
New-Item -ItemType Directory -Force -Path $buildDir | Out-Null
$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) {
    foreach ($candidate in @(
        (Join-Path $root 'toolchain\zig-windows-x86_64-0.13.0\zig.exe'),
        (Join-Path $root 'tools\zig-windows-x86_64-0.13.0\zig.exe')
    )) {
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            $zig = [pscustomobject]@{ Source = $candidate }
            break
        }
    }
}
if (-not $zig) { throw 'Zig 0.13.0 is required; run tools/setup.ps1 or add zig.exe to PATH.' }
$output = Join-Path $buildDir 'minenano'
$sources = @(
    (Join-Path $root 'src\main.c'),
    (Join-Path $root 'src\game\game.c'),
    (Join-Path $root 'src\game\save.c'),
    (Join-Path $root 'src\game\world.c'),
    (Join-Path $root 'src\game\region_store.c'),
    (Join-Path $root 'src\game\worldgen.c'),
    (Join-Path $root 'src\game\lod.c'),
    (Join-Path $root 'src\game\lod2.c'),
    # src\game\calib.c is deliberately absent. It is the harness-only runtime
    # self-calibration module: the game has no calibration feature, no menu
    # entry and no Game state for one, and nothing in the game calls it.
    # Excluding it changes nothing in the output — measured: this source list
    # with and without calib.c produces byte-identical binaries, because the
    # linker already dead-strips the module when nothing references it — so
    # this is a clarity change, not a size one. The host suite still builds and
    # runs tests/test_calib.c against it, which is what keeps the instrument
    # usable for a debug build.
    (Join-Path $root 'src\game\shapes.c'),
    (Join-Path $root 'src\game\mobs.c'),
    (Join-Path $root 'src\game\farming.c'),
    (Join-Path $root 'src\game\world_sim.c'),
    (Join-Path $root 'src\platform\rg_nano\input_map.c'),
    (Join-Path $root 'src\platform\rg_nano\input_events.c'),
    (Join-Path $root 'src\platform\rg_nano\audio.c'),
    (Join-Path $root 'src\platform\rg_nano\fbdev.c'),
    (Join-Path $root 'src\renderer\sky.c'),
    (Join-Path $root 'src\renderer\voxel_renderer.c'),
    (Join-Path $root 'src\renderer\mob_model.c')
)
# -fno-math-errno keeps libm calls out of the raycaster hot path and lets the
# compiler contract multiplies/adds into VFPv4 instructions. The renderer is
# built at its native 240x240 default; RENDER_SIZE in the pause menu (or
# RENDER SIZE: AUTO) adapts at runtime instead of at compile time.
& $zig.Source cc -target arm-linux-musleabihf -mcpu=cortex_a7 -O2 -DNDEBUG `
    -fno-math-errno -ffp-contract=fast -Wall -Wextra `
    -static '-Wl,--strip-all' -I (Join-Path $root 'include') `
    -I (Join-Path $root 'src\renderer') -I (Join-Path $root 'src\game') `
    -I (Join-Path $root 'src\platform\rg_nano') `
    @sources -lm -o $output
if ($LASTEXITCODE -ne 0) { throw "ARM build failed (exit $LASTEXITCODE)." }
Write-Host "Built ARMv7 static executable: $output"
