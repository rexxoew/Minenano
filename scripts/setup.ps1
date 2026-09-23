$ErrorActionPreference = 'Stop'
$requirements = @('zig', 'python')
foreach ($name in $requirements) {
    $tool = Get-Command $name -ErrorAction SilentlyContinue
    if (-not $tool) { throw "Required tool not found on PATH: $name" }
    Write-Host "$name : $($tool.Source)"
}
foreach ($name in @('mksquashfs', 'unsquashfs')) {
    $tool = Get-Command $name -ErrorAction SilentlyContinue
    $fallback = Join-Path 'C:\msys64\usr\bin' "$name.exe"
    if (-not $tool -and -not (Test-Path $fallback)) {
        throw "$name not found. Install MSYS2 squashfs-tools with pacman."
    }
    if ($tool) { Write-Host "$name : $($tool.Source)" }
    else { Write-Host "$name : $fallback" }
}
