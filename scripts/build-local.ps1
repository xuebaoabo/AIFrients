[CmdletBinding()]
param(
    [ValidateSet('Debug', 'Release')]
    [string] $Configuration = 'Release',
    [ValidateRange(1, 64)]
    [int] $Parallel = 4
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
$repositoryRoot = Split-Path -Parent $PSScriptRoot
$buildDirectory = Join-Path $repositoryRoot 'build'

foreach ($tool in @('cmake', 'dotnet')) {
    if (-not (Get-Command $tool -CommandType Application -ErrorAction SilentlyContinue)) {
        throw "Required build tool is missing from PATH: $tool."
    }
}

# Configure first so a cleaned build directory can be rebuilt. Preserve the
# generator selected by an existing cache; new Windows builds use x64.
$configureArguments = @('-S', $repositoryRoot, '-B', $buildDirectory)
if (-not (Test-Path -LiteralPath (Join-Path $buildDirectory 'CMakeCache.txt') -PathType Leaf)) {
    $configureArguments += @('-A', 'x64')
}
& cmake @configureArguments
if ($LASTEXITCODE -ne 0) {
    throw "CMake configuration failed with exit code $LASTEXITCODE."
}

& cmake --build $buildDirectory --config $Configuration `
    --target AIFriendsCharacterHost AIFriendsControlCenter --parallel $Parallel
if ($LASTEXITCODE -ne 0) {
    throw "Local build failed with exit code $LASTEXITCODE."
}

$runtimeDirectory = Join-Path $buildDirectory "bin\$Configuration"
foreach ($relativePath in @('AIFriendsCharacterHost.exe', 'control-center\AIFriendsControlCenter.exe')) {
    $executable = Join-Path $runtimeDirectory $relativePath
    if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
        throw "The local executable was not generated: $executable"
    }
    Write-Host "Ready: $executable"
}
