$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$archive = Join-Path $PSScriptRoot 'zig-windows-x86_64-0.13.0.zip'
$destination = Join-Path $root 'toolchain'
$zigDirectory = Join-Path $destination 'zig-windows-x86_64-0.13.0'
$zig = Join-Path $zigDirectory 'zig.exe'

if (-not (Test-Path -LiteralPath $archive -PathType Leaf)) {
    throw "Pinned Zig archive is missing: $archive"
}
$expectedHash = '5516f53f20da44aedb263b94b39478fcb0c5959b12b5067f6f0dfa9f91b6dea0'
$actualHash = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actualHash -ne $expectedHash) {
    throw "Pinned Zig archive checksum mismatch: $actualHash"
}

if (-not (Test-Path -LiteralPath $zig -PathType Leaf)) {
    New-Item -ItemType Directory -Path $destination -Force | Out-Null
    Expand-Archive -LiteralPath $archive -DestinationPath $destination -Force
}

if (-not (Test-Path -LiteralPath $zig -PathType Leaf)) {
    throw "Zig extraction did not produce $zig"
}

$version = (& $zig version).Trim()
if ($version -ne '0.13.0') {
    throw "Expected Zig 0.13.0, got $version"
}
Write-Host "Ready: $zig ($version)"
