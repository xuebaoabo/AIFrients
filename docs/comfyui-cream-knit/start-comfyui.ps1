param([int]$Port = 8190)
$ErrorActionPreference = 'Stop'
$projectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$instanceRoot = 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI'
$modelConfig = 'C:\Users\13959\AppData\Roaming\Comfy Desktop\instance-model-paths\inst-1785297207835.yaml'
$runtimeRoot = Join-Path $projectRoot 'build\comfyui-validation'
foreach ($name in @('user', 'input', 'output', 'temp')) {
    New-Item -ItemType Directory -Path (Join-Path $runtimeRoot $name) -Force | Out-Null
}
foreach ($fileName in @('cream_knit_face_input.png', 'cream_knit_idle_rgba.png', 'cream_knit_feature_mask.png')) {
    $source = Join-Path $PSScriptRoot $fileName
    if (Test-Path -LiteralPath $source) {
        Copy-Item -LiteralPath $source -Destination (Join-Path $runtimeRoot "input\$fileName") -Force
    }
}
$workflowRoot = Join-Path $runtimeRoot 'user\default\workflows'
New-Item -ItemType Directory -Path $workflowRoot -Force | Out-Null
foreach ($fileName in @('qwen_expression_edit.workflow.json', 'qwen_expression_sprite.workflow.json')) {
    $source = Join-Path $PSScriptRoot $fileName
    if (Test-Path -LiteralPath $source) {
        Copy-Item -LiteralPath $source -Destination (Join-Path $workflowRoot $fileName) -Force
    }
}
$runningServer = $null
try {
    $runningServer = Invoke-RestMethod -Uri "http://127.0.0.1:$Port/system_stats" -TimeoutSec 3
} catch {
    # No server is listening yet; start the project instance below.
}
if ($runningServer.system.comfyui_version) {
    Write-Host "ComfyUI is already running: http://127.0.0.1:$Port"
    return
}
$databasePath = (Join-Path $runtimeRoot 'user\comfyui.db').Replace('\', '/')
Write-Host "ComfyUI: http://127.0.0.1:$Port"
Write-Host "Output: $(Join-Path $runtimeRoot 'output')"
& (Join-Path $instanceRoot '.venv\Scripts\python.exe') -B -s (Join-Path $instanceRoot 'main.py') `
    --base-directory $runtimeRoot --user-directory (Join-Path $runtimeRoot 'user') `
    --database-url "sqlite:///$databasePath" --temp-directory (Join-Path $runtimeRoot 'temp') `
    --extra-model-paths-config $modelConfig --listen 127.0.0.1 --port $Port `
    --disable-auto-launch --disable-all-custom-nodes --disable-api-nodes
exit $LASTEXITCODE
