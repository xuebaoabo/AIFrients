param(
    [switch]$Build,
    [switch]$Install
)

$ErrorActionPreference = 'Stop'
$pixelRoot = Split-Path -Parent $PSScriptRoot
$pixelWork = Join-Path $pixelRoot 'build\animation-tools'
$pixelVersion = '1.3.18.6'
$pixelSource = Join-Path $pixelWork 'aseprite-source'
$pixelSkia = Join-Path $pixelWork 'skia-m124'
$pixelBuild = Join-Path $pixelWork 'aseprite-build'
$pixelVs = 'C:\Program Files\Microsoft Visual Studio\18\Professional'
$pixelCMake = 'C:\Program Files\CMake\bin\cmake.exe'
$pixelNinja = Join-Path $pixelVs 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$pixelVcVars = Join-Path $pixelVs 'VC\Auxiliary\Build\vcvars64.bat'
$pixelInstall = Join-Path $env:LOCALAPPDATA "Programs\AIFriendsTools\Aseprite-$pixelVersion"

$pixelPackages = @(
    @{ Name="Aseprite-v$pixelVersion-Source.zip"; Url="https://github.com/aseprite/aseprite/releases/download/v$pixelVersion/Aseprite-v$pixelVersion-Source.zip"; Hash='FA9DD07A0C2A5EC91A4166333296BBB9E5C237933B59875D0CFEE849D2358306'; Destination=$pixelSource },
    @{ Name='Skia-Windows-Release-x64.zip'; Url='https://github.com/aseprite/skia/releases/download/m124-08a5439a6b/Skia-Windows-Release-x64.zip'; Hash='5A371A4B2819BB4EB96E36CD75FA623585E1D5477E253A970302B6F2471B6934'; Destination=$pixelSkia }
)

# Hashes pin the archives retrieved from the official HTTPS release URLs.
# These are locally recorded hashes, not a claim of a separate vendor signature.
New-Item -ItemType Directory -Path (Join-Path $pixelWork 'downloads') -Force | Out-Null
Add-Type -AssemblyName System.IO.Compression.FileSystem
foreach ($pixelPackage in $pixelPackages) {
    $pixelArchive = Join-Path $pixelWork ('downloads\' + $pixelPackage.Name)
    if (-not (Test-Path -LiteralPath $pixelArchive)) {
        Invoke-WebRequest -Uri $pixelPackage.Url -OutFile $pixelArchive -TimeoutSec 240
    }
    if ((Get-FileHash -LiteralPath $pixelArchive -Algorithm SHA256).Hash -ne $pixelPackage.Hash) {
        throw "Archive hash differs from the pinned download: $($pixelPackage.Name)"
    }
    $pixelStamp = Join-Path $pixelPackage.Destination '.aifriends-extracted.json'
    if (Test-Path -LiteralPath $pixelStamp) { continue }
    if (Test-Path -LiteralPath $pixelPackage.Destination) {
        throw "Unstamped extraction directory already exists: $($pixelPackage.Destination)"
    }
    $pixelDestination = [System.IO.Path]::GetFullPath($pixelPackage.Destination)
    $pixelPrefix = $pixelDestination.TrimEnd('\') + '\'
    $pixelZip = [System.IO.Compression.ZipFile]::OpenRead($pixelArchive)
    try {
        foreach ($pixelEntry in $pixelZip.Entries) {
            $pixelTarget = [System.IO.Path]::GetFullPath((Join-Path $pixelDestination $pixelEntry.FullName))
            if (-not $pixelTarget.StartsWith($pixelPrefix, [StringComparison]::OrdinalIgnoreCase)) {
                throw "Archive entry leaves its extraction directory: $($pixelEntry.FullName)"
            }
        }
    } finally { $pixelZip.Dispose() }
    [System.IO.Compression.ZipFile]::ExtractToDirectory($pixelArchive, $pixelDestination)
    @{source=$pixelPackage.Url;sha256=$pixelPackage.Hash} | ConvertTo-Json | Set-Content -LiteralPath $pixelStamp -Encoding utf8
}

if ($Build) {
    foreach ($pixelTool in @($pixelCMake,$pixelNinja,$pixelVcVars)) {
        if (-not (Test-Path -LiteralPath $pixelTool)) { throw "Missing build tool: $pixelTool" }
    }
    if (-not (Test-Path -LiteralPath (Join-Path $pixelSource 'CMakeLists.txt'))) { throw 'The source archive layout is unexpected.' }
    if (-not (Test-Path -LiteralPath (Join-Path $pixelSkia 'out\Release-x64\skia.lib'))) { throw 'The Skia archive layout is unexpected.' }
    New-Item -ItemType Directory -Path $pixelBuild -Force | Out-Null
    $pixelBuildCmd = Join-Path $pixelWork 'build-aseprite.cmd'
    @"
@echo off
call "$pixelVcVars" > "$pixelWork\msvc-environment.log" 2>&1
if errorlevel 1 exit /b 1
set VSLANG=1033
"$pixelCMake" -S "$pixelSource" -B "$pixelBuild" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="$pixelNinja" -DLAF_BACKEND=skia -DSKIA_DIR="$pixelSkia" -DSKIA_LIBRARY_DIR="$pixelSkia\out\Release-x64" -DSKIA_LIBRARY="$pixelSkia\out\Release-x64\skia.lib"
if errorlevel 1 exit /b 1
"$pixelCMake" --build "$pixelBuild" --target aseprite --parallel 4
exit /b %errorlevel%
"@ | Set-Content -LiteralPath $pixelBuildCmd -Encoding ascii
    & $env:ComSpec /d /c $pixelBuildCmd
    if ($LASTEXITCODE -ne 0) { throw "Aseprite build failed with exit code $LASTEXITCODE." }
}

if ($Install) {
    $pixelBin = Join-Path $pixelBuild 'bin'
    $pixelExe = Join-Path $pixelBin 'aseprite.exe'
    if (-not (Test-Path -LiteralPath $pixelExe)) { throw 'Build Aseprite before installation.' }
    $pixelOwner = Join-Path $pixelInstall 'aifriends-tool.json'
    if ((Test-Path -LiteralPath $pixelInstall) -and -not (Test-Path -LiteralPath $pixelOwner)) {
        throw "Refusing to overwrite an unrelated installation: $pixelInstall"
    }
    New-Item -ItemType Directory -Path $pixelInstall -Force | Out-Null
    Get-ChildItem -LiteralPath $pixelBin | ForEach-Object {
        Copy-Item -LiteralPath $_.FullName -Destination $pixelInstall -Recurse -Force
    }
    Copy-Item -LiteralPath (Join-Path $pixelSource 'EULA.txt') -Destination (Join-Path $pixelInstall 'EULA.txt') -Force
    $pixelToolInfo = @{name='Aseprite';version=$pixelVersion;source='https://github.com/aseprite/aseprite';build='local self-build';exe=(Join-Path $pixelInstall 'aseprite.exe');sha256=(Get-FileHash -LiteralPath (Join-Path $pixelInstall 'aseprite.exe')).Hash;installed_at=(Get-Date).ToString('o')}
    $pixelToolInfo | ConvertTo-Json | Set-Content -LiteralPath $pixelOwner -Encoding utf8
    $pixelToolInfo | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $pixelWork 'toolchain.json') -Encoding utf8
    Write-Output $pixelToolInfo.exe
}

if (-not $Build -and -not $Install) {
    Write-Output "Prepared source: $pixelSource"
    Write-Output "Prepared Skia: $pixelSkia"
}
