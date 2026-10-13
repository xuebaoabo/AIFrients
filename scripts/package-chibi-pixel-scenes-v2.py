"""Validate and install six 48-frame scenes from three original 4x4 PNGs each.

Default operation is read-only. --inspect measures one 16-frame atlas;
--preview-scene builds a source-only review player; --install publishes the
reviewed selection, original PNG bytes, C++ layout and HTML player. Static
expressions and the v1 scene pack are protected, not edited.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import io
import json
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
PACK = "chibi_pixel_daily_v2"
HEADER = "apps/character-host/src/character/ChibiPixelSceneLayoutV2.h"
GRID = [4, 4]
SPEC = importlib.util.spec_from_file_location("chibi_scene_v1", ROOT / "scripts/package-chibi-pixel-scenes.py")
LEGACY = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(LEGACY)
STATIC = LEGACY.STATIC
SCENES, APPEARANCE, CANVAS, VIEWPORT = LEGACY.SCENES, LEGACY.APPEARANCE, LEGACY.CANVAS, LEGACY.VIEWPORT
safe_path, digest = STATIC.safe_path, STATIC.digest


def expected_fps(scene: str) -> int:
    return 16 if scene in ("dance", "fan") else 12


def frame_durations(scene: str) -> list[int]:
    fps = expected_fps(scene)
    return [round((index + 1) * 1000 / fps) - round(index * 1000 / fps) for index in range(48)]


def validate_durations(scene: str, durations: list[int]) -> None:
    fps = expected_fps(scene)
    allowed = {62, 63} if fps == 16 else {83, 84}
    if (not isinstance(durations, list) or len(durations) != 48
            or any(type(value) is not int or value not in allowed for value in durations)):
        raise ValueError(f"{scene} requires 48 authored frames timed at {fps} fps")
    elapsed = 0
    for index, duration in enumerate(durations, 1):
        elapsed += duration
        if abs(elapsed - index * 1000 / fps) > 1.00001:
            raise ValueError(f"Unbalanced frame timing in {scene} at frame {index}")
    if elapsed != 48000 // fps:
        raise ValueError(f"{scene} cycle must be exactly {48000 // fps} ms")


def gutter_boundaries(projection: list[int], count: int, axis: str) -> list[int]:
    """Keep two transparent pixels on BOTH sides of each measured cell cut.

    This v2-only selector retains the nominal virtual-grid coordinates. The v1
    selector can leave one transparent pixel, which conflicts with our two-pixel
    completeness check even when a wider transparent gutter exists nearby.
    """
    length, boundaries = len(projection), [0]
    nominal = length / count
    runs = LEGACY.blank_runs(projection)
    for index in range(1, count):
        expected = index * nominal
        candidates = [(left, right) for left, right in runs
                      if right - left >= 4 and right > expected - nominal * 0.24
                      and left < expected + nominal * 0.24]
        if not candidates:
            raise ValueError(f"No transparent {axis} gutter with two-pixel margins near boundary {index}/{count}")
        left, right = min(candidates, key=lambda run: (max(run[0] - expected, expected - run[1], 0),
                                                      -(run[1] - run[0])))
        boundary = min(max(round(expected), left + 2), right - 2)
        if boundary <= boundaries[-1]:
            raise ValueError(f"Ambiguous {axis} gutters")
        boundaries.append(boundary)
    return boundaries + [length]


def measure_atlas(path: Path) -> dict:
    content = path.read_bytes()
    with Image.open(io.BytesIO(content)) as image:
        image.load()
        if image.format != "PNG" or image.mode != "RGBA":
            raise ValueError(f"Expected original RGBA PNG: {path}")
        width, height = image.size
        if min(width, height) < 256:
            raise ValueError(f"The 4x4 atlas is too small: {path}")
        alpha = image.getchannel("A")
        extrema = alpha.getextrema()
        if extrema[0] != 0 or extrema[1] < 240:
            raise ValueError(f"Atlas needs transparent margins and solid scene pixels: {path}")
        solid = alpha.point(lambda value: 255 if value >= 32 else 0)
        _, rows = solid.getprojection()
        row_boundaries = gutter_boundaries(rows, 4, "row")
        columns_by_row = []
        for row in range(4):
            columns, _ = solid.crop((0, row_boundaries[row], width, row_boundaries[row + 1])).getprojection()
            columns_by_row.append(gutter_boundaries(columns, 4, f"column in row {row + 1}"))
        nominal_width, nominal_height = width / 4, height / 4
        if not 0.65 <= nominal_width / nominal_height <= 1.50:
            raise ValueError(f"4x4 scene cells have an implausible aspect ratio: {path}")
        frames, covered = [], 0
        for row in range(4):
            top, bottom = row_boundaries[row:row + 2]
            cuts = columns_by_row[row]
            for column in range(4):
                index = row * 4 + column
                left, right = cuts[column:column + 2]
                source = [left, top, right - left, bottom - top]
                mask = solid.crop((left, top, right, bottom))
                bounds = mask.getbbox()
                if (not bounds or bounds[2] - bounds[0] < source[2] * 0.12
                        or bounds[3] - bounds[1] < source[3] * 0.20):
                    raise ValueError(f"Missing or incomplete scene frame {index + 1}: {path}")
                if bounds[0] < 2 or bounds[1] < 2 or bounds[2] > source[2] - 2 or bounds[3] > source[3] - 2:
                    raise ValueError(f"Scene frame {index + 1} touches/crosses its cell edge: {path}")
                visible = mask.histogram()[255]
                if visible > source[2] * source[3] * 0.95:
                    raise ValueError(f"Opaque panel background in frame {index + 1}: {path}")
                covered += visible
                trimmed = image.crop((left + bounds[0], top + bounds[1], left + bounds[2], top + bounds[3]))
                frames.append({"atlas_frame_index": index, "source_rect": source,
                               "visible_bounds_in_cell": list(bounds), "visible_pixels": visible,
                               "trimmed_pixel_size": list(trimmed.size),
                               "trimmed_pixel_sha256": hashlib.sha256(trimmed.tobytes()).hexdigest(),
                               "minimum_visible_margin_px": min(bounds[0], bounds[1], source[2] - bounds[2], source[3] - bounds[3])})
        if covered != solid.histogram()[255]:
            raise ValueError(f"Splitting lost or duplicated visible pixels: {path}")
        signatures = {(tuple(frame["trimmed_pixel_size"]), frame["trimmed_pixel_sha256"]) for frame in frames}
        if len(signatures) != 16:
            raise ValueError(f"Atlas repeats identical trimmed frame pixels: {path}")
        histogram = alpha.histogram()
        return {"size": [width, height], "grid": GRID, "byte_count": len(content),
                "measured_unique_frame_count": len(signatures),
                "visual_continuity_review": {"status": "not_measured_by_pixel_checks"},
                "sha256": hashlib.sha256(content).hexdigest(), "pixel_sha256": hashlib.sha256(image.tobytes()).hexdigest(),
                "alpha_extrema": list(extrema), "visible_alpha_threshold": 32,
                "transparent_pixels": histogram[0], "low_alpha_pixels_1_to_3": sum(histogram[1:4]),
                "low_alpha_pixels_1_to_31": sum(histogram[1:32]), "visible_pixels": covered,
                "row_boundaries": row_boundaries, "column_boundaries_by_row": columns_by_row,
                "nominal_cell_size": [nominal_width, nominal_height], "frames": frames}


def combine_atlases(scene: str, atlases: list[dict], durations: list[int]) -> dict:
    validate_durations(scene, durations)
    if len(atlases) != 3 or any(len(atlas["frames"]) != 16 for atlas in atlases):
        raise ValueError(f"{scene} must have three complete 16-frame atlases")
    if len({tuple(atlas["size"]) for atlas in atlases}) != 1:
        raise ValueError(f"Atlas canvas sizes differ within {scene}; regenerate consistently instead of fitting each page")
    if len({atlas["sha256"] for atlas in atlases}) != 3 or len({atlas["pixel_sha256"] for atlas in atlases}) != 3:
        raise ValueError(f"{scene} cannot repeat an atlas to reach 48 frames")
    nominal_width, nominal_height = atlases[0]["nominal_cell_size"]
    slots = [(frame["source_rect"], frame["atlas_frame_index"]) for atlas in atlases for frame in atlas["frames"]]
    left = min(source[0] - index % 4 * nominal_width for source, index in slots)
    top = min(source[1] - index // 4 * nominal_height for source, index in slots)
    right = max(source[0] + source[2] - index % 4 * nominal_width for source, index in slots)
    bottom = max(source[1] + source[3] - index // 4 * nominal_height for source, index in slots)
    domain_width, domain_height = right - left, bottom - top
    scale = min(VIEWPORT[2] / domain_width, VIEWPORT[3] / domain_height)
    origin_x = VIEWPORT[0] + (VIEWPORT[2] - domain_width * scale) / 2 - left * scale
    origin_y = VIEWPORT[1] + (VIEWPORT[3] - domain_height * scale) / 2 - top * scale
    frames = []
    for atlas_index, atlas in enumerate(atlases):
        for measured in atlas["frames"]:
            frame = dict(measured)
            source, index = frame["source_rect"], frame["atlas_frame_index"]
            destination = [origin_x + (source[0] - index % 4 * nominal_width) * scale,
                           origin_y + (source[1] - index // 4 * nominal_height) * scale,
                           source[2] * scale, source[3] * scale]
            if (destination[0] < -0.00001 or destination[1] < -0.00001
                    or destination[0] + destination[2] > CANVAS[0] + 0.00001
                    or destination[1] + destination[3] > CANVAS[1] + 0.00001):
                raise ValueError(f"Destination escapes the logical canvas: {scene} {atlas_index} {index}")
            bounds = frame["visible_bounds_in_cell"]
            logical_bounds = [destination[0] + bounds[0] * scale, destination[1] + bounds[1] * scale,
                              destination[0] + bounds[2] * scale, destination[1] + bounds[3] * scale]
            frame.update({"index": len(frames), "atlas_index": atlas_index, "atlas": atlas["file"],
                          "destination_rect": [round(value, 6) for value in destination],
                          "visible_bounds_on_canvas": [round(value, 3) for value in logical_bounds],
                          "duration_ms": durations[len(frames)]})
            frames.append(frame)
    signatures = {(tuple(frame["trimmed_pixel_size"]), frame["trimmed_pixel_sha256"]) for frame in frames}
    if len(signatures) != 48:
        raise ValueError(f"{scene} has duplicate frames across atlas pages; all 48 frames must be authored")
    transitions = []
    for previous, current in ((15, 16), (31, 32), (47, 0)):
        delta = [round(after - before, 3) for before, after in zip(frames[previous]["visible_bounds_on_canvas"],
                                                                  frames[current]["visible_bounds_on_canvas"])]
        transitions.append({"from_frame": previous, "to_frame": current,
                            "visible_bounds_delta_on_canvas": delta,
                            "maximum_absolute_edge_delta": max(abs(value) for value in delta)})
    warnings = []
    if abs(nominal_width / nominal_height - 1) > 0.02:
        warnings.append("Generated panels are not square; a single uniform contain scale preserves proportions")
    for transition in transitions:
        if transition["maximum_absolute_edge_delta"] > 80:
            warnings.append(f"Review authored geometry at frame {transition['from_frame'] + 1} to {transition['to_frame'] + 1}: visible edge change exceeds 80 logical pixels")
    return {"id": scene, "fps": expected_fps(scene), "frame_count": 48, "cycle_ms": sum(durations),
            "measured_unique_frame_count": len(signatures),
            "loop": True, "uniform_scale": scale, "nominal_cell_size": [nominal_width, nominal_height],
            "virtual_cell_envelope": [left, top, domain_width, domain_height], "scene_viewport": VIEWPORT,
            "frames": frames, "atlas_boundaries_and_loop": transitions, "geometry_warnings": warnings,
            "visible_bounds_range_on_canvas": [[min(f["visible_bounds_on_canvas"][axis] for f in frames),
                                                  max(f["visible_bounds_on_canvas"][axis] for f in frames)] for axis in range(4)]}


def protected_snapshot() -> tuple[dict[str, str], set[str], set[tuple[tuple[int, ...], str]]]:
    snapshot = LEGACY.static_snapshot()
    directory = safe_path(ROOT, "assets/scenes/chibi_pixel_daily_v1", must_exist=False)
    path = safe_path(directory, "manifest.json")
    manifest = json.loads(path.read_text(encoding="utf-8-sig"))
    old_hashes, old_frames = set(), set()
    if manifest.get("scene_pack_id") != "chibi_pixel_daily_v1" or len(manifest.get("clips", [])) != 6:
        raise ValueError("The archived v1 scene pack must remain complete")
    snapshot[str(path)] = digest(path)
    for clip in manifest["clips"]:
        source = safe_path(directory, clip["file"])
        if digest(source) != clip["sha256"]:
            raise ValueError(f"Archived v1 atlas changed: {source}")
        snapshot[str(source)] = clip["sha256"]
        old_hashes.add(clip["sha256"])
        old_frames.update((tuple(frame["trimmed_pixel_size"]), frame["trimmed_pixel_sha256"]) for frame in clip["frames"])
    for relative in (LEGACY.HEADER, "output/character-resources/chibi_pixel_daily_v1/preview/index.html"):
        source = safe_path(ROOT, relative)
        snapshot[str(source)] = digest(source)
    return snapshot, old_hashes, old_frames


def validate_selection(*, scenes: tuple[str, ...] = SCENES, require_ready: bool = True) -> tuple[dict, list[tuple[Path, str]], dict[str, str]]:
    directory = safe_path(ROOT, f"output/character-resources/{PACK}", must_exist=False)
    selection_path = safe_path(directory, "selection.json")
    selection = json.loads(selection_path.read_text(encoding="utf-8-sig"))
    if selection.get("scene_pack_id") != PACK or selection.get("appearance_id") != APPEARANCE:
        raise ValueError("Wrong v2 scene pack or appearance selection")
    if selection.get("canvas", CANVAS) != CANVAS or selection.get("anchor", [561, 1366]) != [561, 1366]:
        raise ValueError("Selection geometry differs from the Q-version runtime canvas")
    if require_ready and selection.get("ready_for_packaging") is not True:
        raise ValueError("Selection is not marked reviewed and ready for packaging")
    approved = selection.get("approved_master", {})
    if approved.get("source") != STATIC.APPROVED_MASTER or approved.get("sha256") != STATIC.APPROVED_HASH:
        raise ValueError("Selection must bind the exact user-approved master")
    master = safe_path(ROOT, STATIC.APPROVED_MASTER)
    if digest(master) != STATIC.APPROVED_HASH:
        raise ValueError("The approved master changed")
    if set(selection.get("clips", {})) != set(SCENES):
        raise ValueError("V2 requires exactly six authored daily scenes")
    snapshot, old_hashes, old_frames = protected_snapshot()
    snapshot[str(master)] = STATIC.APPROVED_HASH
    clips, copies, all_hashes, all_pixels = [], [], set(), set()
    for scene in scenes:
        entry = selection["clips"][scene]
        atlases = entry.get("atlases")
        if not isinstance(atlases, list) or len(atlases) != 3:
            raise ValueError(f"Expected three new source atlases: {scene}")
        if entry.get("frame_count", 48) != 48 or entry.get("fps", expected_fps(scene)) != expected_fps(scene) or entry.get("loop", True) is not True:
            raise ValueError(f"Wrong authored frame count, fps or playback mode: {scene}")
        label = entry.get("label", LEGACY.LABELS[scene])
        if not isinstance(label, str) or not label.strip() or len(label) > 80:
            raise ValueError(f"Invalid scene label: {scene}")
        measured = []
        for index, page in enumerate(atlases):
            if page.get("grid") != GRID:
                raise ValueError(f"Each v2 atlas must be a 4x4 grid: {scene}")
            source = safe_path(directory, page["source"])
            prompt = safe_path(directory, page["prompt"])
            if not prompt.read_text(encoding="utf-8-sig").strip():
                raise ValueError(f"Empty prompt/provenance: {scene} atlas {index + 1}")
            info = measure_atlas(source)
            if info["sha256"] in old_hashes or info["sha256"] in all_hashes or info["pixel_sha256"] in all_pixels:
                raise ValueError(f"New atlas duplicates an old atlas or another selected atlas: {scene}")
            if any((tuple(frame["trimmed_pixel_size"]), frame["trimmed_pixel_sha256"]) in old_frames for frame in info["frames"]):
                raise ValueError(f"New scene repeats archived v1 frame pixels: {scene}")
            all_hashes.add(info["sha256"])
            all_pixels.add(info["pixel_sha256"])
            info.update({"file": f"{scene}_{index + 1:02d}.png", "source": source.relative_to(ROOT.resolve()).as_posix(),
                         "prompt": prompt.relative_to(ROOT.resolve()).as_posix(), "prompt_sha256": digest(prompt)})
            measured.append(info)
            copies.append((source, info["file"]))
        clip = combine_atlases(scene, measured, entry.get("durations_ms"))
        clip.update({"label": label, "atlases": [{key: value for key, value in info.items() if key != "frames"} for info in measured],
                     "visual_continuity_review": entry.get("visual_continuity_review", {"status": "not_recorded"})})
        clips.append(clip)
    manifest = {"schema_version": 2, "scene_pack_id": PACK, "appearance_id": APPEARANCE,
                "approved_master": approved, "generation": "built-in image_gen",
                "status": "installed_for_user_evaluation" if selection.get("ready_for_packaging") is True else "candidate_pending_visual_review",
                "canvas": CANVAS, "scene_viewport": VIEWPORT,
                "authored_scenes": list(scenes), "atlas_count": len(scenes) * 3, "frame_count": len(scenes) * 48,
                "selection_ready_for_packaging": selection.get("ready_for_packaging") is True,
                "selection_sha256": digest(selection_path), "clips": clips,
                "pixel_processing": "Original PNG bytes; 48 distinct authored frames per scene; no pixel edits, repeated frames or synthetic interpolation",
                "placement": "One virtual grid envelope and uniform scale per complete 48-frame scene, shared across all three atlases",
                "geometry_measurement_limit": "Alpha bounds and hashes measure completeness and equality, not perceived smoothness or prop stability; selected art requires visual review"}
    manifest["layout_header_sha256"] = hashlib.sha256(render_header(manifest).encode("utf-8")).hexdigest()
    return manifest, copies, snapshot


def render_header(manifest: dict) -> str:
    lines = ["#pragma once", "", "// Generated by scripts/package-chibi-pixel-scenes-v2.py --install.",
             "// Original atlas pixels; one coordinate scale shared by all 48 scene frames.",
             '#include "character/CharacterAnimationClip.h"', "#include <array>", "#include <span>", "#include <string_view>", "",
             "struct ChibiPixelSceneFrameLayoutV2 final", "{", "    std::wstring_view atlas;",
             "    CharacterSpriteRegion source;", "    CharacterFrameDestination destination;", "    unsigned int durationMs;", "};", "",
             "[[nodiscard]] inline std::span<const ChibiPixelSceneFrameLayoutV2> GetChibiPixelSceneLayoutV2(",
             "    std::wstring_view sceneId) noexcept", "{"]
    for clip in manifest["clips"]:
        lines += [f'    if (sceneId == L"{clip["id"]}")', "    {",
                  "        static constexpr std::array<ChibiPixelSceneFrameLayoutV2, 48> frames = {{"]
        for frame in clip["frames"]:
            source = ", ".join(str(value) for value in frame["source_rect"])
            destination = ", ".join(f"{value:.6f}f" for value in frame["destination_rect"])
            lines.append(f'            {{L"{frame["atlas"]}", {{{source}}}, {{{destination}}}, {frame["duration_ms"]}}},')
        lines += ["        }};", "        return frames;", "    }"]
    return "\n".join(lines + ["    return {};", "}", ""])


def render_preview(manifest: dict, *, use_sources: bool = False) -> str:
    data = {"canvas": CANVAS, "clips": [{"id": clip["id"], "label": clip["label"], "fps": clip["fps"],
            "cycle_ms": clip["cycle_ms"], "frames": clip["frames"],
            "atlases": [{"file": page["file"], "url": "../../../../" + page["source"] if use_sources
                         else f"../../../../assets/scenes/{PACK}/{page['file']}"} for page in clip["atlases"]]}
            for clip in manifest["clips"]]}
    serialized = json.dumps(data, ensure_ascii=False).replace("<", "\\u003c")
    return """<!doctype html><html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>小棉 · 日常小场景 48 帧版</title><style>
