param([int]$Port = 8190)
$ErrorActionPreference = 'Stop'
$h3ProjectRoot = (Resolve-Path (Join-Path $PSScriptRoot '..\..\..')).Path
$h3InstanceRoot = 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI'
$h3ModelConfig = 'C:\Users\13959\AppData\Roaming\Comfy Desktop\instance-model-paths\inst-1785297207835.yaml'
$h3RuntimeRoot = Join-Path $h3ProjectRoot 'build\comfyui-validation'
$h3Existing = $null
try { $h3Existing = Invoke-RestMethod -Uri "http://127.0.0.1:$Port/system_stats" -TimeoutSec 2 } catch { }
if ($h3Existing) { throw "Port $Port already has a running service; this script never interrupts or replaces it." }
$h3Database = (Join-Path $h3RuntimeRoot 'user\comfyui.db').Replace('\', '/')
Write-Host "Project-only H3 profile: cache-none, 8 GiB reserved VRAM, no pinned memory or async offload."
Write-Host "ComfyUI: http://127.0.0.1:$Port"
& (Join-Path $h3InstanceRoot '.venv\Scripts\python.exe') -B -s (Join-Path $h3InstanceRoot 'main.py') `
    --base-directory $h3RuntimeRoot --user-directory (Join-Path $h3RuntimeRoot 'user') `
    --database-url "sqlite:///$h3Database" --temp-directory (Join-Path $h3RuntimeRoot 'temp') `
    --extra-model-paths-config $h3ModelConfig --listen 127.0.0.1 --port $Port `
    --disable-auto-launch --disable-all-custom-nodes --disable-api-nodes `
    --cache-none --reserve-vram 8 --disable-pinned-memory --disable-async-offload
exit $LASTEXITCODE
