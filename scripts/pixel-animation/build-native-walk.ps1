param([string[]]$Directions = @())
$ErrorActionPreference = 'Stop'
$pixelRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$pixelPack = Join-Path $pixelRoot 'output\character-resources\xiaomian_chibi_walk_native_v1'
$pixelEditor = "$env:LOCALAPPDATA\Programs\AIFriendsTools\Aseprite-1.3.18.6\aseprite.exe"
$env:ASEPRITE_USER_FOLDER = Join-Path $pixelRoot 'build\animation-tools\qa-profile'
foreach ($pixelFolder in @('atlases','motion','stances','preview','review')) {
    New-Item -ItemType Directory -Path (Join-Path $pixelPack $pixelFolder) -Force | Out-Null
}
New-Item -ItemType Directory -Path (Join-Path $pixelRoot 'art\characters\xiaomian\walk-native-v1') -Force | Out-Null
$pixelData = Get-Content -LiteralPath (Join-Path $pixelPack 'masters.json') -Raw | ConvertFrom-Json
foreach ($pixelDirection in $pixelData.directions) {
    if ($Directions.Count -gt 0 -and $pixelDirection.id -notin $Directions) { continue }
    $pixelArgs = @('--batch', '--script-param', "root=$pixelRoot", '--script-param', "id=$($pixelDirection.id)",
        '--script-param', "cut=$($pixelDirection.legTop)", '--script-param', "left=$($pixelDirection.legLeft)",
        '--script-param', "right=$($pixelDirection.legRight)", '--script-param', "split=$($pixelDirection.splitX)",
        '--script-param', "profile=$($pixelDirection.profile.ToString().ToLowerInvariant())", '--script',
        (Join-Path $PSScriptRoot 'build-native-walk.lua'))
    & $pixelEditor @pixelArgs | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Native walk build failed: $($pixelDirection.id)" }
}
