# Minenano performance suite (Windows).
#
# Runs tests/automated_benchmark.c — ten deterministic scenarios, each in every
# configuration of interest, with no player input — and writes the CSV plus a
# log into build/.
#
# Three levels of evidence, kept separate on purpose:
#
#   host    the machine running this script. DESKTOP BENCHMARK. Real numbers
#           about this host, and nothing at all about the RG Nano.
#   model   -Model, which runs --target=nano: the *device* per-unit costs
#           measured by the in-game PERFORMANCE CALIBRATION screen applied to
#           the work counters of the host run. A CALIBRATED MODEL, not a
#           measurement.
#   device  -Device, an ARMv7 build of the same suite for qemu-arm (compatibility
#           and relative comparison only) or for the OPK path in
#           tests/benchmark-device.md.
param(
    [int]$Frames = 300,
    [int]$Blocks = 4,
    [int]$Width = 240,
    [string]$Scenario = 'all',
    [switch]$Model,
    [switch]$Device,
    [string]$Profile = ''
)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$out = Join-Path $root 'build'
New-Item -ItemType Directory -Force -Path $out | Out-Null

$zig = Get-Command zig -ErrorAction SilentlyContinue
if (-not $zig) { throw 'Zig 0.13+ is required to build the suite.' }

# The suite writes its summary to stderr on purpose, and with the global
# preference set to Stop a redirected native stderr arrives as a terminating
# NativeCommandError even when the program exited 0. Native invocations
# therefore go through here, which restores the preference and returns the exit
# code the caller actually has to check.
function Invoke-Native {
    param(
        [Parameter(Mandatory = $true)][string]$Exe,
        [Parameter(Mandatory = $true)][string[]]$Arguments,
        [string]$StdOut = '',
        [string]$StdErr = ''
    )
    $previous = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        if ($StdOut -and $StdErr) {
            & $Exe @Arguments 1> $StdOut 2> $StdErr
        } else {
            & $Exe @Arguments
        }
        $code = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previous
    }
    return $code
}

# The device's frame stages rendered one specific world, and the profile records
# which one. Whenever a profile is applied, both runs are pinned to that seed so
# the model columns and the device frames printed beside them describe the same
# picture — a model scored against another world's cell counts is not being
# tested at all.
$seedArgs = @()
if ($Model -and (Test-Path $Profile)) {
    $seedLine = Select-String -Path $Profile -Pattern '^seed\s+(\d+)' |
        Select-Object -First 1
    if ($seedLine) {
        $profileSeed = $seedLine.Matches[0].Groups[1].Value
        $seedArgs = @("--seed=$profileSeed")
        Write-Host "==> scoring on the device's own world (seed $profileSeed): the"
        Write-Host '    model and the device frames in the log then describe the'
        Write-Host '    same picture'
    } else {
        Write-Host "==> no seed in $Profile; the model cannot be compared to the"
        Write-Host '    device frames the profile carries'
    }
}

$sources = @(
    (Join-Path $root 'tests\automated_benchmark.c'),
    (Join-Path $root 'src\game\shapes.c') `
    (Join-Path $root 'src\game\game.c'),
    (Join-Path $root 'src\game\save.c'),
    (Join-Path $root 'src\game\world.c'),
    (Join-Path $root 'src\game\region_store.c'),
    (Join-Path $root 'src\game\worldgen.c'),
    (Join-Path $root 'src\game\lod.c') `
    (Join-Path $root 'src\game\lod2.c'),
    (Join-Path $root 'src\game\mobs.c'),
    (Join-Path $root 'src\game\farming.c'),
    (Join-Path $root 'src\game\calib.c'),
    (Join-Path $root 'src\renderer\sky.c'),
    (Join-Path $root 'src\renderer\voxel_renderer.c'),
    (Join-Path $root 'src\renderer\mob_model.c')
)
$includes = @(
    '-I', (Join-Path $root 'include'),
    '-I', (Join-Path $root 'src\game'),
    '-I', (Join-Path $root 'src\renderer')
)
$atlas = Join-Path $root 'assets\minenano-atlas.ppm'
if (-not $Profile) { $Profile = Join-Path $root 'nano_profile.txt' }

