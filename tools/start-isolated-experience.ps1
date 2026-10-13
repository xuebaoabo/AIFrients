param([string]$ValidationRoot = '')

$ErrorActionPreference = 'Stop'
$experienceRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..')).TrimEnd('\')

function Assert-ProjectPath([string]$Path) {
    $resolved = [IO.Path]::GetFullPath($Path)
    if (-not $resolved.StartsWith($experienceRoot + '\', [StringComparison]::OrdinalIgnoreCase)) {
        throw 'The startup path must stay inside this project.'
    }
    $ancestor = $resolved
    while ($ancestor -ne $experienceRoot) {
        if ((Test-Path -LiteralPath $ancestor) -and ((Get-Item -LiteralPath $ancestor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) {
            throw 'Redirected startup path refused.'
        }
        $ancestor = [IO.Path]::GetDirectoryName($ancestor)
    }
    return $resolved
}

function Open-ExistingHub($Session) {
    $pipe = New-Object IO.Pipes.NamedPipeClientStream('.', ('AIFriendsNext.ControlCenter.v1.' + $Session.instanceKey), [IO.Pipes.PipeDirection]::InOut)
    try {
        $pipe.Connect(5000)
        $payload = [Text.Encoding]::UTF8.GetBytes((@{protocolVersion=1; requestId=1; method='character.open-hub'; params=@{}} | ConvertTo-Json -Compress))
        $header = [BitConverter]::GetBytes([int]$payload.Length)
        $pipe.Write($header, 0, 4)
        $pipe.Write($payload, 0, $payload.Length)
        $pipe.Flush()
        $responseHeader = New-Object byte[] 4
        for ($index=0; $index -lt 4;) {
            $count = $pipe.Read($responseHeader, $index, 4-$index)
            if ($count -le 0) { throw 'Session ended during activation.' }
            $index += $count
        }
        $length = [BitConverter]::ToInt32($responseHeader, 0)
        if ($length -le 0 -or $length -gt 1048576) { throw 'Invalid session response.' }
        $response = New-Object byte[] $length
        for ($index=0; $index -lt $length;) {
            $count = $pipe.Read($response, $index, $length-$index)
            if ($count -le 0) { throw 'Session activation incomplete.' }
            $index += $count
        }
        $ack = [Text.Encoding]::UTF8.GetString($response) | ConvertFrom-Json
        if ($ack.method -ne 'character.open-hub.result' -or -not $ack.result.opened) {
            throw 'Existing experience could not reopen its menu.'
        }
    } finally {
        $pipe.Dispose()
    }
}

try {
    $manifestPath = Assert-ProjectPath (Join-Path $experienceRoot 'xiaomian-isolated-experience.json')
    $manifest = Get-Content -LiteralPath $manifestPath -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($manifest.schemaVersion -ne 1 -or $manifest.candidateDirectory -ne 'build/character-settings-ipc-20261005/bin/Release' -or $manifest.hostExecutable -ne 'AIFriendsCharacterHostExperiencePreferences.exe' -or $manifest.settingsExecutable -ne 'isolated-control-center/AIFriendsIsolatedCompanionPreferencesSettings.exe' -or $manifest.settingsAssembly -ne 'isolated-control-center/AIFriendsIsolatedCompanionPreferencesSettings.dll') {
        throw 'Unexpected experience manifest.'
    }
    $candidate = Assert-ProjectPath (Join-Path $experienceRoot $manifest.candidateDirectory)
    $executable = Assert-ProjectPath (Join-Path $candidate $manifest.hostExecutable)
    foreach ($check in @(@{path=$executable; sha=$manifest.hostSha256}, @{path=(Join-Path $candidate $manifest.settingsExecutable); sha=$manifest.settingsSha256}, @{path=(Join-Path $candidate $manifest.settingsAssembly); sha=$manifest.settingsAssemblySha256})) {
        $checkedPath = Assert-ProjectPath $check.path
        if (-not (Test-Path -LiteralPath $checkedPath -PathType Leaf)) {
            throw "Startup dependency missing: $checkedPath. Rebuild with tools/build-isolated-experience.ps1."
        }
        $candidateHash = [Security.Cryptography.SHA256]::Create()
        try { $actualSha = [BitConverter]::ToString($candidateHash.ComputeHash([IO.File]::ReadAllBytes($checkedPath))).Replace('-', '') } finally { $candidateHash.Dispose() }
        if ($check.sha -notmatch '^[a-fA-F0-9]{64}$' -or $actualSha -ne $check.sha) {
            throw 'Experience candidate SHA mismatch. Rebuild with tools/build-isolated-experience.ps1.'
        }
    }
    $profile = Assert-ProjectPath (Join-Path $candidate 'isolated-data/manual-companion-experience')
    $runtime = Assert-ProjectPath (Join-Path $candidate 'isolated-runtime/manual-companion-experience')
    if (-not [string]::IsNullOrWhiteSpace($ValidationRoot)) {
        $validation = if ([IO.Path]::IsPathRooted($ValidationRoot)) { Assert-ProjectPath $ValidationRoot } else { Assert-ProjectPath (Join-Path $experienceRoot $ValidationRoot) }
        $validationPrefix = Join-Path $experienceRoot 'output\validation\'
        if (-not $validation.StartsWith($validationPrefix, [StringComparison]::OrdinalIgnoreCase)) { throw 'Validation data must stay under output/validation.' }
        # Settings accepts profiles only below this candidate's isolated-data root.
        # Keep the evidence marker at ValidationRoot and derive a separate stable
        # private namespace; old validation data is retained in its original place.
        $validationHash = [Security.Cryptography.SHA256]::Create()
        try {
            $validationKey = [BitConverter]::ToString($validationHash.ComputeHash([Text.Encoding]::UTF8.GetBytes($validation.ToUpperInvariant()))).Replace('-', '').Substring(0,24)
        } finally { $validationHash.Dispose() }
        $profile = Assert-ProjectPath (Join-Path $candidate ('isolated-data/launcher-validation-' + $validationKey))
        $runtime = Assert-ProjectPath (Join-Path $candidate ('isolated-runtime/launcher-validation-' + $validationKey))
        $marker = Join-Path $validation 'launcher-validation.json'
        if (Test-Path -LiteralPath $validation) {
            if (-not (Test-Path -LiteralPath $marker -PathType Leaf)) { throw 'An existing directory without a launcher validation marker is refused.' }
            $identity = Get-Content -LiteralPath (Assert-ProjectPath $marker) -Raw -Encoding UTF8 | ConvertFrom-Json
            if ($identity.project -ne $experienceRoot -or $identity.schemaVersion -ne 1) { throw 'Unexpected launcher validation identity.' }
            if (($identity.PSObject.Properties.Name -contains 'profile' -and $identity.profile -ne $profile) -or ($identity.PSObject.Properties.Name -contains 'runtime' -and $identity.runtime -ne $runtime)) {
                throw 'Unexpected launcher validation paths.'
            }
        } else {
            New-Item -ItemType Directory -Path $validation | Out-Null
            @{schemaVersion=1; project=$experienceRoot; profile=$profile; runtime=$runtime} | ConvertTo-Json | Set-Content -LiteralPath $marker -Encoding UTF8
        }
    }
    foreach ($entry in @{TEMP=(Join-Path $runtime 'temp'); TMP=(Join-Path $runtime 'temp'); APPDATA=(Join-Path $runtime 'appdata'); LOCALAPPDATA=(Join-Path $runtime 'localappdata')}.GetEnumerator()) {
        $directory = Assert-ProjectPath $entry.Value
        New-Item -ItemType Directory -Path $directory -Force | Out-Null
        [Environment]::SetEnvironmentVariable($entry.Key, $directory, 'Process')
    }
    $env:DOTNET_GENERATE_ASPNET_CERTIFICATE = 'false'
    $env:DOTNET_SKIP_FIRST_TIME_EXPERIENCE = '1'
    $env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'
    $hash = [Security.Cryptography.SHA256]::Create()
    $mutexName = 'Local\AIFriendsNext.ExperienceLauncher.' + ([BitConverter]::ToString($hash.ComputeHash([Text.Encoding]::UTF8.GetBytes(($experienceRoot+'|'+$profile).ToUpperInvariant()))).Replace('-', '').Substring(0,24))
    $mutex = New-Object Threading.Mutex($false, $mutexName)
    $owns = $false
    try {
        try { $owns = $mutex.WaitOne(0) } catch [Threading.AbandonedMutexException] { $owns = $true }
        if (-not $owns) { Write-Host 'The experience is starting. Please try again shortly.'; exit 0 }
        $logs = Join-Path $profile 'logs'
        $descriptors = if (Test-Path -LiteralPath $logs) { @(Get-ChildItem -LiteralPath $logs -Filter 'character-session-*.json' -File | Sort-Object LastWriteTimeUtc -Descending) } else { @() }
        foreach ($descriptor in $descriptors) {
            $session = Get-Content -LiteralPath (Assert-ProjectPath $descriptor.FullName) -Raw -Encoding UTF8 | ConvertFrom-Json
            if (-not $session.experienceHub -or $session.instanceKey -notmatch '^character-[a-f0-9]{32}$' -or $session.dataRoot -ne $profile -or $session.hostProcessId -eq 44548) { continue }
            $process = Get-Process -Id $session.hostProcessId -ErrorAction SilentlyContinue
            if ($process -and ($process.Path -eq (Join-Path $candidate 'AIFriendsCharacterHostExperience.exe') -or $process.Path -eq (Join-Path $candidate 'AIFriendsCharacterHostExperienceStyle.exe'))) {
                throw 'An older private experience is open. Close it from its menu before reopening this entry.'
            }
            if (-not $process -or $process.Path -ne $executable) { continue }
            Open-ExistingHub $session
            Write-Host 'Existing private experience reopened.'
            exit 0
        }
        Write-Host "Starting current source candidate: $executable"
        $started = Start-Process -FilePath $executable -WorkingDirectory $candidate -ArgumentList @('--isolated-data-root', ([char]34+$profile+[char]34), '--isolated-character-session', '--isolated-companion-hub') -PassThru -WindowStyle Normal
        $deadline = [DateTime]::UtcNow.AddSeconds(35)
        $ready = $false
        while ([DateTime]::UtcNow -lt $deadline -and -not $started.HasExited) {
            if (Test-Path -LiteralPath $logs) {
                foreach ($file in @(Get-ChildItem -LiteralPath $logs -Filter 'character-session-*.json' -File)) {
                    try {
                        $newSession = Get-Content -LiteralPath (Assert-ProjectPath $file.FullName) -Raw -Encoding UTF8 | ConvertFrom-Json
                        if ($newSession.hostProcessId -eq $started.Id -and $newSession.experienceHub -and $newSession.dataRoot -eq $profile) { $ready=$true; break }
                    } catch { }
                }
            }
            if ($ready) { break }
            Start-Sleep -Milliseconds 100
        }
        $mutex.ReleaseMutex()
        $owns = $false
        if ($ready) { Write-Host 'Private companion hub ready.' }
        $started.WaitForExit()
        if (-not $ready) { throw 'The companion hub did not become ready. Review the private profile logs.' }
        exit $started.ExitCode
    } finally {
        if ($owns) { $mutex.ReleaseMutex() }
        $mutex.Dispose()
        $hash.Dispose()
    }
} catch {
    Write-Error ('Xiaomian startup failed: ' + $_.Exception.Message) -ErrorAction Continue
    exit 1
}
