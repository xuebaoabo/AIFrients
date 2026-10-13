"""Measure and install original PNG atlases for six Xiaomian daily scenes.

Default: read-only check. --install writes the six original PNGs, their manifest,
a generated C++ layout header and an HTML player. --inspect measures one atlas.
Pillow is used only for measurements; source pixels are never edited or saved.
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
PACK = "chibi_pixel_daily_v1"
APPEARANCE = "cream_knit_chibi_pixel_v1"
SCENES = ("reading", "tea", "rest", "dance", "fan", "noodles")
LABELS = dict(zip(SCENES, ("安静阅读", "喝杯热茶", "休息一下", "开心跳舞", "吹吹小风", "吃碗面条")))
CANVAS = [1122, 1402]
VIEWPORT = [0, 244, 1122, 1122]
GRID = [4, 2]
HEADER = "apps/character-host/src/character/ChibiPixelSceneLayout.h"
SPEC = importlib.util.spec_from_file_location("chibi_static_pack", ROOT / "scripts/package-chibi-pixel-assets.py")
STATIC = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(STATIC)
safe_path, digest = STATIC.safe_path, STATIC.digest


def blank_runs(projection: list[int]) -> list[tuple[int, int]]:
    result, start = [], None
    for index, occupied in enumerate([*projection, 1]):
        if not occupied and start is None:
            start = index
        elif occupied and start is not None:
            result.append((start, index))
            start = None
    return result


def gutter_boundaries(projection: list[int], count: int, axis: str) -> list[int]:
    length = len(projection)
    nominal = length / count
    runs = blank_runs(projection)
    boundaries = [0]
    for index in range(1, count):
        expected = index * nominal
        candidates = [(left, right) for left, right in runs
                      if right - left >= 3 and right > expected - nominal * 0.24
                      and left < expected + nominal * 0.24]
        if not candidates:
            raise ValueError(f"No transparent {axis} gutter near boundary {index}/{count}; frames may cross cells")
        left, right = min(candidates, key=lambda run: (max(run[0] - expected, expected - run[1], 0),
                                                      -(run[1] - run[0])))
        boundary = min(max(round(expected), left + 1), right - 1)
        if boundary <= boundaries[-1]:
            raise ValueError(f"Ambiguous {axis} gutters")
        boundaries.append(boundary)
    boundaries.append(length)
    return boundaries


def measure_atlas(path: Path, durations: list[int]) -> dict:
    if (not isinstance(durations, list) or len(durations) != 8
            or any(type(value) is not int or not 30 <= value <= 10000 for value in durations)):
        raise ValueError("Each scene requires eight integer frame durations in 30..10000 ms")
    content = path.read_bytes()
    with Image.open(io.BytesIO(content)) as image:
        image.load()
        if image.format != "PNG" or image.mode != "RGBA":
            raise ValueError(f"Expected an original RGBA PNG atlas: {path}")
        width, height = image.size
        if width < 256 or height < 128:
            raise ValueError(f"Scene atlas is too small: {path}")
        alpha = image.getchannel("A")
        extrema = alpha.getextrema()
        if extrema[0] != 0 or extrema[1] < 240:
            raise ValueError(f"Scene atlas needs a transparent surround and solid scene pixels: {path}")
        # Only a measurement mask: the original PNG remains untouched.
        solid = alpha.point(lambda value: 255 if value >= 32 else 0)
        _, rows = solid.getprojection()
        row_boundaries = gutter_boundaries(rows, 2, "row")
        nominal_width, nominal_height = width / 4, height / 2
        aspect = nominal_width / nominal_height
        if not 0.65 <= aspect <= 1.50:
            raise ValueError(f"Atlas cells are not plausible scene panels: aspect={aspect:.4f}")
        column_boundaries = []
        for row in range(2):
            columns, _ = solid.crop((0, row_boundaries[row], width, row_boundaries[row + 1])).getprojection()
            column_boundaries.append(gutter_boundaries(columns, 4, f"column in row {row + 1}"))
        # Non-divisible images and displaced transparent gutters can make the
        # measured cells differ by a pixel. Fit their combined virtual envelope
        # once, rather than stretch cells individually or clip transparent edges.
        local_left = min(cuts[column] - column * nominal_width for cuts in column_boundaries for column in range(4))
        local_right = max(cuts[column + 1] - column * nominal_width for cuts in column_boundaries for column in range(4))
        local_top = min(row_boundaries[row] - row * nominal_height for row in range(2))
        local_bottom = max(row_boundaries[row + 1] - row * nominal_height for row in range(2))
        local_width, local_height = local_right - local_left, local_bottom - local_top
        scale = min(VIEWPORT[2] / local_width, VIEWPORT[3] / local_height)
        base_left = VIEWPORT[0] + (VIEWPORT[2] - local_width * scale) / 2 - local_left * scale
        base_top = VIEWPORT[1] + (VIEWPORT[3] - local_height * scale) / 2 - local_top * scale
        frames, warnings = [], []
        covered = 0
        if abs(aspect - 1) > 0.02:
            warnings.append(f"Non-square generated cells ({nominal_width:g}x{nominal_height:g}); uniform contain scaling preserves proportions")
        for row in range(2):
            top, bottom = row_boundaries[row:row + 2]
            cuts = column_boundaries[row]
            for column in range(4):
                left, right = cuts[column:column + 2]
                source_rect = [left, top, right - left, bottom - top]
                rectangle = (left, top, right, bottom)
                frame_alpha = solid.crop(rectangle)
                bounds = frame_alpha.getbbox()
                frame_index = row * 4 + column
                if (not bounds or bounds[2] - bounds[0] < source_rect[2] * 0.12
                        or bounds[3] - bounds[1] < source_rect[3] * 0.20):
                    raise ValueError(f"Missing or incomplete scene in frame {frame_index + 1}: {path}")
                if bounds[0] < 2 or bounds[1] < 2 or bounds[2] > source_rect[2] - 2 or bounds[3] > source_rect[3] - 2:
                    raise ValueError(f"Scene touches/crosses cell edge in frame {frame_index + 1}: {path}")
                visible_count = frame_alpha.histogram()[255]
                if visible_count > source_rect[2] * source_rect[3] * 0.95:
                    raise ValueError(f"Frame {frame_index + 1} has an opaque panel background: {path}")
                covered += visible_count
                # A single scale and fixed virtual grid preserve furniture/camera
                # coordinates. Offset only compensates a cut placed in a gutter;
                # no character, prop, foot or visible-bounds alignment is applied.
                destination = [base_left + (left - column * nominal_width) * scale,
                               base_top + (top - row * nominal_height) * scale,
                               source_rect[2] * scale, source_rect[3] * scale]
                canvas_bounds = [destination[0] + bounds[0] * scale,
                                 destination[1] + bounds[1] * scale,
                                 destination[0] + bounds[2] * scale,
                                 destination[1] + bounds[3] * scale]
                if min(canvas_bounds[:2]) < -0.00001 or canvas_bounds[2] > CANVAS[0] + 0.00001 or canvas_bounds[3] > CANVAS[1] + 0.00001:
                    raise ValueError(f"Visible scene escapes the logical canvas in frame {frame_index + 1}: {canvas_bounds}")
                trimmed = image.crop((left + bounds[0], top + bounds[1], left + bounds[2], top + bounds[3]))
                frames.append({"index": frame_index, "source_rect": source_rect,
                               "destination_rect": [round(value, 6) for value in destination],
                               "visible_bounds_in_cell": list(bounds),
                               "visible_bounds_on_canvas": [round(value, 3) for value in canvas_bounds],
                               "visible_pixels": visible_count, "duration_ms": durations[frame_index],
                               "trimmed_pixel_size": list(trimmed.size),
                               "trimmed_pixel_sha256": hashlib.sha256(trimmed.tobytes()).hexdigest()})
        if covered != solid.histogram()[255]:
            raise ValueError("Atlas splitting lost or duplicated visible pixels")
        unique_frames = {(tuple(frame["trimmed_pixel_size"]), frame["trimmed_pixel_sha256"]) for frame in frames}
        if len(unique_frames) != 8:
            raise ValueError("Eight scene frames must not reuse identical trimmed PNG pixels")
        return {"size": [width, height], "sha256": hashlib.sha256(content).hexdigest(),
                "byte_count": len(content), "pixel_sha256": hashlib.sha256(image.tobytes()).hexdigest(),
                "alpha_extrema": list(extrema), "visible_alpha_threshold": 32,
                "grid": GRID, "row_boundaries": row_boundaries,
                "column_boundaries_by_row": column_boundaries,
                "nominal_cell_size": [nominal_width, nominal_height], "uniform_scale": scale,
                "virtual_cell_envelope": [local_left, local_top, local_width, local_height],
                "scene_viewport": VIEWPORT, "cycle_ms": sum(durations), "frames": frames,
                "geometry_warnings": warnings}


def static_snapshot() -> dict[str, str]:
    directory = safe_path(ROOT, f"assets/characters/xiaomian/{APPEARANCE}", must_exist=False)
    path = safe_path(directory, "manifest.json")
    manifest = json.loads(path.read_text(encoding="utf-8-sig"))
    if manifest.get("appearance_id") != APPEARANCE:
        raise ValueError("Wrong installed static appearance")
    records = manifest.get("assets", [])
    if {record.get("id") for record in records} != set(STATIC.EXPRESSIONS) or len(records) != 11:
        raise ValueError("The original eleven static expressions must remain installed")
    result = {str(path): digest(path)}
    for record in records:
        asset = safe_path(directory, record["file"])
        if digest(asset) != record["sha256"]:
            raise ValueError(f"Installed static asset differs from its manifest: {asset}")
        if record["id"] == "idle" and record["sha256"] != STATIC.APPROVED_HASH:
            raise ValueError("Installed idle is no longer the approved original")
        result[str(asset)] = record["sha256"]
    return result


def validate_selection() -> tuple[dict, list[tuple[Path, str]], dict[str, str]]:
    source = safe_path(ROOT, f"output/character-resources/{PACK}", must_exist=False)
    selection_path = safe_path(source, "selection.json")
    selection = json.loads(selection_path.read_text(encoding="utf-8-sig"))
    if selection.get("scene_pack_id") != PACK or selection.get("appearance_id") != APPEARANCE:
        raise ValueError("Selection must name the approved Q-version scene pack and appearance")
    if selection.get("canvas", CANVAS) != CANVAS or selection.get("anchor", [561, 1366]) != [561, 1366]:
        raise ValueError("Selection geometry must match the 1122x1402 Q-version runtime canvas")
    if selection.get("ready_for_packaging") is not True:
        raise ValueError("Scene selection is still under review")
    approved = selection.get("approved_master", {})
    if approved.get("source") != STATIC.APPROVED_MASTER or approved.get("sha256") != STATIC.APPROVED_HASH:
        raise ValueError("Scene selection must reference the exact user-approved master")
    if digest(safe_path(ROOT, STATIC.APPROVED_MASTER)) != STATIC.APPROVED_HASH:
        raise ValueError("The approved original master changed")
    if set(selection.get("clips", {})) != set(SCENES):
        raise ValueError("The scene pack requires exactly reading, tea, rest, dance, fan and noodles")
    snapshot = static_snapshot()
    records, copies = [], []
    for scene in SCENES:
        entry = selection["clips"][scene]
        if entry.get("grid") != GRID or entry.get("frame_count", 8) != 8 or entry.get("loop", True) is not True:
            raise ValueError(f"Scene must use a 4x2 atlas: {scene}")
        label = entry.get("label", LABELS[scene])
        if not isinstance(label, str) or not label.strip() or len(label) > 80:
            raise ValueError(f"Invalid scene label: {scene}")
        path = safe_path(source, entry["source"])
        prompt = safe_path(source, entry["prompt"])
        if not prompt.read_text(encoding="utf-8-sig").strip():
            raise ValueError(f"Missing prompt/provenance: {scene}")
        info = measure_atlas(path, entry.get("durations_ms"))
        info.update({"id": scene, "label": label, "file": f"{scene}.png", "loop": True,
                     "source": path.relative_to(ROOT.resolve()).as_posix(),
                     "prompt": prompt.relative_to(ROOT.resolve()).as_posix(), "prompt_sha256": digest(prompt)})
        records.append(info)
        copies.append((path, info["file"]))
    if len({record["sha256"] for record in records}) != len(SCENES) or len({record["pixel_sha256"] for record in records}) != len(SCENES):
        raise ValueError("Different scene actions must not reuse the same atlas")
    manifest = {"schema_version": 1, "scene_pack_id": PACK, "appearance_id": APPEARANCE,
                "generation": "built-in image_gen", "approved_master": approved,
                "status": "installed_for_user_evaluation", "canvas": CANVAS,
                "scene_viewport": VIEWPORT, "authored_scenes": list(SCENES), "frame_count": 48,
                "selection_sha256": digest(selection_path), "clips": records,
                "pixel_processing": "Original PNG bytes; source rectangles and one uniform scene scale only; no image edits or synthetic frames",
                "placement": "Fixed virtual 4x2 scene grid; furniture and character are never individually realigned"}
    manifest["layout_header_sha256"] = hashlib.sha256(render_header(manifest).encode("utf-8")).hexdigest()
    return manifest, copies, snapshot


def render_header(manifest: dict) -> str:
    lines = ["#pragma once", "", "// Generated by scripts/package-chibi-pixel-scenes.py --install.",
             "// Original PNG bytes; fixed scene coordinates preserve prop placement.",
             '#include "character/CharacterAnimationClip.h"', "#include <array>", "#include <span>",
             "#include <string_view>", "", "struct ChibiPixelSceneFrameLayout final", "{",
             "    CharacterSpriteRegion source;", "    CharacterFrameDestination destination;",
             "    unsigned int durationMs;", "};", "",
             "[[nodiscard]] inline std::span<const ChibiPixelSceneFrameLayout> GetChibiPixelSceneLayout(",
             "    std::wstring_view sceneId) noexcept", "{"]
    for record in manifest["clips"]:
        lines += [f'    if (sceneId == L"{record["id"]}")', "    {",
                  "        static constexpr std::array<ChibiPixelSceneFrameLayout, 8> frames = {{"]
        for frame in record["frames"]:
            source = ", ".join(str(value) for value in frame["source_rect"])
            destination = ", ".join(f"{value:.6f}f" for value in frame["destination_rect"])
            lines.append(f'            {{{{{source}}}, {{{destination}}}, {frame["duration_ms"]}}},')
        lines += ["        }};", "        return frames;", "    }"]
    lines += ["    return {};", "}", ""]
    return "\n".join(lines)


def render_preview(manifest: dict) -> str:
    data = {"canvas": CANVAS, "clips": [{"id": record["id"], "label": record["label"],
              "url": f"../../../../assets/scenes/{PACK}/{record['file']}", "frames": record["frames"],
              "cycle_ms": record["cycle_ms"]} for record in manifest["clips"]]}
    serialized = json.dumps(data, ensure_ascii=False).replace("<", "\\u003c")
    return """<!doctype html><html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>小棉 · Q版日常小场景</title><style>