Write-Host '==> building the host suite'
$exe = Join-Path $out 'perf-suite.exe'
$code = Invoke-Native $zig.Source (@('cc', '-target', 'x86_64-windows-gnu',
    '-O2', '-Wall', '-Wextra', '-DMINENANO_TESTING') + $includes + $sources +
    @('-lm', '-o', $exe))
if ($code -ne 0) { throw 'performance suite build failed' }

Write-Host "==> host run: $Scenario, $Frames frames x $Blocks blocks at ${Width}x${Width}"
$csv = Join-Path $out 'perf-host.csv'
$log = Join-Path $out 'perf-host.log'
$code = Invoke-Native $exe (@($atlas, $Frames, $Width, $Blocks, $Scenario) +
    $seedArgs) $csv $log
if ($code -ne 0) { throw "performance suite failed (exit $code)" }
Write-Host "    CSV  $csv"
Write-Host "    log  $log"

if ($Model) {
    if (Test-Path $Profile) {
        Write-Host "==> calibrated model from $Profile"
        $modelCsv = Join-Path $out 'perf-nano-model.csv'
        $modelLog = Join-Path $out 'perf-nano-model.log'
        $code = Invoke-Native $exe (@($atlas, $Frames, $Width, $Blocks, $Scenario,
            '--target=nano', "--profile=$Profile") + $seedArgs) $modelCsv $modelLog
        if ($code -ne 0) { throw 'model run failed' }
        Write-Host "    CSV  $modelCsv"
    } else {
        Write-Host "==> no calibration profile at $Profile"
        Write-Host '    Run PERFORMANCE CALIBRATION on the device first (START ->'
        Write-Host '    CALIBRATE, see docs/NANO_PERFORMANCE_PROFILE.md), then'
        Write-Host '    re-run with -Model.'
    }
}

if ($Device) {
    Write-Host '==> building the ARMv7 suite (cortex-a7, static)'
    $armDir = Join-Path $out 'armv7'
    New-Item -ItemType Directory -Force -Path $armDir | Out-Null
    $armExe = Join-Path $armDir 'perf-suite'
    $code = Invoke-Native $zig.Source (@('cc', '-target', 'arm-linux-musleabihf',
        '-mcpu=cortex_a7', '-O2', '-DNDEBUG', '-fno-math-errno',
        '-ffp-contract=fast', '-static', '-Wl,--strip-all') + $includes +
        $sources + @('-lm', '-o', $armExe))
    if ($code -ne 0) { throw 'ARMv7 suite build failed' }
    $qemu = Get-Command qemu-arm -ErrorAction SilentlyContinue
    if ($qemu) {
        Write-Host '==> qemu-arm run (compatibility and relative comparison only)'
        $qemuCsv = Join-Path $out 'perf-qemu-arm.csv'
        $qemuLog = Join-Path $out 'perf-qemu-arm.log'
        $code = Invoke-Native $qemu.Source @('-cpu', 'cortex-a7', $armExe, $atlas,
            $Frames, $Width, $Blocks, $Scenario) $qemuCsv $qemuLog
        if ($code -ne 0) { throw 'qemu-arm run failed' }
        Write-Host "    CSV  $qemuCsv"
        Write-Host '    qemu-arm is not the RG Nano: no FPS claim may be read off it.'
    } else {
        Write-Host "==> qemu-arm not installed; ARMv7 suite left at $armExe"
        Write-Host '    Run it where qemu-user exists:'
        Write-Host "      qemu-arm -cpu cortex-a7 $armExe $atlas $Frames $Width $Blocks $Scenario"
    }
}

Write-Host ''
Write-Host 'DESKTOP BENCHMARK. The RG Nano has not been measured by this script.'
Write-Host 'See docs/LOD1_PERFORMANCE.md, docs/NANO_PERFORMANCE_PROFILE.md.'
