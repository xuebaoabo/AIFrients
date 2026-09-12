"""Package real eight-direction PNG renders into an offline visual review.

Requires Pillow. Source PNGs are read and copied byte-for-byte, never edited.
This tool does not repair poses, align subjects, create frames, or approve art.

Example:
  python build_preview.py --input renders --output review --frames 24 --fps 25
"""

from __future__ import annotations

import argparse
from collections import defaultdict
from datetime import datetime, timezone
import hashlib
import html
import json
import math
from pathlib import Path
import re
import shutil

from PIL import Image, ImageDraw, ImageFont


DIRECTIONS = (
    ("front", "前方"), ("front_right", "右前方"), ("right", "右侧"),
    ("back_right", "右后方"), ("back", "后方"), ("back_left", "左后方"),
    ("left", "左侧"), ("front_left", "左前方"),
)
LABELS = dict(DIRECTIONS)


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def font(size: int) -> ImageFont.ImageFont:
    for candidate in ("C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/arial.ttf",
                      "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
        if Path(candidate).is_file():
            return ImageFont.truetype(candidate, size)
    return ImageFont.load_default()


def target(output: Path, relative: str) -> Path:
    path = output / relative
    if not path.resolve().is_relative_to(output.resolve()):
        raise ValueError(f"Output path escapes the chosen directory: {path}")
    path.parent.mkdir(parents=True, exist_ok=True)
    return path


def discover(source: Path, directions: list[str], count: int | None, start: int):
    indexed = {direction: {} for direction in directions}
    for path in source.iterdir():
        if not path.is_file():
            continue
        for direction in directions:
            match = re.fullmatch(rf"walk_{re.escape(direction)}_(\d+)\.png", path.name,
                                 flags=re.IGNORECASE)
            if match:
                index = int(match.group(1))
                if index in indexed[direction]:
                    raise ValueError(f"Duplicate numeric index {direction}/{index}: "
                                     f"{indexed[direction][index].name}, {path.name}")
                indexed[direction][index] = path
                break
    if count is None:
        sizes = {}
        for direction, frames in indexed.items():
            available = [i for i in frames if i >= start]
            if not available:
                raise ValueError(f"No frames for direction {direction}, starting at {start}.")
            sizes[direction] = max(available) - start + 1
        if len(set(sizes.values())) != 1:
            raise ValueError(f"Direction lengths differ: {sizes}; use --frames only for an "
                             "intentional equal-length subset.")
        count = next(iter(sizes.values()))
    expected = list(range(start, start + count))
    result, excluded = {}, []
    for direction, frames in indexed.items():
        missing = [i for i in expected if i not in frames]
        if missing:
            raise ValueError(f"Missing {direction} frames: {missing}")
        result[direction] = [(i, frames[i]) for i in expected]
        excluded.extend(str(path.resolve()) for i, path in frames.items() if i not in expected)
    return result, excluded, count


def inspect_frame(index: int, path: Path) -> dict:
    before = sha256(path)
    with Image.open(path) as image:
        if image.format != "PNG" or getattr(image, "n_frames", 1) != 1:
            raise ValueError(f"Expected one still PNG frame: {path}")
        image.load()
        rgba = image.convert("RGBA")
        alpha = rgba.getchannel("A")
        histogram = alpha.histogram()
        digest = hashlib.sha256(f"RGBA:{image.width}x{image.height}:".encode("ascii"))
        digest.update(rgba.tobytes())
        return {
            "index": index, "filename": path.name, "source_path": str(path.resolve()),
            "width": image.width, "height": image.height, "mode": image.mode,
            "has_alpha": "A" in image.getbands() or "transparency" in image.info,
            "alpha_min": alpha.getextrema()[0], "alpha_max": alpha.getextrema()[1],
            "alpha_bbox": alpha.getbbox(), "transparent_pixels": histogram[0],
            "partial_alpha_pixels": sum(histogram[1:255]), "opaque_pixels": histogram[255],
            "sha256_file": before, "sha256_rgba": digest.hexdigest(),
            "file_bytes": path.stat().st_size,
        }


def background(size: tuple[int, int], style: str = "checker") -> Image.Image:
    image = Image.new("RGB", size, {"light": "#f9f6f0", "dark": "#242731",
                                   "checker": "#e8e4dc"}[style])
    if style == "checker":
        draw = ImageDraw.Draw(image)
        step = max(8, min(size) // 18)
        for y in range(0, size[1], step):
            for x in range(0, size[0], step):
                if (x // step + y // step) % 2:
                    draw.rectangle((x, y, x + step - 1, y + step - 1), fill="#cfc8bd")
    return image


def thumbnail(frame: dict, canvas: tuple[int, int], height: int, style: str) -> Image.Image:
    scale = height / canvas[1]
    size = (max(1, round(canvas[0] * scale)), height)
    image = background(size, style)
    with Image.open(frame["source_path"]) as source:
        rgba = source.convert("RGBA").resize(
            (max(1, round(frame["width"] * scale)), max(1, round(frame["height"] * scale))),
            Image.Resampling.LANCZOS)
        # A common canvas and scale retain source origin and visible placement drift.
        image.paste(rgba, (0, 0), rgba)
    return image


def gif_durations(count: int, fps: float) -> list[int]:
    # GIF stores centiseconds. Balanced rounding preserves average requested speed.
    endpoints = [round(i * 100 / fps) * 10 for i in range(count + 1)]
    return [max(10, endpoints[i + 1] - endpoints[i]) for i in range(count)]


def save_gif(frames: list[Image.Image], path: Path, durations: list[int]) -> dict:
    selected = sorted(set(min(len(frames) - 1, i * len(frames) // 6) for i in range(6)))
    samples = []
    for index in selected:
        sample = frames[index].copy()
        sample.thumbnail((256, 256), Image.Resampling.LANCZOS)
        samples.append(sample)
    palette_source = Image.new("RGB", (sum(s.width for s in samples), max(s.height for s in samples)))
    offset = 0
    for sample in samples:
        palette_source.paste(sample, (offset, 0))
        offset += sample.width
    palette = palette_source.quantize(colors=256, method=Image.Quantize.MEDIANCUT)
    quantized = [image.quantize(palette=palette, dither=Image.Dither.NONE) for image in frames]
    quantized[0].save(path, save_all=True, append_images=quantized[1:], duration=durations,
                      loop=0, disposal=2, optimize=False)
    with Image.open(path) as encoded:
        encoded_count = encoded.n_frames
        total = 0
        for index in range(encoded_count):
            encoded.seek(index)
            total += encoded.info.get("duration", 0)
    return {"filename": path.name, "encoded_frames": encoded_count,
            "encoded_duration_ms": total, "requested_frame_durations_ms": durations,
            "note": "GIF may combine identical consecutive images; copied PNGs retain every index."}


def sheet(frames: list[dict], canvas: tuple[int, int], output: Path, heading: str,
          columns: int = 8, height: int = 168):
    width = max(1, round(canvas[0] * height / canvas[1]))
    cell_w, cell_h = width + 12, height + 35
    columns = min(columns, len(frames))
    rows = math.ceil(len(frames) / columns)
    image = Image.new("RGB", (columns * cell_w + 12, 42 + rows * cell_h), "#faf7f2")
    draw = ImageDraw.Draw(image)
    draw.text((10, 10), heading, fill="#453d34", font=font(15))
    for position, frame in enumerate(frames):
        x, y = 6 + position % columns * cell_w, 39 + position // columns * cell_h
        image.paste(thumbnail(frame, canvas, height, "checker"), (x, y))
        draw.text((x, y + height + 5), f"{frame['index']:02d}", fill="#4b433a", font=font(12))
    image.save(output, quality=92, optimize=True)


HTML = r'''<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>__TITLE__</title><style>
:root{font:15px/1.55 system-ui,"Microsoft YaHei",sans-serif;color:#343b45;background:#f0f2f5}*{box-sizing:border-box}
body{max-width:1320px;margin:auto;padding:24px}h1{font-size:25px;margin:0 0 6px}p{margin:8px 0}.muted{color:#66717f}
.panel{background:white;border:1px solid #d6dce4;border-radius:14px;padding:16px;margin:16px 0}.controls{display:flex;gap:9px;flex-wrap:wrap;align-items:end}
button,select,input{font:inherit;border:1px solid #b6c1ce;border-radius:7px;padding:7px;background:#fff;color:#283343}button{cursor:pointer}button.active{background:#dcebf8;border-color:#648eb6}
label{display:grid;gap:3px;font-size:12px}input[type=number]{width:78px}.scrub{display:flex;gap:12px;align-items:center;margin-top:15px}.scrub input{flex:1;min-width:100px;padding:0}
.main{display:grid;grid-template-columns:minmax(200px,440px) 1fr;gap:24px;align-items:start}.stage{position:relative;width:100%;overflow:hidden;border:1px solid #c2c8d1;border-radius:10px}
.stage img{position:absolute;top:0;left:0;display:block;max-width:none}.bg-light .stage{background:#f9f6f0}.bg-dark .stage{background:#242731}.bg-checker .stage{background-color:#e8e4dc;background-image:conic-gradient(#cfc8bd 25%,transparent 0 50%,#cfc8bd 0 75%,transparent 0);background-size:28px 28px}
.grid{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:12px}.tilebutton{border:0;padding:0;background:transparent;text-align:left}.caption{padding:5px 0;font-size:13px}.selected .stage{outline:3px solid #5d90ba;outline-offset:2px}.stage.guide:after{content:"";position:absolute;inset:0;pointer-events:none;background:linear-gradient(to right,transparent calc(50% - .5px),#cf4389aa calc(50% - .5px),#cf4389aa calc(50% + .5px),transparent calc(50% + .5px))}
.status{font-variant-numeric:tabular-nums}a{color:#315e89}code{word-break:break-all}.warning{color:#986033}table{border-collapse:collapse;width:100%;font-size:13px}th,td{padding:7px;border-bottom:1px solid #e0e4eb;text-align:left}.links{display:flex;gap:12px;flex-wrap:wrap}
@media(max-width:760px){body{padding:12px}.main{grid-template-columns:1fr}.hero{max-width:400px;margin:auto;width:100%}.grid{grid-template-columns:repeat(2,minmax(0,1fr))}.panel{padding:12px}}
</style></head><body class="bg-checker"><h1>__TITLE__</h1><p class="muted">__NOTE__</p>
<div class="panel"><div class="controls"><button id="play">播放</button><button id="prev">← 上一帧</button><button id="next">下一帧 →</button>
<label>方向<select id="direction"></select></label><label>FPS<input type="number" id="fps" min="1" max="100" step="0.1"></label>
<button data-bg="light">浅色</button><button data-bg="dark">深色</button><button data-bg="checker" class="active">棋盘</button>
<label>中心参照线<input type="checkbox" id="guides"></label></div><div class="scrub"><input id="scrub" type="range" min="0" step="1"><span id="position"></span></div>
<p class="status" id="status"></p><p id="loading" class="muted"></p></div>
<div class="main"><div class="hero"><div class="stage" id="hero"><img alt="当前方向的原始渲染帧"></div></div>
<div><p>选择方向或点击下方小图。所有方向保持同一帧位，空格播放/暂停，左右键逐帧。</p><div class="grid" id="grid"></div>
<div class="panel"><div class="links"><a href="overview.gif">同步 GIF 总览</a><a href="contact_sheet.jpg">关键相位联系表</a><a href="audit.json">完整审计 JSON</a></div>
<p id="directionLinks" class="links"></p><p class="muted">原 PNG 以相同字节复制到本文件夹。背景、缩略图和 GIF 只用于预览；原始画布、位置和比例未被自动修正。</p>
<details><summary>尺寸、透明度和重复帧检查</summary><div id="audit"></div></details></div></div></div>
<script type="application/json" id="data">__DATA__</script><script>
'use strict';const data=JSON.parse(document.getElementById('data').textContent),el=id=>document.getElementById(id);
let selected=data.directions[0],position=0,playing=false,last=0;const count=data.frame_count,cache=[];
el('fps').value=data.fps;el('scrub').max=count-1;el('play').disabled=count<2;
for(const direction of data.directions){const option=document.createElement('option');option.value=direction;option.textContent=data.sequences[direction].label;el('direction').append(option);
const button=document.createElement('button');button.className='tilebutton';button.dataset.direction=direction;button.innerHTML='<div class="stage"><img></div><div class="caption"></div>';button.querySelector('.caption').textContent=data.sequences[direction].label;button.querySelector('img').alt=data.sequences[direction].label;button.onclick=()=>{selected=direction;show();};el('grid').append(button);}
document.querySelectorAll('.stage').forEach(stage=>stage.style.aspectRatio=`${data.canvas[0]}/${data.canvas[1]}`);
function display(image,frame){image.style.width=`${frame.width/data.canvas[0]*100}%`;image.src=frame.preview_url;}
function show(){const frame=data.sequences[selected].frames[position];display(el('hero').querySelector('img'),frame);el('direction').value=selected;el('scrub').value=position;
el('position').textContent=`${position+1} / ${count}`;el('status').textContent=`${data.sequences[selected].label} · ${frame.filename} · ${frame.width}×${frame.height} ${frame.mode} · alpha ${frame.alpha_min}–${frame.alpha_max} · ${(count/Number(el('fps').value)).toFixed(3)} 秒/圈`;
document.querySelectorAll('.tilebutton').forEach(button=>{display(button.querySelector('img'),data.sequences[button.dataset.direction].frames[position]);button.classList.toggle('selected',button.dataset.direction===selected);});
el('directionLinks').replaceChildren();for(const [label,url] of [['当前方向 GIF',`gifs/${selected}.gif`],['当前方向全部帧联系表',`contact_sheets/${selected}.jpg`],['当前原始 PNG',frame.preview_url]]){const a=document.createElement('a');a.textContent=label;a.href=url;el('directionLinks').append(a);}}
function setPlaying(value){playing=value&&count>1;last=performance.now();el('play').textContent=playing?'暂停':'播放';}
function move(delta){setPlaying(false);position=(position+delta+count)%count;show();}
el('play').onclick=()=>setPlaying(!playing);el('prev').onclick=()=>move(-1);el('next').onclick=()=>move(1);el('direction').onchange=()=>{selected=el('direction').value;show();};
el('scrub').oninput=()=>{setPlaying(false);position=Number(el('scrub').value);show();};
el('fps').onchange=()=>{const fps=Number(el('fps').value);if(!Number.isFinite(fps)||fps<1||fps>100)el('fps').value=data.fps;last=performance.now();show();};
document.querySelectorAll('[data-bg]').forEach(button=>button.onclick=()=>{document.body.className=`bg-${button.dataset.bg}`;document.querySelectorAll('[data-bg]').forEach(b=>b.classList.toggle('active',b===button));});
el('guides').onchange=()=>document.querySelectorAll('.stage').forEach(stage=>stage.classList.toggle('guide',el('guides').checked));
document.addEventListener('keydown',event=>{if(['INPUT','SELECT','BUTTON','TEXTAREA'].includes(event.target.tagName))return;if(event.code==='Space'){event.preventDefault();setPlaying(!playing);}if(event.code==='ArrowLeft'){event.preventDefault();move(-1);}if(event.code==='ArrowRight'){event.preventDefault();move(1);}});
document.addEventListener('visibilitychange',()=>{if(document.hidden)setPlaying(false);});
function tick(now){if(playing){const interval=1000/Number(el('fps').value),advance=Math.floor((now-last)/interval);if(advance>0){position=(position+advance)%count;last+=advance*interval;show();}}requestAnimationFrame(tick);}
let loaded=0;const failed=[];function loadStatus(){el('loading').textContent=`已加载 ${loaded}/${count*data.directions.length} 张渲染帧`+(failed.length?`；加载失败：${failed.join(', ')}`:'');el('loading').classList.toggle('warning',failed.length>0);}
for(const direction of data.directions)for(const frame of data.sequences[direction].frames){const image=new Image();image.onload=()=>{loaded++;loadStatus();};image.onerror=()=>{failed.push(frame.filename);loadStatus();};image.src=frame.preview_url;cache.push(image);}
const table=document.createElement('table');table.innerHTML='<thead><tr><th>方向</th><th>独立像素帧</th><th>首尾相同</th></tr></thead><tbody></tbody>';for(const direction of data.directions){const sequence=data.sequences[direction],row=document.createElement('tr');for(const text of [sequence.label,`${sequence.unique_rgba_frames}/${count}`,sequence.first_last_identical?'是':'否']){const cell=document.createElement('td');cell.textContent=text;row.append(cell);}table.querySelector('tbody').append(row);}el('audit').append(table);
for(const warning of data.warnings){const p=document.createElement('p');p.className='warning';p.textContent=warning;el('audit').append(p);}
show();loadStatus();requestAnimationFrame(tick);
</script></body></html>'''


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--input", required=True, type=Path, help="Directory containing walk_DIRECTION_01.png etc.")
    parser.add_argument("--output", required=True, type=Path, help="Separate, portable preview output directory.")
    parser.add_argument("--fps", type=float, default=25, help="1–100 FPS, default 25.")
    parser.add_argument("--frames", type=int, help="Frames per direction; default infers a contiguous equal length.")
    parser.add_argument("--start-index", type=int, default=1, help="First filename index, default 1.")
    parser.add_argument("--directions", default=",".join(LABELS), help="Comma-separated known directions; default all eight.")
    parser.add_argument("--height", type=int, default=480, help="Individual GIF height, default 480.")
    parser.add_argument("--overview-height", type=int, default=240, help="Each overview tile height, default 240.")
    parser.add_argument("--background", choices=("light", "dark", "checker"), default="checker")
    parser.add_argument("--title", default="3D 八方向走路预览")
    parser.add_argument("--note", default="现成 3D 人物的动作样本；技术检查不代表动作或外观验收。")
    args = parser.parse_args()
    directions = [value.strip() for value in args.directions.split(",") if value.strip()]
    if not directions or len(set(directions)) != len(directions) or any(d not in LABELS for d in directions):
        parser.error("--directions must contain unique direction names from: " + ",".join(LABELS))
    if not math.isfinite(args.fps) or not 1 <= args.fps <= 100:
        parser.error("--fps must be between 1 and 100.")
    if args.frames is not None and args.frames < 1:
        parser.error("--frames must be positive.")
    if args.start_index < 0 or not 64 <= args.height <= 2048 or not 64 <= args.overview_height <= 1024:
        parser.error("Use a non-negative start index, GIF height 64–2048 and overview height 64–1024.")
    source, output = args.input.resolve(), args.output.resolve()
    if not source.is_dir() or source == output:
        parser.error("Input must be an existing directory distinct from output.")
    found, excluded, count = discover(source, directions, args.frames, args.start_index)
    sequences, all_frames, warnings = {}, [], []
    for direction, entries in found.items():
        frames = [inspect_frame(index, path) for index, path in entries]
        duplicates = defaultdict(list)
        for frame in frames:
            duplicates[frame["sha256_rgba"]].append(frame["index"])
        first_last = len(frames) > 1 and frames[0]["sha256_rgba"] == frames[-1]["sha256_rgba"]
        sequences[direction] = {"label": LABELS[direction], "frames": frames,
                                "unique_rgba_frames": len(duplicates), "first_last_identical": first_last,
                                "duplicate_pixel_groups": [indices for indices in duplicates.values() if len(indices) > 1]}
        if len(duplicates) < len(frames):
            warnings.append(f"{direction}: {len(frames) - len(duplicates)} 个重复像素帧；仅记录，不自动删帧。")
        if first_last:
            warnings.append(f"{direction}: 首帧和末帧像素相同，请逐帧检查循环接缝。")
        all_frames.extend(frames)
    dimensions = sorted(set((f["width"], f["height"]) for f in all_frames))
    canvas = (max(f["width"] for f in all_frames), max(f["height"] for f in all_frames))
    if len(dimensions) != 1:
        warnings.append("源图片尺寸不一致；预览使用最大画布和统一比例，从原点绘制，未自动对齐。")
    no_alpha = [f["filename"] for f in all_frames if not f["has_alpha"]]
    no_transparency = [f["filename"] for f in all_frames if f["transparent_pixels"] == 0]
    empty = [f["filename"] for f in all_frames if f["alpha_max"] == 0]
    if no_alpha:
        warnings.append(f"{len(no_alpha)} 帧没有 alpha 通道或透明索引。")
    if no_transparency:
        warnings.append(f"{len(no_transparency)} 帧没有完全透明像素，切换背景可能被原背景遮住。")
    if empty:
        warnings.append(f"{len(empty)} 帧完全透明，没有可见人物。")
    global_duplicates = defaultdict(list)
    identical_sequences = defaultdict(list)
    for direction in directions:
        sequence = sequences[direction]["frames"]
        identical_sequences[tuple(f["sha256_rgba"] for f in sequence)].append(direction)
        for frame in sequence:
            global_duplicates[frame["sha256_rgba"]].append(frame["filename"])
    same_direction_groups = [names for names in identical_sequences.values() if len(names) > 1]
    for names in same_direction_groups:
        warnings.append(f"以下方向的完整像素序列完全相同，请核对相机朝向：{', '.join(names)}。")
    audit = {"generated_at_utc": datetime.now(timezone.utc).isoformat(), "title": args.title,
             "note": args.note, "input_directory": str(source), "output_directory": str(output),
             "directions": directions, "frame_count": count, "fps": args.fps,
             "cycle_duration_seconds": count / args.fps, "canvas": canvas,
             "uniform_dimensions": len(dimensions) == 1, "source_dimensions": dimensions,
             "frames_without_alpha": no_alpha, "frames_without_transparent_pixels": no_transparency,
             "empty_frames": empty, "excluded_source_files": excluded,
             "unique_file_hashes_global": len({f["sha256_file"] for f in all_frames}),
             "unique_rgba_hashes_global": len(global_duplicates),
             "duplicate_pixel_groups_global": [names for names in global_duplicates.values() if len(names) > 1],
             "identical_direction_sequences": same_direction_groups,
             "sequences": sequences, "warnings": warnings,
             "art_approved": False, "source_unchanged": None,
             "preview_policy": "Original PNG bytes are copied unchanged. No alignment, repaired anatomy, interpolation, or artwork approval."}
    output.mkdir(parents=True, exist_ok=True)
    for frame in all_frames:
        path = target(output, f"frames/{frame['filename']}")
        original = Path(frame["source_path"])
        if path.exists() and path.samefile(original):
            raise ValueError(f"A copied frame would overwrite its source: {path}")
        shutil.copyfile(original, path)
        if sha256(path) != frame["sha256_file"]:
            raise ValueError(f"Copied PNG hash mismatch or source changed: {original}")
        frame["preview_url"] = "frames/" + frame["filename"]
    durations = gif_durations(count, args.fps)
    overview_tiles = {}
    for direction in directions:
        frames = sequences[direction]["frames"]
        images = [thumbnail(frame, canvas, args.height, args.background) for frame in frames]
        sequences[direction]["gif"] = save_gif(images, target(output, f"gifs/{direction}.gif"), durations)
        del images
        overview_tiles[direction] = [thumbnail(frame, canvas, args.overview_height, args.background) for frame in frames]
        sheet(frames, canvas, target(output, f"contact_sheets/{direction}.jpg"),
              f"{LABELS[direction]} / {direction} / {count} frames")
        print(f"Prepared {direction}: {count} frames", flush=True)
    columns = min(4, len(directions))
    rows = math.ceil(len(directions) / columns)
    tile_w = overview_tiles[directions[0]][0].width
    cell_w, cell_h = tile_w + 12, args.overview_height + 31
    overview = []
    for position in range(count):
        image = Image.new("RGB", (columns * cell_w + 12, rows * cell_h + 14), "#f4f2ed")
        draw = ImageDraw.Draw(image)
        for number, direction in enumerate(directions):
            x, y = 6 + number % columns * cell_w, 6 + number // columns * cell_h
            image.paste(overview_tiles[direction][position], (x, y))
            draw.text((x, y + args.overview_height + 4), f"{LABELS[direction]}  {args.start_index + position:02d}", fill="#443b31", font=font(13))
        overview.append(image)
    audit["overview_gif"] = save_gif(overview, target(output, "overview.gif"), durations)
    positions = sorted(set(i * count // min(8, count) for i in range(min(8, count))))
    audit["contact_sheet_positions_zero_based"] = positions
    contact_h = 168
    contact_w = max(1, round(canvas[0] * contact_h / canvas[1]))
    contact = Image.new("RGB", (len(positions) * (contact_w + 8) + 100, len(directions) * (contact_h + 27) + 12), "#faf7f2")
    draw = ImageDraw.Draw(contact)
    for row, direction in enumerate(directions):
        y = 6 + row * (contact_h + 27)
        draw.text((5, y + 8), LABELS[direction], fill="#403a32", font=font(13))
        for column, position in enumerate(positions):
            x = 94 + column * (contact_w + 8)
            frame = sequences[direction]["frames"][position]
            contact.paste(thumbnail(frame, canvas, contact_h, "checker"), (x, y))
            draw.text((x, y + contact_h + 3), f"{frame['index']:02d}", fill="#403a32", font=font(12))
    contact.save(target(output, "contact_sheet.jpg"), quality=92, optimize=True)
    changed = [f["source_path"] for f in all_frames if sha256(Path(f["source_path"])) != f["sha256_file"]]
    audit["source_unchanged"] = not changed
    audit["changed_sources"] = changed
    data = json.dumps(audit, ensure_ascii=False, indent=2)
    target(output, "audit.json").write_text(data, encoding="utf-8")
    if changed:
        raise ValueError(f"Source files changed during packaging: {changed}")
    embedded = data.replace("&", "\\u0026").replace("<", "\\u003c").replace(">", "\\u003e")
    page = HTML.replace("__TITLE__", html.escape(args.title)).replace("__NOTE__", html.escape(args.note)).replace("__DATA__", embedded)
    target(output, "index.html").write_text(page, encoding="utf-8")
    print(json.dumps({"preview": str(output / "index.html"), "directions": len(directions),
                      "frames_each": count, "source_unchanged": True, "warnings": warnings}, ensure_ascii=False), flush=True)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, OSError) as error:
        raise SystemExit(f"Preview build failed: {error}")
