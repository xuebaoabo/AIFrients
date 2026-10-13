param(
    [Parameter(Mandatory = $true)][string]$InputFile,
    [Parameter(Mandatory = $true)][string]$OutputDirectory,
    [ValidateRange(1, 256)][int]$Columns = 8,
    [string]$AsepritePath = "$env:LOCALAPPDATA\Programs\AIFriendsTools\Aseprite-1.3.18.6\aseprite.exe",
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
$pixelInput = (Get-Item -LiteralPath $InputFile).FullName
if ([IO.Path]::GetExtension($pixelInput) -notin @('.ase', '.aseprite')) {
    throw 'InputFile must be an .ase or .aseprite project.'
}
if (-not (Test-Path -LiteralPath $AsepritePath -PathType Leaf)) {
    throw "Aseprite was not found: $AsepritePath"
}
$pixelOutput = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputDirectory)
$pixelName = [IO.Path]::GetFileNameWithoutExtension($pixelInput)
$pixelSheet = Join-Path $pixelOutput "$pixelName.png"
$pixelData = Join-Path $pixelOutput "$pixelName.json"
foreach ($pixelTarget in @($pixelSheet, $pixelData)) {
    if ((Test-Path -LiteralPath $pixelTarget) -and -not $Force) {
        throw "Output already exists; use -Force to replace it: $pixelTarget"
    }
}
New-Item -ItemType Directory -Path $pixelOutput -Force | Out-Null

# Keep every frame's full canvas. No automatic trimming, scaling, or frame merging.
$pixelArguments = @(
    '--batch', '--list-layers', '--list-tags', '--list-slices', $pixelInput,
    '--sheet-type', 'rows', '--sheet-columns', "$Columns",
    '--format', 'json-array', '--sheet', $pixelSheet, '--data', $pixelData
)
& $AsepritePath @pixelArguments | Out-Host
if ($LASTEXITCODE -ne 0) { throw "Aseprite export failed: $LASTEXITCODE" }
if (-not (Test-Path -LiteralPath $pixelSheet) -or -not (Test-Path -LiteralPath $pixelData)) {
    throw 'Aseprite did not produce both the PNG sheet and JSON metadata.'
}
$pixelMetadata = Get-Content -LiteralPath $pixelData -Raw | ConvertFrom-Json
if (@($pixelMetadata.frames).Count -eq 0) { throw 'The export contains no frames.' }
[pscustomobject]@{
    Sheet = $pixelSheet
    Data = $pixelData
    Frames = @($pixelMetadata.frames).Count
    DurationMs = ($pixelMetadata.frames | Measure-Object -Property duration -Sum).Sum
}
