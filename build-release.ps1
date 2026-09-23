$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
& (Join-Path $root 'tests\run.ps1')
if ($LASTEXITCODE -ne 0) { throw 'Game-logic checks failed.' }
& (Join-Path $root 'build-opk.ps1')
if ($LASTEXITCODE -ne 0) { throw 'OPK build failed.' }
& (Join-Path $root 'verify-opk.ps1')
if ($LASTEXITCODE -ne 0) { throw 'OPK verification failed.' }
$hash = Get-FileHash -LiteralPath (Join-Path $root 'dist\minenano.opk') -Algorithm SHA256
"$($hash.Hash.ToLower())  minenano.opk" | Set-Content -Encoding ascii (Join-Path $root 'dist\SHA256SUMS.txt')
Write-Host 'Release build complete.'
