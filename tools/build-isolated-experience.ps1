param([string]$BuildDirectory = 'build/native-current')
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..')).TrimEnd('\')
$nativeBuild = if ([IO.Path]::IsPathRooted($BuildDirectory)) { [IO.Path]::GetFullPath($BuildDirectory) } else { [IO.Path]::GetFullPath((Join-Path $projectRoot $BuildDirectory)) }
if (-not $nativeBuild.StartsWith($projectRoot + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Build directory must be inside this project.' }
foreach ($prefix in @($nativeBuild, (Join-Path $projectRoot 'xiaomian-isolated-experience.json'), (Join-Path $projectRoot 'build/character-settings-ipc-20261005/bin/Release/AIFriendsCharacterHostExperiencePreferences.exe'), (Join-Path $projectRoot 'build/character-settings-ipc-20261005/bin/Release/tts-python.development.txt'))) {
    $ancestor = $prefix
    while ($ancestor -ne $projectRoot) {
        if ((Test-Path -LiteralPath $ancestor) -and ((Get-Item -LiteralPath $ancestor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Redirected build path refused.' }
        $ancestor = [IO.Path]::GetDirectoryName($ancestor)
    }
}
$manifestPath = Join-Path $projectRoot 'xiaomian-isolated-experience.json'
$manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
if ($manifest.candidateDirectory -ne 'build/character-settings-ipc-20261005/bin/Release' -or $manifest.hostExecutable -ne 'AIFriendsCharacterHostExperiencePreferences.exe' -or $manifest.settingsExecutable -ne 'isolated-control-center/AIFriendsIsolatedCompanionPreferencesSettings.exe' -or $manifest.settingsAssembly -ne 'isolated-control-center/AIFriendsIsolatedCompanionPreferencesSettings.dll') { throw 'Unexpected isolated entry manifest.' }
$runtime = Join-Path $projectRoot $manifest.candidateDirectory
$native = Join-Path $runtime $manifest.hostExecutable
$descriptor = Join-Path $runtime 'tts-python.development.txt'
$descriptorSha = (Get-FileHash -LiteralPath $descriptor -Algorithm SHA256).Hash
$pythonPath = (Get-Content -LiteralPath $descriptor -Raw -Encoding UTF8).Trim()
foreach ($entry in @(@{path=$manifest.settingsExecutable;sha=$manifest.settingsSha256}, @{path=$manifest.settingsAssembly;sha=$manifest.settingsAssemblySha256})) {
    if ((Get-FileHash -LiteralPath (Join-Path $runtime $entry.path) -Algorithm SHA256).Hash -ne $entry.sha) { throw 'Existing settings dependency SHA mismatch.' }
}
New-Item -ItemType Directory -Path $nativeBuild -Force | Out-Null
if (Test-Path -LiteralPath $native) {
    $oldSha = (Get-FileHash -LiteralPath $native -Algorithm SHA256).Hash
    $backup = Join-Path $nativeBuild ('entry-before-build-' + $oldSha + '.exe')
    if ((Test-Path -LiteralPath $backup) -and ((Get-Item -LiteralPath $backup -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Redirected backup refused.' }
    if (-not (Test-Path -LiteralPath $backup)) { Copy-Item -LiteralPath $native -Destination $backup }
    if ((Get-FileHash -LiteralPath $backup -Algorithm SHA256).Hash -ne $oldSha) { throw 'Retained native copy verification failed.' }
}
$processTemp = Join-Path $nativeBuild 'process-temp'
$userProps = Join-Path $nativeBuild 'empty-msbuild-userprops'
foreach ($childPath in @($processTemp,$userProps)) {
    if ((Test-Path -LiteralPath $childPath) -and ((Get-Item -LiteralPath $childPath -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Redirected process directory refused.' }
}
New-Item -ItemType Directory -Path $processTemp,$userProps -Force | Out-Null
$environmentBefore = @{}
$environmentChanges = @{ TEMP=$processTemp; TMP=$processTemp; DOTNET_GENERATE_ASPNET_CERTIFICATE='false'; DOTNET_SKIP_FIRST_TIME_EXPERIENCE='1'; DOTNET_CLI_TELEMETRY_OPTOUT='1'; MSBUILDDISABLENODEREUSE='1' }
try {
    foreach ($key in $environmentChanges.Keys) {
        $environmentBefore[$key] = [Environment]::GetEnvironmentVariable($key, 'Process')
        [Environment]::SetEnvironmentVariable($key, $environmentChanges[$key], 'Process')
    }
    & cmake -S $projectRoot -B $nativeBuild ('-DAIFRIENDS_CHARACTER_HOST_OUTPUT_NAME=' + [IO.Path]::GetFileNameWithoutExtension($manifest.hostExecutable)) ('-DAIFRIENDS_RUNTIME_OUTPUT_ROOT=' + [IO.Path]::GetDirectoryName($runtime)) ('-DAIFRIENDS_DEVELOPMENT_TTS_PYTHON=' + $pythonPath) ('-DCMAKE_VS_GLOBALS=UserRootDir=' + $userProps + '/')
    if ($LASTEXITCODE -ne 0) { throw 'Native source configuration failed.' }
    & cmake --build $nativeBuild --config Release --target AIFriendsCharacterHost -- /m:2 /nodeReuse:false
    if ($LASTEXITCODE -ne 0) { throw 'Native source build failed; retained previous executable is available.' }
    if ((Get-FileHash -LiteralPath $descriptor -Algorithm SHA256).Hash -ne $descriptorSha) { throw 'Existing voice runtime descriptor changed.' }
    $currentManifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
    if (($currentManifest | ConvertTo-Json -Depth 8 -Compress) -ne ($manifest | ConvertTo-Json -Depth 8 -Compress)) { throw 'Entry manifest changed during build; preserve it for review.' }
    $manifest.hostSha256 = (Get-FileHash -LiteralPath $native -Algorithm SHA256).Hash
    $manifest | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $manifestPath -Encoding UTF8
    Write-Host 'Source build complete; isolated entry SHA synchronized.'
} finally {
    foreach ($key in $environmentBefore.Keys) { [Environment]::SetEnvironmentVariable($key, $environmentBefore[$key], 'Process') }
}
