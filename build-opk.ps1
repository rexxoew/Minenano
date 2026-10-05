$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
& (Join-Path $root 'build.ps1')
if ($LASTEXITCODE -ne 0) { throw 'ARM build failed.' }
& python (Join-Path $root 'scripts\generate_texture_atlas.py')
if ($LASTEXITCODE -ne 0) { throw 'Texture-atlas generation failed.' }
& python (Join-Path $root 'scripts\generate_visual_catalog.py')
if ($LASTEXITCODE -ne 0) { throw 'Visual-catalog generation failed.' }
& python (Join-Path $root 'tests\test_visual_catalog.py')
if ($LASTEXITCODE -ne 0) { throw 'Visual-catalog checks failed.' }
$stage = Join-Path $root 'build\opk'
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force -Path $stage,$dist | Out-Null
Copy-Item -Force (Join-Path $root 'build\armv7\minenano') (Join-Path $stage 'minenano')
Copy-Item -Force (Join-Path $root 'assets\minenano.funkey-s.desktop') (Join-Path $stage 'minenano.funkey-s.desktop')
Copy-Item -Force (Join-Path $root 'assets\minenano-atlas.ppm') (Join-Path $stage 'minenano-atlas.ppm')
# Stage the catalog fresh: Copy-Item -Recurse copies the source directory
# INTO an existing destination (visual_catalog\visual_catalog), so a staging
# directory left over from a previous run doubled the payload on every
# rebuild. Remove the old tree first so the staged copy is always the
# source tree, exactly once.
$catalogStage = Join-Path $stage 'visual_catalog'
if (Test-Path $catalogStage) {
    Remove-Item -Recurse -Force $catalogStage
}
Copy-Item -Recurse -Force (Join-Path $root 'assets\visual_catalog') $catalogStage
$desktopPath = Join-Path $stage 'minenano.funkey-s.desktop'
$desktopText = [System.IO.File]::ReadAllText($desktopPath).TrimEnd("`r", "`n") + "`n`n"
[System.IO.File]::WriteAllText($desktopPath, $desktopText, [System.Text.UTF8Encoding]::new($false))
& python (Join-Path $root 'scripts\write_icon.py')
if ($LASTEXITCODE -ne 0) { throw 'Icon generation failed.' }
$mksquashfs = Get-Command mksquashfs -ErrorAction SilentlyContinue
# The repository vendors the packer, so look there before MSYS2: without this
# the script could not find the toolchain it ships with.
$vendored = Join-Path $root 'toolchain\squashfs-package\tools\squashfs-tools'
if (Test-Path (Join-Path $vendored 'mksquashfs.exe')) {
    $mksquashfsPath = Join-Path $vendored 'mksquashfs.exe'
} elseif ($mksquashfs) { $mksquashfsPath = $mksquashfs.Source }
elseif (Test-Path 'C:\msys64\usr\bin\mksquashfs.exe') {
    $mksquashfsPath = 'C:\msys64\usr\bin\mksquashfs.exe'
} else { throw 'mksquashfs not found. On MSYS2 run: pacman -S --needed squashfs-tools' }
$unsquashfs = Get-Command unsquashfs -ErrorAction SilentlyContinue
if (Test-Path (Join-Path $vendored 'unsquashfs.exe')) {
    $unsquashfsPath = Join-Path $vendored 'unsquashfs.exe'
} elseif ($unsquashfs) { $unsquashfsPath = $unsquashfs.Source }
elseif (Test-Path 'C:\msys64\usr\bin\unsquashfs.exe') {
    $unsquashfsPath = 'C:\msys64\usr\bin\unsquashfs.exe'
} else { throw 'unsquashfs not found; install the MSYS2 squashfs-tools package.' }
$opk = Join-Path $dist 'minenano.opk'
$tmpOpk = Join-Path $dist 'minenano.opk.tmp'
if (Test-Path $tmpOpk) { Remove-Item -LiteralPath $tmpOpk -Force }
& $mksquashfsPath $stage $tmpOpk -noappend -no-exports -no-xattrs -all-root -comp gzip -b 131072 -no-progress -p 'minenano m 0755 0 0'
if ($LASTEXITCODE -ne 0) { throw "OPK packing failed (exit $LASTEXITCODE)." }
$superblock = (& $unsquashfsPath -s $tmpOpk | Out-String)
if ($LASTEXITCODE -ne 0 -or $superblock -notmatch '(?m)^Compression gzip\s*$') {
    throw 'Temporary OPK is not a gzip-compressed SquashFS image.'
}
if (-not ('MinenanoAtomicMove' -as [type])) {
    Add-Type -TypeDefinition @'
using System.Runtime.InteropServices;
public static class MinenanoAtomicMove {
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool MoveFileEx(string existingFileName,
        string newFileName, uint flags);
}
'@
}
if (-not [MinenanoAtomicMove]::MoveFileEx($tmpOpk, $opk, 0x9)) {
    $errorCode = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
    throw "Atomic OPK replacement failed (Win32 error $errorCode)."
}
$hash = Get-FileHash -LiteralPath $opk -Algorithm SHA256
"$($hash.Hash.ToLower())  minenano.opk" | Set-Content -Encoding ascii (Join-Path $dist 'SHA256SUMS.txt')
Write-Host "Packed OPK: $opk"
