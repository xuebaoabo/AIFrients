param(
    [Parameter(Mandatory=$true)][string]$Out,
    [int]$Frames = 24,
    [int]$Width = 768,
    [int]$Height = 1152,
    [switch]$StillsOnly
)
$ErrorActionPreference = 'Stop'
$characterWorkspace = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$characterOutput = [IO.Path]::GetFullPath($Out)
if (-not $characterOutput.StartsWith($characterWorkspace + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Output must be inside this workspace.' }
if (Test-Path -LiteralPath (Join-Path $characterOutput 'render_manifest.json')) { throw 'Use a fresh output folder to preserve previous renders.' }
$characterRuntime = Join-Path $characterWorkspace 'build\cream-3d-render-runtime'
New-Item -ItemType Directory -Path $characterRuntime,$characterOutput,(Join-Path $characterRuntime 'appdata'),(Join-Path $characterRuntime 'localappdata') -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot '..\walk-3d-render\project.godot') -Destination $characterRuntime
Get-ChildItem -LiteralPath $PSScriptRoot -File | Where-Object { $_.Extension -in '.gd','.gdshader' } | Copy-Item -Destination $characterRuntime
$characterArguments = @('--path',$characterRuntime,'--script','res://render_character.gd','--audio-driver','Dummy',
    '--rendering-method','gl_compatibility','--rendering-driver','opengl3','--log-file',(Join-Path $characterOutput 'godot.log'),
    '--','--model',(Join-Path $characterWorkspace 'output\character-resources\walk_3d_trial_v1\source\UAL1_Standard.glb'),
    '--out',$characterOutput,'--frames',"$Frames",'--width',"$Width",'--height',"$Height",'--stills-only',($StillsOnly.IsPresent.ToString().ToLowerInvariant()))
$characterQuoted = $characterArguments | ForEach-Object { '"' + $_.Replace('"','\"').TrimEnd('\') + '"' }
$characterSavedAppData = $env:APPDATA
$characterSavedLocalAppData = $env:LOCALAPPDATA
try {
    $env:APPDATA = Join-Path $characterRuntime 'appdata'
    $env:LOCALAPPDATA = Join-Path $characterRuntime 'localappdata'
    $characterProcess = Start-Process -FilePath 'C:\Tools\Godot\godot.exe' -ArgumentList $characterQuoted -WorkingDirectory $characterRuntime `
        -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $characterOutput 'stdout.log') -RedirectStandardError (Join-Path $characterOutput 'stderr.log')
} finally { $env:APPDATA = $characterSavedAppData; $env:LOCALAPPDATA = $characterSavedLocalAppData }
Write-Output "Rendering character: PID $($characterProcess.Id), output $characterOutput"
$characterProcess.WaitForExit()
if ($characterProcess.ExitCode -ne 0 -or -not (Test-Path -LiteralPath (Join-Path $characterOutput 'render_manifest.json'))) {
    Get-Content -LiteralPath (Join-Path $characterOutput 'stderr.log') -ErrorAction SilentlyContinue
    throw 'Character rendering did not finish successfully.'
}
Write-Output 'Character render complete.'
