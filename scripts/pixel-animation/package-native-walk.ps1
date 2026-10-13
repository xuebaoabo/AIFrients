$ErrorActionPreference = 'Stop'
$pixelRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$pixelPack = Join-Path $pixelRoot 'output\character-resources\xiaomian_chibi_walk_native_v1'
$pixelRuntime = Join-Path $pixelRoot 'assets\characters\xiaomian\cream_knit_chibi_pixel_v1\walk'
$pixelRigs = Get-Content -LiteralPath (Join-Path $pixelPack 'masters.json') -Raw | ConvertFrom-Json
$pixelDirections = @('front','front_left','left','back_left','back','back_right','right','front_right')
if (($pixelRigs.directions.id -join ',') -ne ($pixelDirections -join ',')) { throw 'The directional master set is incomplete.' }
$pixelAssets = @()
foreach ($pixelDirection in $pixelDirections) {
    foreach ($pixelPrefix in @('walk','transitions','body','stance')) {
        $pixelFile = Join-Path $pixelRuntime ($pixelPrefix+'_'+$pixelDirection+'.png')
        $pixelItem = Get-Item -LiteralPath $pixelFile
        $pixelAssets += [ordered]@{file=$pixelItem.Name;bytes=$pixelItem.Length;sha256=(Get-FileHash -LiteralPath $pixelFile).Hash.ToLowerInvariant()}
    }
}
$pixelManifest = [ordered]@{
    schema_version=1
    appearance_id='cream_knit_chibi_pixel_v1'
    canvas=@(1122,1402)
    anchor=@(561,1366)
    directions=$pixelDirections
    frames_per_direction=32
    loop_duration_ms=1280
    frame_ms=40
    enter_leg_frames=12
    exit_leg_frames=12
    stride_canvas_pixels=80
    stance_fraction=0.6
    body_compositing='moving legs first; stationary full-resolution character layer last'
    shared_gpu_join='entry last and exit first reference walk atlas frame zero'
    turn_views='same eight directional neutral stances; 80 ms per view; common front idle at both ends'
    native_projects='art/characters/xiaomian/walk-native-v1'
    generation='built-in image_gen directional masters; Aseprite native layered gait authoring'
    prompt_set='output/character-resources/xiaomian_chibi_walk_native_v1/prompts'
    rig=$pixelRigs.directions
    assets=$pixelAssets
}
$pixelManifest | ConvertTo-Json -Depth 9 | Set-Content -LiteralPath (Join-Path $pixelRuntime 'manifest.json') -Encoding utf8
$pixelManifest | ConvertTo-Json -Depth 9 | Set-Content -LiteralPath (Join-Path $pixelPack 'manifest.json') -Encoding utf8
$pixelBasePath = Join-Path $pixelRoot 'assets\characters\xiaomian\cream_knit_chibi_pixel_v1\manifest.json'
$pixelBase = Get-Content -LiteralPath $pixelBasePath -Raw | ConvertFrom-Json
$pixelBase.status = 'expressions_and_native_walking_complete'
$pixelBase.directions = $pixelDirections
$pixelBase.animation_frames = 256
$pixelBase.pixel_processing = 'Expression PNG bytes remain original. Walking uses fixed directional masters and native Aseprite layers; see walk/manifest.json.'
$pixelBase | Add-Member -NotePropertyName native_walking_manifest -NotePropertyValue 'walk/manifest.json' -Force
$pixelBase | ConvertTo-Json -Depth 20 | Set-Content -LiteralPath $pixelBasePath -Encoding utf8
Write-Output 'Packaged 8 directions, 256 loop frames, 192 leg-transition frames and shared neutral turning poses.'
