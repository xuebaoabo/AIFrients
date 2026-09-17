[CmdletBinding()]
param()

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$OutputEncoding = [Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
$repositoryRoot = Split-Path -Parent $PSScriptRoot
$projectPath = Join-Path $repositoryRoot 'apps\package-studio\AIFriendsPackageStudio.csproj'
$publishDirectory = Join-Path $repositoryRoot 'build\tools\AIFriendsPackageStudio'

# The builder is a separate developer application. It is never part of the
# companion's CMake install tree or its installer/update payload.
& dotnet publish $projectPath --configuration Release --runtime win-x64 --self-contained true --output $publishDirectory --nologo
if ($LASTEXITCODE -ne 0) { throw "Package Studio publish failed with exit code $LASTEXITCODE." }
$executable = Join-Path $publishDirectory 'AIFriendsPackageStudio.exe'
if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
    throw 'The Package Studio executable was not generated.'
}
Write-Host "Package Studio ready: $executable"
