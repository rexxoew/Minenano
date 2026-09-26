param(
    # Camera scenes to capture (the shared set in tests/preview_scenes.c plus
    # the UI scenes that also carry a camera).
    [string[]]$Scenes = @('flat', 'sky', 'climbing', 'water', 'low', 'far',
                          'high', 'descending', 'border', 'seam', 'region',
                          'worldgen'),
    [string]$OutDir = 'build\postfog'
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root $OutDir
New-Item -ItemType Directory -Force -Path $out | Out-Null
$atlas = Join-Path $root 'assets\minenano-atlas.ppm'
$exe = Join-Path $root 'build\tests\render_preview.exe'
$diff = Join-Path $root 'scripts\ppm_diff.py'
$toPng = Join-Path $root 'scripts\ppm_to_png.py'

$rows = @('scene,pixels_diff,pct_diff,max_delta,mean_delta_diff,mean_delta_frame,bbox')
$previewScript = Join-Path $PSScriptRoot 'render-preview.ps1'

foreach ($scene in $Scenes) {
    # A: shipping walk. render-preview.ps1 builds the harness, so the capture
    # never runs against a stale binary; B reuses that fresh binary so the two
    # frames differ in the cap flag alone. OutputName is relative to build\,
    # which is where render-preview.ps1 anchors its paths.
    $nameInBuild = '{0}\{1}_A' -f ($OutDir -replace '^build\\', ''), $scene
    & $previewScript -Overlay $scene -PostFogCap 0 `
        -OutputName $nameInBuild | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "capture A failed for scene '$scene'." }
    $ppmA = Join-Path $out "$scene`_A.ppm"
    $ppmB = Join-Path $out "$scene`_B.ppm"
    $aArgs = @($ppmB, $atlas, '0', '-0.18', '0.35', $scene, '0', '-1', '-1',
               '-1', '-1', '0', '240', '-1', '1')
    & $exe @aArgs
    if ($LASTEXITCODE -ne 0) { throw "capture B failed for scene '$scene'." }

    $json = Join-Path $out "$scene.json"
    $diffPpm = Join-Path $out "$scene`_DIFF.ppm"
    python $diff $ppmA $ppmB --diff $diffPpm --json $json | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "diff failed for scene '$scene'." }

    foreach ($ppm in @($ppmA, $ppmB, $diffPpm)) {
        $png = [System.IO.Path]::ChangeExtension($ppm, '.png')
        python $toPng $ppm $png | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "PNG conversion failed for $ppm." }
    }

    $stats = Get-Content $json -Raw | ConvertFrom-Json
    $bbox = if ($stats.bbox) { ($stats.bbox -join ' ') } else { '-' }
    $inv = [System.Globalization.CultureInfo]::InvariantCulture
    $row = '{0},{1},{2},{3},{4},{5},"{6}"' -f `
        $scene, $stats.pixels_diff, `
        $stats.pct_diff.ToString('F6', $inv), $stats.max_delta, `
        $stats.mean_delta_diff.ToString('F6', $inv), `
        $stats.mean_delta_frame.ToString('F6', $inv), $bbox
    $rows += $row
    Write-Host $row
}

$result = Join-Path $out 'summary.csv'
[System.IO.File]::WriteAllLines($result, $rows, [System.Text.Encoding]::ASCII)
Write-Host "Saved post-fog cap A/B summary: $result"
