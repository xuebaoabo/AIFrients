param([switch]$Download)

$ErrorActionPreference = 'Stop'
$projectDirectory = Split-Path -Parent $PSScriptRoot
$toolDirectory = Join-Path $projectDirectory 'build\vulkan-toolchain'
$downloadDirectory = Join-Path $toolDirectory 'downloads'
New-Item -ItemType Directory -Path $downloadDirectory -Force | Out-Null
$components = @(
    @{Name='glslang-16.6.0.zip'; Url='https://github.com/KhronosGroup/glslang/releases/download/16.6.0/glslang-16.6.0-windows-x86_64-release.zip'; Hash='82BF434E69B9BB4829DE7E2B4BC2C5E7A7861E53D66CF75E5CC70F5F694A8D9B'; Directory='glslang'},
    @{Name='vulkan-headers-1.4.341.0.zip'; Url='https://codeload.github.com/KhronosGroup/Vulkan-Headers/zip/refs/tags/vulkan-sdk-1.4.341.0'; Hash='1A0EA8CE1F1F08BCF9A7E4962646BA6B2A09B40108CA516FC6A006E45C77CB65'; Directory='headers'}
)
foreach ($component in $components) {
    $archivePath = Join-Path $downloadDirectory $component.Name
    if (-not (Test-Path -LiteralPath $archivePath)) {
        if (-not $Download) { throw "Missing component: $archivePath. Pass -Download to fetch the pinned official archives." }
        Invoke-WebRequest -Uri $component.Url -OutFile $archivePath
    }
    if ((Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash -ne $component.Hash) {
        throw "Component checksum mismatch: $($component.Name)"
    }
    Expand-Archive -LiteralPath $archivePath -DestinationPath (Join-Path $toolDirectory $component.Directory) -Force
}
$vswherePath = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$installationDirectory = & $vswherePath -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $installationDirectory) { throw 'The MSVC x64 build tools are required.' }
$compilerVersion = Get-ChildItem -LiteralPath (Join-Path $installationDirectory 'VC\Tools\MSVC') -Directory | Sort-Object Name -Descending | Select-Object -First 1
$compilerDirectory = Join-Path $compilerVersion.FullName 'bin\Hostx64\x64'
$loaderPath = Join-Path $env:WINDIR 'System32\vulkan-1.dll'
if (-not (Test-Path -LiteralPath $loaderPath)) { throw 'Install the graphics driver with Vulkan support before preparing this build.' }
$exportRows = & (Join-Path $compilerDirectory 'dumpbin.exe') /exports $loaderPath
$exportNames = @($exportRows | ForEach-Object { if ($_ -match '^\s+\d+\s+[0-9A-F]+\s+[0-9A-F]+\s+(vk\w+)') { $Matches[1] } })
if ($exportNames.Count -lt 10) { throw 'Vulkan loader export inspection failed.' }
$libraryDirectory = Join-Path $toolDirectory 'lib'
New-Item -ItemType Directory -Path $libraryDirectory -Force | Out-Null
$definitionPath = Join-Path $libraryDirectory 'vulkan.def'
[IO.File]::WriteAllLines($definitionPath, @('LIBRARY vulkan-1.dll', 'EXPORTS') + $exportNames, [Text.Encoding]::ASCII)
& (Join-Path $compilerDirectory 'lib.exe') /nologo /machine:x64 "/def:$definitionPath" "/out:$(Join-Path $libraryDirectory 'vulkan.lib')"
if ($LASTEXITCODE -ne 0) { throw 'Vulkan import library generation failed.' }
& cmake -S (Join-Path $PSScriptRoot 'asr-vulkan-tools') -B (Join-Path $toolDirectory 'build') -A x64
if ($LASTEXITCODE -ne 0) { throw 'Compiler adapter configuration failed.' }
& cmake --build (Join-Path $toolDirectory 'build') --config Release --parallel 4
if ($LASTEXITCODE -ne 0) { throw 'Compiler adapter build failed.' }
$components | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $toolDirectory 'components.json') -Encoding utf8
Write-Output "Project-local Vulkan build tools prepared: $toolDirectory"
