param([switch]$CheckOnly)

# Developer launcher for the Qwen runtime already installed on this computer.
$ErrorActionPreference = 'Stop'
$projectDirectory = Split-Path -Parent $PSScriptRoot
$releaseDirectory = Join-Path $projectDirectory 'build\bin\Release'
$hostExecutable = Join-Path $releaseDirectory 'AIFriendsCharacterHost.exe'
$controlExecutable = Join-Path $releaseDirectory 'control-center\AIFriendsControlCenter.exe'
$ttsDirectory = 'C:\AI\Qwen3-TTS'
$pythonExecutable = Join-Path $ttsDirectory '.venv\Scripts\python.exe'
$modelsDirectory = Join-Path $ttsDirectory 'models'
$benchmarkDirectory = Join-Path $ttsDirectory 'benchmark'
$referenceWav = Join-Path $benchmarkDirectory 'clone_2.wav'
$voiceConfigPath = Join-Path $env:LOCALAPPDATA 'AIFriendsNext\config\runtime_tuning.json'

foreach ($requiredFile in @($hostExecutable, $controlExecutable, $pythonExecutable,
        $referenceWav, $voiceConfigPath,
        (Join-Path $benchmarkDirectory 'fast_talker.py'),
        (Join-Path $benchmarkDirectory 'fast_code_predictor.py'),
        (Join-Path $benchmarkDirectory 'streaming_codec.py'),
        (Join-Path $releaseDirectory 'workers\tts\worker_main.py'))) {
    if (-not (Test-Path -LiteralPath $requiredFile -PathType Leaf)) {
        throw "Required file not found: $requiredFile"
    }
}

$voiceConfig = Get-Content -LiteralPath $voiceConfigPath -Raw -Encoding UTF8 | ConvertFrom-Json
if ($null -eq $voiceConfig.voice -or $null -eq $voiceConfig.voice.voiceProfile) {
    throw 'The saved voice configuration is incomplete. Open the app once to initialize it.'
}
$beforeSettings = $voiceConfig | ConvertTo-Json -Depth 64 -Compress
if ([string]::IsNullOrWhiteSpace($voiceConfig.voice.modelDir)) {
    $voiceConfig.voice.modelDir = Join-Path $modelsDirectory 'Qwen3-TTS-12Hz-1.7B-Base'
}
$selectedModel = [string]$voiceConfig.voice.modelDir
if (-not [System.IO.Path]::IsPathRooted($selectedModel)) {
    $selectedModel = Join-Path $releaseDirectory $selectedModel
}
if (-not (Test-Path -LiteralPath (Join-Path $selectedModel 'config.json') -PathType Leaf)) {
    throw "Selected model is unavailable: $selectedModel"
}
$voiceConfig.voice.enabled = $true
$voiceConfig.voice.modelDir = $selectedModel
$voiceConfig.voice.modelsRoot = $modelsDirectory
$voiceConfig.voice.benchmarkDir = $benchmarkDirectory
$existingReference = [string]$voiceConfig.voice.voiceProfile.referenceWav
if (-not [string]::IsNullOrWhiteSpace($existingReference) -and
        -not [System.IO.Path]::IsPathRooted($existingReference)) {
    $existingReference = Join-Path $releaseDirectory $existingReference
}
if (-not [string]::IsNullOrWhiteSpace($existingReference) -and
        (Test-Path -LiteralPath $existingReference -PathType Leaf)) {
    $voiceConfig.voice.voiceProfile.referenceWav = $existingReference
} else {
    $voiceConfig.voice.voiceProfile.referenceWav = $referenceWav
    $voiceConfig.voice.voiceProfile.referenceText = 'Okay. Yeah. I resent you. I love you. I respect you. But you know what? You blew it! And thanks to you.'
}

if ($CheckOnly) {
    Write-Output "Ready to launch: $hostExecutable"
    Write-Output "Python: $pythonExecutable"
    Write-Output "Model: $selectedModel"
    Write-Output 'Preflight passed. No saved settings were changed and no app was started.'
    return
}
if (Get-Process -Name AIFriendsCharacterHost -ErrorAction SilentlyContinue) {
    throw 'Please quit all running AI Friends instances from the tray first, then run this launcher again.'
}

$afterSettings = $voiceConfig | ConvertTo-Json -Depth 64 -Compress
if ($beforeSettings -ne $afterSettings) {
    $backupPath = $voiceConfigPath + '.before-local-voice-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff') + '.bak'
    $temporaryPath = $voiceConfigPath + '.local-voice-' + [guid]::NewGuid().ToString('N') + '.tmp'
    [System.IO.File]::WriteAllText($temporaryPath,
        ($voiceConfig | ConvertTo-Json -Depth 64), [System.Text.UTF8Encoding]::new($false))
    [System.IO.File]::Replace($temporaryPath, $voiceConfigPath, $backupPath)
    Write-Output "Previous settings backed up: $backupPath"
}

# This override is inherited by the launched app, not saved as a global variable.
$env:AI_FRIENDS_TTS_PYTHON = $pythonExecutable
Write-Output 'Starting AI Friends. Wait for voice readiness, then click the voice preview button.'
# These are the interactive product windows explicitly opened by this launcher.
$voiceHostProcess = Start-Process -FilePath $hostExecutable -WorkingDirectory $releaseDirectory `
    -WindowStyle Normal -PassThru
$null = $voiceHostProcess.WaitForInputIdle(10000)
Start-Process -FilePath $controlExecutable -ArgumentList '--page', 'voice' `
    -WorkingDirectory (Split-Path -Parent $controlExecutable) -WindowStyle Normal
