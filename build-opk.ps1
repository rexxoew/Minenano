$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
& (Join-Path $root 'build.ps1')
if ($LASTEXITCODE -ne 0) { throw 'ARM build failed.' }
& python (Join-Path $root 'scripts\generate_texture_atlas.py')
if ($LASTEXITCODE -ne 0) { throw 'Texture-atlas generation failed.' }
$stage = Join-Path $root 'build\opk'
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force -Path $stage,$dist | Out-Null
Copy-Item -Force (Join-Path $root 'build\armv7\minenano') (Join-Path $stage 'minenano')
Copy-Item -Force (Join-Path $root 'assets\minenano.funkey-s.desktop') (Join-Path $stage 'minenano.funkey-s.desktop')
Copy-Item -Force (Join-Path $root 'assets\minenano-atlas.ppm') (Join-Path $stage 'minenano-atlas.ppm')
$desktopPath = Join-Path $stage 'minenano.funkey-s.desktop'
$desktopText = [System.IO.File]::ReadAllText($desktopPath).TrimEnd("`r", "`n") + "`n`n"
[System.IO.File]::WriteAllText($desktopPath, $desktopText, [System.Text.UTF8Encoding]::new($false))
& python (Join-Path $root 'scripts\write_icon.py')
if ($LASTEXITCODE -ne 0) { throw 'Icon generation failed.' }
$mksquashfs = Get-Command mksquashfs -ErrorAction SilentlyContinue
if (-not $mksquashfs -and (Test-Path 'C:\msys64\usr\bin\mksquashfs.exe')) {
    $mksquashfsPath = 'C:\msys64\usr\bin\mksquashfs.exe'
} elseif ($mksquashfs) { $mksquashfsPath = $mksquashfs.Source }
else { throw 'mksquashfs not found. On MSYS2 run: pacman -S --needed squashfs-tools' }
$opk = Join-Path $dist 'minenano.opk'
if (Test-Path $opk) { Remove-Item -LiteralPath $opk -Force }
& $mksquashfsPath $stage $opk -noappend -no-exports -no-xattrs -all-root -comp gzip -b 131072 -no-progress -quiet -p 'minenano m 0755 0 0'
if ($LASTEXITCODE -ne 0) { throw "OPK packing failed (exit $LASTEXITCODE)." }
Write-Host "Packed OPK: $opk"
