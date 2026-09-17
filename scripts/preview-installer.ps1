[CmdletBinding()]
param(
    [ValidateSet('ready', 'update', 'repair', 'progress', 'verifying', 'recovering', 'complete', 'warning', 'error')]
    [string] $State = 'update'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path -Parent $PSScriptRoot
$previewExecutable = Join-Path $repositoryRoot 'build\bin\Release\AIFriendsNextSetupStub.exe'
if (-not (Test-Path -LiteralPath $previewExecutable -PathType Leaf)) {
    throw 'Build the preview first: cmake --build build --config Release --target AIFriendsNextSetupStub'
}

# The native preview route never installs files, changes product registration,
# or launches the product, including when its primary or finish button is used.
Start-Process -FilePath $previewExecutable -ArgumentList "--preview=$($State.ToLowerInvariant())" -WindowStyle Normal
