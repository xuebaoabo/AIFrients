param(
    [Parameter(Mandatory=$true)][string]$Model,
    [string]$Animation = 'Walk_Loop',
    [Parameter(Mandatory=$true)][string]$Out,
    [int]$Frames = 24,
    [int]$Width = 512,
    [int]$Height = 768,
    [string]$Directions = 'front,front_right,right,back_right,back,back_left,left,front_left',
    [double]$FrontYaw = 0,
    [double]$OrthoSize = 0,
    [switch]$FullSize,
    [switch]$Probe,
    [switch]$Inspect,
    [string]$Godot = 'C:\Tools\Godot\godot.exe'
)
$ErrorActionPreference = 'Stop'
$workspace = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$outputPath = [IO.Path]::GetFullPath($Out)
$modelPath = (Resolve-Path -LiteralPath $Model).Path
if (-not ($outputPath.StartsWith($workspace + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase))) {
    throw 'Output must be inside this workspace.'
}
if (-not (Test-Path -LiteralPath $Godot -PathType Leaf)) { throw "Godot executable not found: $Godot" }
if (Test-Path -LiteralPath (Join-Path $outputPath 'render_manifest.json')) {
    throw 'This output already contains a render manifest. Use a new directory to preserve the previous run.'
}
$runtime = Join-Path $workspace 'build\walk-3d-render-runtime'
$appData = Join-Path $runtime 'appdata'
$localAppData = Join-Path $runtime 'localappdata'
New-Item -ItemType Directory -Path $runtime,$appData,$localAppData,$outputPath -Force | Out-Null
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'project.godot') -Destination $runtime
Copy-Item -LiteralPath (Join-Path $PSScriptRoot 'render_glb.gd') -Destination $runtime
$arguments = @('--path',$runtime,'--script','res://render_glb.gd','--audio-driver','Dummy',
    '--log-file',(Join-Path $outputPath 'godot.log'))
if ($Inspect) { $arguments += '--headless' }
else { $arguments += @('--rendering-method','gl_compatibility','--rendering-driver','opengl3') }
$arguments += @('--','--model',$modelPath,'--animation',$Animation,'--out',$outputPath,
    '--frames',"$Frames",'--width',"$Width",'--height',"$Height",'--directions',$Directions,
    '--front-yaw',$FrontYaw.ToString([Globalization.CultureInfo]::InvariantCulture))
if ($OrthoSize -gt 0) { $arguments += @('--ortho-size',$OrthoSize.ToString([Globalization.CultureInfo]::InvariantCulture)) }
if ($FullSize) { $arguments += '--fullsize' }
if ($Probe) { $arguments += '--probe' }
if ($Inspect) { $arguments += '--inspect' }
# Start-Process joins arguments into a Windows command line; quote each value,
# including the model's directories containing spaces and square brackets.
$quotedArguments = $arguments | ForEach-Object { '"' + ($_.Replace('"','\"').TrimEnd('\')) + '"' }
$savedAppData = $env:APPDATA
$savedLocalAppData = $env:LOCALAPPDATA
try {
    $env:APPDATA = $appData
    $env:LOCALAPPDATA = $localAppData
    $renderProcess = Start-Process -FilePath $Godot -ArgumentList $quotedArguments -WorkingDirectory $runtime `
        -WindowStyle Hidden -PassThru -RedirectStandardOutput (Join-Path $outputPath 'stdout.log') `
        -RedirectStandardError (Join-Path $outputPath 'stderr.log')
} finally {
    $env:APPDATA = $savedAppData
    $env:LOCALAPPDATA = $savedLocalAppData
}
Write-Host "Godot PID $($renderProcess.Id). Logs: $outputPath"
$renderProcess.WaitForExit()
if ($renderProcess.ExitCode -ne 0) {
    Get-Content -LiteralPath (Join-Path $outputPath 'stderr.log') -ErrorAction SilentlyContinue
    throw "Godot failed with exit code $($renderProcess.ExitCode)"
}
$result = if ($Inspect) { Join-Path $outputPath 'model_inspection.json' } else { Join-Path $outputPath 'render_manifest.json' }
if (-not (Test-Path -LiteralPath $result -PathType Leaf)) {
    Get-Content -LiteralPath (Join-Path $outputPath 'stderr.log') -ErrorAction SilentlyContinue
    throw 'Godot exited without producing the expected manifest.'
}
Write-Host "Complete: $result"
