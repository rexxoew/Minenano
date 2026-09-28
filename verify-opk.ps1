$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$opk = Join-Path $root 'dist\minenano.opk'
if (-not (Test-Path $opk)) { throw "OPK not found: $opk" }
$unsquashfs = Get-Command unsquashfs -ErrorAction SilentlyContinue
# Same lookup order as build-opk.ps1: the repository vendors the tools, so look
# there before MSYS2, otherwise the script cannot find what the project ships.
$vendoredUnsquashfs = Join-Path $root 'toolchain\squashfs-package\tools\squashfs-tools\unsquashfs.exe'
if (Test-Path $vendoredUnsquashfs) {
    $unsquashfsPath = $vendoredUnsquashfs
} elseif ($unsquashfs) { $unsquashfsPath = $unsquashfs.Source }
elseif (Test-Path 'C:\msys64\usr\bin\unsquashfs.exe') {
    $unsquashfsPath = 'C:\msys64\usr\bin\unsquashfs.exe'
} else { throw 'unsquashfs not found; install the MSYS2 squashfs-tools package.' }
$verifyDir = Join-Path $root 'build\verify-opk'
if (Test-Path $verifyDir) { Remove-Item -LiteralPath $verifyDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $verifyDir | Out-Null
$superblock = (& $unsquashfsPath -s $opk | Out-String)
if ($LASTEXITCODE -ne 0) { throw 'SquashFS superblock validation failed.' }
if ($superblock -notmatch '(?m)^Compression gzip\s*$') {
    throw 'OPK must use gzip-compressed SquashFS.'
}
$listing = & $unsquashfsPath -ll $opk
if ($LASTEXITCODE -ne 0) { throw 'SquashFS file-list validation failed.' }
$binaryMode = $listing | Where-Object { $_ -match 'minenano$' }
if (-not $binaryMode -or $binaryMode -notmatch '^-rwx') {
    throw 'The packaged minenano executable does not have execute permission.'
}
& $unsquashfsPath -f -d $verifyDir $opk
if ($LASTEXITCODE -ne 0) { throw 'SquashFS extraction failed.' }
foreach ($name in @('minenano', 'minenano.png', 'minenano.funkey-s.desktop',
                    'minenano-atlas.ppm')) {
    if (-not (Test-Path (Join-Path $verifyDir $name))) { throw "OPK is missing $name" }
}
$atlasBytes = [System.IO.File]::ReadAllBytes((Join-Path $verifyDir 'minenano-atlas.ppm'))
$atlasHeader = [System.Text.Encoding]::ASCII.GetString($atlasBytes, 0, [Math]::Min(69, $atlasBytes.Length))
if ($atlasBytes.Length -ne (69 + 128 * 256 * 4) -or
    $atlasHeader -ne "P7`nWIDTH 128`nHEIGHT 256`nDEPTH 4`nMAXVAL 255`nTUPLTYPE RGB_ALPHA`nENDHDR`n") {
    throw 'OPK atlas must be a 128x256 PAM P7 RGBA image with 16x16 tiles.'
}
$elf = [System.IO.File]::ReadAllBytes((Join-Path $verifyDir 'minenano'))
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
$desktopBytes = [System.IO.File]::ReadAllBytes((Join-Path $verifyDir 'minenano.funkey-s.desktop'))
if ($desktopBytes.Length -lt 2 -or $desktopBytes[-1] -ne 10 -or $desktopBytes[-2] -ne 10) {
    throw 'Desktop metadata must end with an empty line for the FunKey launcher.'
}
$desktop = [System.Text.Encoding]::UTF8.GetString($desktopBytes)
if ($desktop -notmatch '(?m)^Exec=minenano$' -or
    $desktop -notmatch '(?m)^Icon=minenano$') {
    throw 'Desktop metadata must launch the packaged minenano binary and icon.'
}
Write-Host "Valid OPK contents and ARM ELF: $opk"
