$ErrorActionPreference = 'Stop'
# Verifies the diagnostic OPK the way verify-opk.ps1 verifies the game's, plus
# three checks that only make sense for this artifact:
#   1. the packaged executable really is the diagnostic build (the battery's
#      own strings are present in it),
#   2. the launcher entry is the Auto Debug one, not the game's,
#   3. the shipping OPK in dist/ still hashes exactly what SHA256SUMS.txt says,
#      i.e. building the diagnostic OPK did not touch it.
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$opk = Join-Path $root 'dist\minenano-autodebug.opk'
if (-not (Test-Path $opk)) { throw "OPK not found: $opk" }
$vendored = Join-Path $root 'toolchain\squashfs-package\tools\squashfs-tools'
function Find-Tool([string]$name) {
    $onPath = Get-Command $name -ErrorAction SilentlyContinue
    if (Test-Path (Join-Path $vendored "$name.exe")) {
        return (Join-Path $vendored "$name.exe")
    }
    if ($onPath) { return $onPath.Source }
    $msys = "C:\msys64\usr\bin\$name.exe"
    if (Test-Path $msys) { return $msys }
    throw "$name not found; install the MSYS2 squashfs-tools package."
}
$unsquashfsPath = Find-Tool 'unsquashfs'
$superblock = (& $unsquashfsPath -s $opk | Out-String)
if ($LASTEXITCODE -ne 0) { throw 'SquashFS superblock validation failed.' }
if ($superblock -notmatch '(?m)^Compression gzip\s*$') {
    throw 'Autodebug OPK must use gzip-compressed SquashFS.'
}
$verifyDir = Join-Path $root 'build\verify-opk-autodebug'
if (Test-Path $verifyDir) { Remove-Item -LiteralPath $verifyDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $verifyDir | Out-Null
$listing = & $unsquashfsPath -ll $opk
if ($LASTEXITCODE -ne 0) { throw 'SquashFS file-list validation failed.' }
if (-not ($listing | Where-Object { $_ -match 'minenano-autodebug$' -and $_ -match '^-rwx' })) {
    throw 'The packaged minenano-autodebug executable does not have execute permission.'
}
& $unsquashfsPath -f -d $verifyDir $opk | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'SquashFS extraction failed.' }
foreach ($name in @('minenano-autodebug', 'minenano-autodebug.png',
                    'minenano-autodebug.funkey-s.desktop', 'minenano-atlas.ppm')) {
    if (-not (Test-Path (Join-Path $verifyDir $name))) { throw "OPK is missing $name" }
}
# The game's entry must NOT be inside the diagnostic OPK, and vice versa.
if (Test-Path (Join-Path $verifyDir 'minenano')) {
    throw 'The diagnostic OPK must not carry the game entry point "minenano".'
}
$elf = [System.IO.File]::ReadAllBytes((Join-Path $verifyDir 'minenano-autodebug'))
if ($elf.Length -lt 20 -or $elf[0] -ne 0x7f -or $elf[1] -ne 0x45 -or
    $elf[2] -ne 0x4c -or $elf[3] -ne 0x46 -or $elf[4] -ne 1 -or
    $elf[18] -ne 40 -or $elf[19] -ne 0) {
    throw 'Packaged executable is not a 32-bit ARM ELF.'
}
$flags = [BitConverter]::ToUInt32($elf, 36)
if (($flags -band 0x05000000) -ne 0x05000000 -or ($flags -band 0x400) -eq 0) {
    throw 'Packaged executable is not ARM EABI5 hard-float.'
}
$phoff = [BitConverter]::ToUInt32($elf, 28)
$phentsize = [BitConverter]::ToUInt16($elf, 42)
$phnum = [BitConverter]::ToUInt16($elf, 44)
for ($i = 0; $i -lt $phnum; $i++) {
    $offset = [int]$phoff + ($i * $phentsize)
    if ($offset + 4 -gt $elf.Length) { throw 'ARM ELF program-header table is truncated.' }
    if ([BitConverter]::ToUInt32($elf, $offset) -eq 3) {
        throw 'ARM ELF has a PT_INTERP dynamic-loader dependency.'
    }
}
# 1. It is the diagnostics build: the battery's markers are in the image.
$text = [System.Text.Encoding]::ASCII.GetString($elf)
foreach ($marker in @('MINENANO_AUTO_DEBUG', 'MINENANO AUTO DEBUG VERSION',
                      'MineNano Auto Debug Version', 'REPORT.txt')) {
    if (-not $text.Contains($marker)) {
        throw "Diagnostic marker '$marker' is not in the packaged executable."
    }
}
# 2. The launcher entry is the Auto Debug one and ends with a blank line.
$desktopBytes = [System.IO.File]::ReadAllBytes((Join-Path $verifyDir 'minenano-autodebug.funkey-s.desktop'))
if ($desktopBytes.Length -lt 2 -or $desktopBytes[-1] -ne 10 -or $desktopBytes[-2] -ne 10) {
    throw 'Desktop metadata must end with an empty line for the FunKey launcher.'
}
$desktop = [System.Text.Encoding]::UTF8.GetString($desktopBytes)
foreach ($line in @('Name=MineNano Auto Debug Version', 'Exec=minenano-autodebug',
                    'Icon=minenano-autodebug')) {
    if ($desktop -notmatch ("(?m)^" + [regex]::Escape($line) + "$")) {
        throw "Desktop metadata is missing '$line'."
    }
}
if ($desktop -match '(?m)^Exec=minenano$') {
    throw 'The diagnostic launcher entry must not launch the game binary.'
}
# 3. The shipping OPK is untouched.
$shipping = Join-Path $root 'dist\minenano.opk'
$sums = Join-Path $root 'dist\SHA256SUMS.txt'
if (Test-Path $shipping) {
    if (-not (Test-Path $sums)) { throw 'dist/SHA256SUMS.txt is missing.' }
    $recorded = ([System.IO.File]::ReadAllText($sums)).Trim().Split(' ')[0]
    $actual = (Get-FileHash -LiteralPath $shipping -Algorithm SHA256).Hash.ToLower()
    if ($recorded -ne $actual) {
        throw "The shipping OPK changed: recorded $recorded, found $actual."
    }
    Write-Host "Shipping OPK preserved: $shipping ($actual)"
} else {
    Write-Host 'No shipping OPK in dist/ to compare against.'
}
Write-Host "Valid diagnostic OPK: $opk"