:root{font-family:system-ui,"Microsoft YaHei",sans-serif;color:#654d43;background:#fbf7f1}*{box-sizing:border-box}body{margin:0}main{max-width:1170px;margin:auto;padding:30px 24px 44px}h1{font-size:28px;margin:7px 0 10px}p{line-height:1.65}.eyebrow{font-size:12px;letter-spacing:.18em;color:#a7826d}.intro{color:#907668;margin:0 0 24px}.layout{display:grid;grid-template-columns:minmax(270px,1fr) 300px;gap:24px}.panel{border:1px solid #e6d9cc;border-radius:22px;background:#fffdf8;padding:20px}.stage{position:relative;border-radius:14px;overflow:hidden;height:min(67vh,690px);min-height:350px;display:grid;place-items:center}.stage canvas{display:block;height:100%;max-height:100%;max-width:100%;width:auto;object-fit:contain;image-rendering:pixelated}.checker{background-color:#fff;background-image:linear-gradient(45deg,#eee7df 25%,transparent 25%),linear-gradient(-45deg,#eee7df 25%,transparent 25%),linear-gradient(45deg,transparent 75%,#eee7df 75%),linear-gradient(-45deg,transparent 75%,#eee7df 75%);background-size:24px 24px;background-position:0 0,0 12px,12px -12px,-12px 0}.cream{background:#f6eadb}.dark{background:#38302e}.green{background:#dce5db}button{font:inherit;color:inherit;cursor:pointer;border:1px solid #d9c7b7;background:#fffdfa;border-radius:9px;padding:9px 12px}button[aria-pressed=true]{border-color:#a77a5b;background:#f3e5d4;box-shadow:0 0 0 1px #a77a5b}button:focus-visible,a:focus-visible,input:focus-visible{outline:3px solid #be8968;outline-offset:3px}button:disabled{cursor:wait;opacity:.45}.scenes{display:grid;gap:10px}.scenes button{text-align:left;padding:15px}.toolbar{display:flex;flex-wrap:wrap;align-items:center;gap:8px;margin:15px 0;font-size:13px}.note{font-size:13px;color:#947b6b}.frame{display:flex;align-items:center;gap:12px}.frame input{flex:1;min-width:0}a{color:#886754;text-underline-offset:4px}.status{min-height:1.7em;font-size:13px}.current{font-size:20px;margin:0 0 16px}@media(max-width:740px){main{padding:22px 14px}.layout{grid-template-columns:1fr}.stage{height:53vh;min-height:320px}.scenes{grid-template-columns:repeat(3,1fr)}.scenes button{text-align:center;padding:12px 5px}}
</style></head><body><main><div class="eyebrow">XIAO MIAN · LITTLE DAILY SCENES</div><h1>小棉 · 日常小场景</h1><p class="intro">48 帧描绘一个小日常。翻翻书、喝口茶，陪你把时间放慢。</p>
<div class="layout"><section class="panel" aria-label="场景预览"><div id="stage" class="stage checker"><canvas id="scene" width="1122" height="1402" aria-label="小棉日常场景"></canvas></div>
<div class="toolbar"><button id="play" disabled>播放</button><button id="previous" disabled>上一帧</button><button id="next" disabled>下一帧</button><label><input id="loop" type="checkbox" checked> 循环</label></div>
<div class="frame"><input id="seek" type="range" min="0" max="47" value="0" step="1" aria-label="选择动画帧" disabled><span id="counter">1 / 48</span></div><p id="status" class="status" aria-live="polite">正在加载小棉…</p></section>
<aside class="panel"><h2 id="current" class="current">安静阅读</h2><div id="scenes" class="scenes" role="group" aria-label="选择场景"></div><div class="toolbar" role="group" aria-label="预览背景"><span>背景</span><button data-bg="checker" aria-pressed="true">透明格</button><button data-bg="cream" aria-pressed="false">奶油</button><button data-bg="dark" aria-pressed="false">深色</button><button data-bg="green" aria-pressed="false">浅绿</button></div>
<p><a id="original" href="#" target="_blank" rel="noopener">查看当前原图</a></p><p class="note">每种小场景各有 48 张绘制帧。可以循环播放，也可以暂停，慢慢看每一个小动作。</p></aside></div></main>
<script type="application/json" id="pack-data">""" + serialized + """</script><script>
const data=JSON.parse(document.getElementById('pack-data').textContent),canvas=document.getElementById('scene'),ctx=canvas.getContext('2d');
const play=document.getElementById('play'),seek=document.getElementById('seek'),status=document.getElementById('status'),loop=document.getElementById('loop'),cache=new Map();
let selected=0,frame=0,running=false,loaded=false,lastTime=null,elapsed=0,token=0;ctx.imageSmoothingEnabled=false;
function controls(){play.disabled=!loaded;seek.disabled=!loaded;document.getElementById('previous').disabled=!loaded;document.getElementById('next').disabled=!loaded;play.textContent=running?'暂停':'播放';seek.value=frame;document.getElementById('counter').textContent=`${frame+1} / ${data.clips[selected].frames.length}`;}
function draw(){ctx.clearRect(0,0,canvas.width,canvas.height);if(loaded){const clip=data.clips[selected],f=clip.frames[frame],page=clip.atlases[f.atlas_index];ctx.drawImage(cache.get(page.url),...f.source_rect,...f.destination_rect);document.getElementById('original').href=page.url;}controls();}
function pause(){running=false;lastTime=null;elapsed=0;controls();}function step(delta){pause();const count=data.clips[selected].frames.length;frame=(frame+delta+count)%count;draw();}
function load(page){if(cache.has(page.url))return Promise.resolve();return new Promise((resolve,reject)=>{const image=new Image();image.onload=()=>{cache.set(page.url,image);resolve();};image.onerror=()=>reject(new Error('场景图集加载失败，请检查资源文件是否完整。'));image.src=page.url;});}
async function select(index){const generation=++token;pause();selected=index;frame=0;loaded=false;draw();const clip=data.clips[index];seek.max=clip.frames.length-1;document.getElementById('current').textContent=clip.label;document.getElementById('original').href=clip.atlases[0].url;canvas.setAttribute('aria-label',`小棉${clip.label}场景`);document.querySelectorAll('[data-scene]').forEach(button=>button.setAttribute('aria-pressed',String(button.dataset.scene===clip.id)));status.textContent='正在加载小棉…';try{await Promise.all(clip.atlases.map(load));if(generation!==token)return;loaded=true;status.textContent=`${clip.label} · ${clip.frames.length} 帧 · ${clip.fps} 帧/秒 · ${(clip.cycle_ms/1000).toFixed(2)} 秒`;draw();}catch(error){if(generation===token){status.textContent=error.message;controls();}}}
for(const [index,clip] of data.clips.entries()){const button=document.createElement('button');button.textContent=clip.label;button.dataset.scene=clip.id;button.setAttribute('aria-pressed','false');button.addEventListener('click',()=>select(index));document.getElementById('scenes').append(button);}
play.addEventListener('click',()=>{if(!loaded)return;if(running){pause();return;}if(frame===data.clips[selected].frames.length-1&&!loop.checked)frame=0;running=true;lastTime=null;elapsed=0;draw();});document.getElementById('previous').addEventListener('click',()=>step(-1));document.getElementById('next').addEventListener('click',()=>step(1));seek.addEventListener('input',()=>{const requested=Number(seek.value);pause();frame=requested;draw();});
document.querySelectorAll('[data-bg]').forEach(button=>button.addEventListener('click',()=>{document.getElementById('stage').className='stage '+button.dataset.bg;document.querySelectorAll('[data-bg]').forEach(item=>item.setAttribute('aria-pressed',String(item===button)));}));document.addEventListener('visibilitychange',()=>{lastTime=null;});
function tick(time){if(running&&loaded&&!document.hidden){if(lastTime!==null){elapsed+=Math.min(time-lastTime,250);const frames=data.clips[selected].frames;while(elapsed>=frames[frame].duration_ms){elapsed-=frames[frame].duration_ms;if(frame===frames.length-1&&!loop.checked){pause();break;}frame=(frame+1)%frames.length;draw();}}lastTime=time;}requestAnimationFrame(tick);}select(0);requestAnimationFrame(tick);
</script></body></html>
"""


def install(manifest: dict, copies: list[tuple[Path, str]], snapshot: dict[str, str]) -> Path:
    target = safe_path(ROOT, f"assets/scenes/{PACK}", must_exist=False)
    preview = safe_path(ROOT, f"output/character-resources/{PACK}/preview/index.html", must_exist=False)
    outputs = [(safe_path(target, "manifest.json", must_exist=False), (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode("utf-8")),
               (safe_path(ROOT, HEADER, must_exist=False), render_header(manifest).encode("utf-8")),
               (preview, render_preview(manifest).encode("utf-8"))]
    expected = {atlas["file"]: atlas["sha256"] for clip in manifest["clips"] for atlas in clip["atlases"]}
    for source, filename in copies:
        content = source.read_bytes()
        if hashlib.sha256(content).hexdigest() != expected[filename]:
            raise ValueError(f"Selected source atlas changed after validation: {source}")
        outputs.append((safe_path(target, filename, must_exist=False), content))
    LEGACY.check_snapshot(snapshot)
    for path, content in outputs:
        if not content:
            raise ValueError(f"Refusing empty output: {path}")
        if path.exists() and (not path.is_file() or path.read_bytes() != content):
            raise ValueError(f"Refusing to overwrite a different existing file: {path}")
        for parent in path.parents:
            if parent.exists() and not parent.is_dir():
                raise ValueError(f"Output parent is not a directory: {parent}")
            if parent == ROOT.resolve():
                break
    if {clip["id"] for clip in manifest["clips"]} != set(SCENES) or len(manifest["clips"]) != 6:
        raise ValueError("Only the complete six-scene v2 pack may be installed")
    for clip in manifest["clips"]:
        review = clip.get("visual_continuity_review", {})
        if not isinstance(review, dict) or review.get("status") != "accepted" or review.get("reviewed_frame_count") != 48:
            raise ValueError(f"Visual continuity review of all 48 frames is required before installation: {clip['id']}")
    for path, content in outputs[3:] + outputs[:3]:
        STATIC.checked_write(path, content)
    LEGACY.check_snapshot(snapshot)
    return preview


def write_candidate_preview(manifest: dict, snapshot: dict[str, str]) -> Path:
    measurements = (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode("utf-8")
    revision = hashlib.sha256(measurements).hexdigest()[:12]
    directory = safe_path(ROOT, f"output/character-resources/{PACK}/preview-candidate-{revision}", must_exist=False)
    outputs = [(safe_path(directory, "measurements.json", must_exist=False), measurements),
               (safe_path(directory, "index.html", must_exist=False), render_preview(manifest, use_sources=True).encode("utf-8"))]
    LEGACY.check_snapshot(snapshot)
    for path, content in outputs:
        if path.exists() and (not path.is_file() or path.read_bytes() != content):
            raise ValueError(f"Refusing to overwrite an existing review artifact: {path}")
    for path, content in outputs:
        STATIC.checked_write(path, content)
    LEGACY.check_snapshot(snapshot)
    return directory / "index.html"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", action="store_true")
    parser.add_argument("--inspect", metavar="REPO_RELATIVE_PNG")
    parser.add_argument("--preview-only", action="store_true", help="Create a source-only review player without deploying")
    parser.add_argument("--preview-scene", choices=SCENES, help="Review one complete 48-frame scene from source PNGs")
    args = parser.parse_args()
    candidate = args.preview_only or args.preview_scene is not None
    if args.install and candidate:
        parser.error("Review previews cannot be combined with --install")
    if args.inspect:
        if args.install or candidate:
            parser.error("--inspect cannot be combined with install or preview modes")
        print(json.dumps(measure_atlas(safe_path(ROOT, args.inspect)), ensure_ascii=False, indent=2))
        return
    scenes = (args.preview_scene,) if args.preview_scene else SCENES
    manifest, copies, snapshot = validate_selection(scenes=scenes, require_ready=args.install)
    preview = install(manifest, copies, snapshot) if args.install else write_candidate_preview(manifest, snapshot) if candidate else None
    print(json.dumps({"scene_pack": PACK, "installed": args.install, "candidate_preview": candidate,
                      "scenes": len(scenes), "atlases": manifest["atlas_count"], "frames": manifest["frame_count"],
                      "preview": str(preview) if preview else None, "protected_files_preserved": len(snapshot),
                      "clips": [{key: clip[key] for key in ("id", "fps", "frame_count", "measured_unique_frame_count", "visual_continuity_review", "cycle_ms", "uniform_scale", "geometry_warnings", "atlas_boundaries_and_loop")}
                                for clip in manifest["clips"]]}, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
