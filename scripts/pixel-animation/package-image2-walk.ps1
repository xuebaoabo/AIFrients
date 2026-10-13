$ErrorActionPreference = 'Stop'
$pixelRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$pixelPack = Join-Path $pixelRoot 'output\character-resources\xiaomian_chibi_walk_image2_v2'
$pixelRuntime = Join-Path $pixelRoot 'assets\characters\xiaomian\cream_knit_chibi_pixel_v1\walk_image2_v2'
$pixelDirections = @('front','front_left','left','back_left','back','back_right','right','front_right')
New-Item -ItemType Directory -Force -Path $pixelRuntime | Out-Null
$pixelAssets = @()
foreach ($pixelId in $pixelDirections) {
    foreach ($pixelPrefix in @('walk','transitions','stance')) {
        $pixelName = $pixelPrefix+'_'+$pixelId+'.png'
        $pixelSource = if ($pixelPrefix -eq 'stance') { Join-Path $pixelPack ('rig\'+$pixelId+'-neutral.png') } else { Join-Path $pixelPack ('atlases\'+$pixelName) }
        $pixelTarget = Join-Path $pixelRuntime $pixelName
        Copy-Item -LiteralPath $pixelSource -Destination $pixelTarget
        $pixelAssets += [ordered]@{file=$pixelName;bytes=(Get-Item -LiteralPath $pixelTarget).Length;sha256=(Get-FileHash -LiteralPath $pixelTarget).Hash.ToLowerInvariant()}
    }
}
$pixelManifest = [ordered]@{
    schema_version=2
    appearance_id='cream_knit_chibi_pixel_v1'
    generation='Codex built-in image_gen; documented gpt-image-2; Aseprite native whole-body rig'
    generation_documentation='https://learn.chatgpt.com/docs/image-generation'
    generation_mode='built-in; no personal API key'
    new_art='Eight Image 2 pose-reference sheets and an Image 2 torso/hair underpainting atlas; independent sleeve and hand layers'
    reused_art='Approved straight-leg artwork from walk-native-v1 neutral layers, reanimated with the new full-body gait'
    temporal_method='Deterministic seven-layer rig; no optical-flow blending, no per-frame image regeneration'
    cell=@(320,400)
    logical_canvas=@(1122,1402)
    logical_anchor=@(561,1366)
    native_anchor=@(160,389)
    destination=@((561-160*11/3),(1366-389*11/3),(320*11/3),(400*11/3))
    directions=$pixelDirections
    frames_per_direction=32
    loop_duration_ms=1280
    frame_ms=40
    enter_frames=12
    exit_frames=12
    stride_native_pixels=@((80/3),(100/3),80,(100/3),(80/3),(100/3),80,(100/3))
    stride_logical_pixels=@((880/9),(1100/9),(880/3),(1100/9),(880/9),(1100/9),(880/3),(1100/9))
    native_projects='art/characters/xiaomian/walk-image2-v2'
    prompt_set='output/character-resources/xiaomian_chibi_walk_image2_v2/prompts'
    shared_gpu_join='entry last and exit first reference walk atlas frame zero'
    assets=$pixelAssets
}
$pixelManifest | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $pixelRuntime 'manifest.json') -Encoding utf8
$pixelManifest | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $pixelPack 'manifest.json') -Encoding utf8
$pixelBasePath=Join-Path $pixelRoot 'assets\characters\xiaomian\cream_knit_chibi_pixel_v1\manifest.json'
$pixelBase=Get-Content -LiteralPath $pixelBasePath -Raw | ConvertFrom-Json
$pixelBase.status='expressions_and_image2_whole_body_walking'
$pixelBase.native_walking_manifest='walk_image2_v2/manifest.json'
$pixelBase.pixel_processing='Expression PNGs remain byte-identical. Image 2 redraw supplies the torso, hair, sleeves and hands; a native full-body rig coordinates arms, weight shift and the approved straight-leg artwork.'
$pixelBase | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $pixelBasePath -Encoding utf8
Write-Output 'Packaged eight full-body directions: 256 loop frames, 192 transition frames and 24 runtime PNGs.'
