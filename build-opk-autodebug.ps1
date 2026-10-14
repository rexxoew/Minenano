$ErrorActionPreference = 'Stop'
# Packages the diagnostics build as its own OPK. It stages into a different
# directory and writes a different dist file, and it never rewrites
# dist/minenano.opk or dist/SHA256SUMS.txt: the shipping artifact is verified
# byte-for-byte by verify-opk-autodebug.ps1 after this runs.
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
& (Join-Path $root 'build-autodebug.ps1')
if ($LASTEXITCODE -ne 0) { throw 'ARM autodebug build failed.' }
& python (Join-Path $root 'scripts\generate_texture_atlas.py')
if ($LASTEXITCODE -ne 0) { throw 'Texture-atlas generation failed.' }
$stage = Join-Path $root 'build\opk-autodebug'
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force -Path $stage,$dist | Out-Null
Copy-Item -Force (Join-Path $root 'build\armv7\minenano-autodebug') `
    (Join-Path $stage 'minenano-autodebug')
Copy-Item -Force (Join-Path $root 'assets\minenano-autodebug.funkey-s.desktop') `
    (Join-Path $stage 'minenano-autodebug.funkey-s.desktop')
Copy-Item -Force (Join-Path $root 'assets\minenano-atlas.ppm') `
    (Join-Path $stage 'minenano-atlas.ppm')
$catalogStage = Join-Path $stage 'visual_catalog'
if (Test-Path $catalogStage) { Remove-Item -Recurse -Force $catalogStage }
Copy-Item -Recurse -Force (Join-Path $root 'assets\visual_catalog') $catalogStage
# Same launcher rule as the game's OPK: the metadata must end with an empty
# line. The diagnostic entry is a distinct Name/Exec/Icon, so the launcher
# cannot confuse the two.
$desktopPath = Join-Path $stage 'minenano-autodebug.funkey-s.desktop'
$desktopText = [System.IO.File]::ReadAllText($desktopPath).TrimEnd("`r", "`n") + "`n`n"
[System.IO.File]::WriteAllText($desktopPath, $desktopText, [System.Text.UTF8Encoding]::new($false))
# --debug draws the amber frame, so the two entries differ at 32x32 too.
& python (Join-Path $root 'scripts\write_icon.py') `
    (Join-Path $stage 'minenano-autodebug.png') --debug
if ($LASTEXITCODE -ne 0) { throw 'Icon generation failed.' }
$mksquashfs = Get-Command mksquashfs -ErrorAction SilentlyContinue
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
$opk = Join-Path $dist 'minenano-autodebug.opk'
$tmpOpk = Join-Path $dist 'minenano-autodebug.opk.tmp'
if (Test-Path $tmpOpk) { Remove-Item -LiteralPath $tmpOpk -Force }
& $mksquashfsPath $stage $tmpOpk -noappend -no-exports -no-xattrs -all-root `
    -comp gzip -b 131072 -no-progress `
    -p 'minenano-autodebug m 0755 0 0' -p 'minenano-autodebug.png m 0644 0 0'
if ($LASTEXITCODE -ne 0) { throw "OPK packing failed (exit $LASTEXITCODE)." }
$superblock = (& $unsquashfsPath -s $tmpOpk | Out-String)
if ($LASTEXITCODE -ne 0 -or $superblock -notmatch '(?m)^Compression gzip\s*$') {
    throw 'Temporary autodebug OPK is not a gzip-compressed SquashFS image.'
}
if (Test-Path $opk) { Remove-Item -LiteralPath $opk -Force }
Move-Item -LiteralPath $tmpOpk -Destination $opk
$hash = Get-FileHash -LiteralPath $opk -Algorithm SHA256
"$($hash.Hash.ToLower())  minenano-autodebug.opk" | Set-Content -Encoding ascii `
    (Join-Path $dist 'SHA256SUMS-autodebug.txt')
Write-Host "Packed autodebug OPK: $opk"