:root{font-family:system-ui,"Microsoft YaHei",sans-serif;color:#654d43;background:#fbf7f1}*{box-sizing:border-box}body{margin:0}main{max-width:1170px;margin:auto;padding:30px 24px 44px}h1{font-size:28px;margin:7px 0 10px}p{line-height:1.65}.eyebrow{font-size:12px;letter-spacing:.18em;color:#a7826d}.intro{color:#907668;margin:0 0 24px}.layout{display:grid;grid-template-columns:minmax(270px,1fr) 300px;gap:24px}.panel{border:1px solid #e6d9cc;border-radius:22px;background:#fffdf8;padding:20px}.stage{position:relative;border-radius:14px;overflow:hidden;height:min(67vh,690px);min-height:350px;display:grid;place-items:center}.stage canvas{display:block;height:100%;max-height:100%;max-width:100%;width:auto;object-fit:contain;image-rendering:pixelated}.checker{background-color:#fff;background-image:linear-gradient(45deg,#eee7df 25%,transparent 25%),linear-gradient(-45deg,#eee7df 25%,transparent 25%),linear-gradient(45deg,transparent 75%,#eee7df 75%),linear-gradient(-45deg,transparent 75%,#eee7df 75%);background-size:24px 24px;background-position:0 0,0 12px,12px -12px,-12px 0}.cream{background:#f6eadb}.dark{background:#38302e}.green{background:#dce5db}button{font:inherit;color:inherit;cursor:pointer;border:1px solid #d9c7b7;background:#fffdfa;border-radius:9px;padding:9px 12px}button[aria-pressed=true]{border-color:#a77a5b;background:#f3e5d4;box-shadow:0 0 0 1px #a77a5b}button:focus-visible,a:focus-visible,input:focus-visible{outline:3px solid #be8968;outline-offset:3px}button:disabled{cursor:wait;opacity:.45}.scenes{display:grid;gap:10px}.scenes button{text-align:left;padding:15px}.toolbar{display:flex;flex-wrap:wrap;align-items:center;gap:8px;margin:15px 0;font-size:13px}.note{font-size:13px;color:#947b6b}.frame{display:flex;align-items:center;gap:12px}.frame input{flex:1;min-width:0}a{color:#886754;text-underline-offset:4px}.status{min-height:1.7em;font-size:13px}.current{font-size:20px;margin:0 0 16px}@media(max-width:740px){main{padding:22px 14px}.layout{grid-template-columns:1fr}.stage{height:53vh;min-height:320px}.scenes{grid-template-columns:repeat(3,1fr)}.scenes button{text-align:center;padding:12px 5px}}
</style></head><body><main><div class="eyebrow">XIAO MIAN · LITTLE DAILY SCENES</div><h1>小棉 · Q版日常小场景</h1><p class="intro">读一会儿书，喝口热茶，和小棉慢慢过日常。</p>
<div class="layout"><section class="panel" aria-label="场景预览"><div id="stage" class="stage checker"><canvas id="scene" width="1122" height="1402" aria-label="小棉日常场景"></canvas></div>
<div class="toolbar"><button id="play" disabled>播放</button><button id="previous" disabled>上一帧</button><button id="next" disabled>下一帧</button><label><input id="loop" type="checkbox" checked> 循环</label></div>
<div class="frame"><input id="seek" type="range" min="0" max="7" value="0" step="1" aria-label="选择动画帧" disabled><span id="counter">1 / 8</span></div><p id="status" class="status" aria-live="polite">正在加载小棉…</p></section>
<aside class="panel"><h2 id="current" class="current">安静阅读</h2><div id="scenes" class="scenes" role="group" aria-label="选择场景"></div><div class="toolbar" role="group" aria-label="预览背景"><span>背景</span><button data-bg="checker" aria-pressed="true">透明格</button><button data-bg="cream" aria-pressed="false">奶油</button><button data-bg="dark" aria-pressed="false">深色</button><button data-bg="green" aria-pressed="false">浅绿</button></div>
<p><a id="original" href="#" target="_blank" rel="noopener">查看原始场景图集</a></p><p class="note">每个场景包含 8 张绘制帧。可以循环播放，也可以暂停，慢慢看每一个小动作。</p></aside></div></main>
<script type="application/json" id="pack-data">""" + serialized + """</script><script>
const data=JSON.parse(document.getElementById('pack-data').textContent),canvas=document.getElementById('scene'),ctx=canvas.getContext('2d');
const play=document.getElementById('play'),seek=document.getElementById('seek'),status=document.getElementById('status'),loop=document.getElementById('loop');
let selected=0,frame=0,running=false,loaded=false,lastTime=null,elapsed=0,token=0,atlas=null;
ctx.imageSmoothingEnabled=false;
function controls(){play.disabled=!loaded;seek.disabled=!loaded;document.getElementById('previous').disabled=!loaded;document.getElementById('next').disabled=!loaded;play.textContent=running?'暂停':'播放';seek.value=frame;document.getElementById('counter').textContent=`${frame+1} / 8`;}
function draw(){ctx.clearRect(0,0,canvas.width,canvas.height);if(loaded){const f=data.clips[selected].frames[frame];ctx.drawImage(atlas,...f.source_rect,...f.destination_rect);}controls();}
function pause(){running=false;lastTime=null;elapsed=0;controls();}
function step(delta){pause();frame=(frame+delta+8)%8;draw();}
function select(index){const generation=++token;pause();selected=index;frame=0;loaded=false;draw();const clip=data.clips[index];document.getElementById('current').textContent=clip.label;document.getElementById('original').href=clip.url;canvas.setAttribute('aria-label',`小棉${clip.label}场景`);document.querySelectorAll('[data-scene]').forEach(button=>button.setAttribute('aria-pressed',String(button.dataset.scene===clip.id)));status.textContent='正在加载小棉…';const image=new Image();image.onload=()=>{if(generation!==token)return;atlas=image;loaded=true;status.textContent=`${clip.label} · 8 帧 · ${(clip.cycle_ms/1000).toFixed(2)} 秒`;draw();};image.onerror=()=>{if(generation===token){status.textContent='场景图集加载失败，请检查资源文件是否完整。';controls();}};image.src=clip.url;}
for(const [index,clip] of data.clips.entries()){const button=document.createElement('button');button.textContent=clip.label;button.dataset.scene=clip.id;button.setAttribute('aria-pressed','false');button.addEventListener('click',()=>select(index));document.getElementById('scenes').append(button);}
play.addEventListener('click',()=>{if(!loaded)return;if(running){pause();return;}if(frame===7&&!loop.checked)frame=0;running=true;lastTime=null;elapsed=0;draw();});document.getElementById('previous').addEventListener('click',()=>step(-1));document.getElementById('next').addEventListener('click',()=>step(1));seek.addEventListener('input',()=>{const requested=Number(seek.value);pause();frame=requested;draw();});
document.querySelectorAll('[data-bg]').forEach(button=>button.addEventListener('click',()=>{document.getElementById('stage').className='stage '+button.dataset.bg;document.querySelectorAll('[data-bg]').forEach(item=>item.setAttribute('aria-pressed',String(item===button)));}));
document.addEventListener('visibilitychange',()=>{lastTime=null;});function tick(time){if(running&&loaded&&!document.hidden){if(lastTime!==null){elapsed+=Math.min(time-lastTime,250);const frames=data.clips[selected].frames;while(elapsed>=frames[frame].duration_ms){elapsed-=frames[frame].duration_ms;if(frame===7&&!loop.checked){pause();break;}frame=(frame+1)%8;draw();}}lastTime=time;}requestAnimationFrame(tick);}select(0);requestAnimationFrame(tick);
</script></body></html>
"""


def check_snapshot(snapshot: dict[str, str]) -> None:
    for filename, expected in snapshot.items():
        path = Path(filename)
        if not path.is_file() or digest(path) != expected:
            raise ValueError(f"Original static expression pack changed during scene packaging: {path}")


def install(manifest: dict, copies: list[tuple[Path, str]], snapshot: dict[str, str]) -> Path:
    target = safe_path(ROOT, f"assets/scenes/{PACK}", must_exist=False)
    preview = safe_path(ROOT, f"output/character-resources/{PACK}/preview/index.html", must_exist=False)
    header = safe_path(ROOT, HEADER, must_exist=False)
    outputs = [(safe_path(target, "manifest.json", must_exist=False),
                (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode("utf-8")),
               (header, render_header(manifest).encode("utf-8")),
               (preview, render_preview(manifest).encode("utf-8"))]
    expected = {record["file"]: record["sha256"] for record in manifest["clips"]}
    for source, relative in copies:
        content = source.read_bytes()
        if hashlib.sha256(content).hexdigest() != expected[relative]:
            raise ValueError(f"Selected atlas changed after validation: {source}")
        outputs.append((safe_path(target, relative, must_exist=False), content))
    check_snapshot(snapshot)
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
    for path, content in outputs[3:] + outputs[:3]:
        STATIC.checked_write(path, content)
    check_snapshot(snapshot)
    return preview


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", action="store_true")
    parser.add_argument("--inspect", metavar="REPO_RELATIVE_PNG", help="Read-only measurement of one 4x2 scene atlas")
    args = parser.parse_args()
    if args.inspect:
        if args.install:
            parser.error("--inspect cannot be combined with --install")
        print(json.dumps(measure_atlas(safe_path(ROOT, args.inspect), [180] * 8), ensure_ascii=False, indent=2))
        return
    manifest, copies, snapshot = validate_selection()
    preview = install(manifest, copies, snapshot) if args.install else None
    print(json.dumps({"scene_pack": PACK, "installed": args.install, "scenes": 6, "frames": 48,
                      "preview": str(preview) if preview else None, "static_files_preserved": len(snapshot),
                      "atlases": [{key: record[key] for key in ("id", "size", "nominal_cell_size", "uniform_scale", "cycle_ms", "geometry_warnings")}
                                  for record in manifest["clips"]]}, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
