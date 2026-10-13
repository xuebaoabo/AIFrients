$ErrorActionPreference = 'Stop'
$pixelRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$pixelPack = Join-Path $pixelRoot 'output\character-resources\xiaomian_standing_native_v1'
$pixelPreview = Join-Path $pixelPack 'preview'
New-Item -ItemType Directory -Path $pixelPreview -Force | Out-Null
$pixelData = Get-Content -LiteralPath (Join-Path $pixelPack 'timeline.json') -Raw
$pixelTemplate = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'standing-pilot-preview.html') -Raw
$pixelTemplate.Replace('__PILOT_DATA__', $pixelData) | Set-Content -LiteralPath (Join-Path $pixelPreview 'index.html') -Encoding utf8
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'standing-pilot-player.js') -Destination (Join-Path $pixelPreview 'player.js') -Force
Write-Output (Join-Path $pixelPreview 'index.html')
