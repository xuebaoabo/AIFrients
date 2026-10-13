[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string] $Configuration = 'Release'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path -Parent $PSScriptRoot
$projectPath = Join-Path $repositoryRoot 'apps\developer-tools\AIFriendsDeveloperTools.csproj'
$outputDirectory = Join-Path $repositoryRoot "build\bin\$Configuration\developer-tools"
$buildCommand = if ($Configuration -eq 'Debug') { 'build' } else { 'publish' }
$selfContained = if ($Configuration -eq 'Debug') { 'false' } else { 'true' }

& dotnet $buildCommand $projectPath --configuration $Configuration --runtime win-x64 `
    --self-contained $selfContained --output $outputDirectory --nologo
if ($LASTEXITCODE -ne 0) {
    throw "Developer Tools build failed with exit code $LASTEXITCODE."
}
$executable = Join-Path $outputDirectory 'AIFriendsDeveloperTools.exe'
if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
    throw 'The Developer Tools executable was not generated.'
}
Write-Host "Developer Tools ready: $executable"
