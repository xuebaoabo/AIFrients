[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string] $Configuration = 'Release',
    [switch] $CheckOnly
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path -Parent $PSScriptRoot
$directory = Join-Path $repositoryRoot "build\bin\$Configuration\developer-tools"
$executable = Join-Path $directory 'AIFriendsDeveloperTools.exe'

if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
    throw "Developer Tools is not built. Run scripts\build-developer-tools.ps1 -Configuration $Configuration first. Expected: $executable"
}

if ($CheckOnly) {
    Write-Output "Ready to launch: $executable"
    Write-Output 'Preflight passed. No saved settings were changed and no app was started.'
    return
}

# This is the separate interactive developer application requested by this launcher.
Start-Process -FilePath $executable -WorkingDirectory $directory -WindowStyle Normal
