"""Inspect real PNG frames without changing, inventing or aligning their artwork.

Example:
  python preview_frames.py --input raw_frames --output preview --fps 24
  python preview_frames.py --input raw_frames --output loop_preview --indices 8,11,14,17,20,23,26,29

Indices are zero-based positions in the naturally sorted PNG filename list, NOT
the numbers printed in filenames. Omitting --indices previews the entire input
sequence. This tool does not declare any frames to be finished walking assets.
"""

from __future__ import annotations

import argparse
import hashlib
import html
import json
import math
from pathlib import Path
import re
import shutil
from urllib.parse import quote

from PIL import Image, ImageDraw, ImageFont


def natural_key(path: Path):
    return [int(part) if part.isdigit() else part.casefold()
            for part in re.split(r"(\d+)", path.name)]


def font(size: int):
    for candidate in ("C:/Windows/Fonts/msyh.ttc", "C:/Windows/Fonts/arial.ttf",
                      "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"):
        if Path(candidate).is_file():
            return ImageFont.truetype(candidate, size)
    return ImageFont.load_default()


def frame_info(path: Path, index: int) -> dict:
    with Image.open(path) as source:
        if source.format != "PNG":
            raise ValueError(f"Not a PNG image: {path}")
        if getattr(source, "n_frames", 1) != 1:
            raise ValueError(f"Animated PNG is not a single sequence frame: {path}")
        source.load()
        rgba = source.convert("RGBA")
        alpha = rgba.getchannel("A")
        histogram = alpha.histogram()
        pixel_hash = hashlib.sha256()
        pixel_hash.update(f"{rgba.width}x{rgba.height}:RGBA:".encode("ascii"))
        pixel_hash.update(rgba.tobytes())
        return {
            "source_index": index,
            "filename": path.name,
            "source_path": str(path.resolve()),
            "width": source.width,
            "height": source.height,
            "mode": source.mode,
            "has_alpha_channel_or_transparency": "A" in source.getbands() or "transparency" in source.info,
            "alpha_min": alpha.getextrema()[0],
            "alpha_max": alpha.getextrema()[1],
            "transparent_pixels": histogram[0],
            "partial_alpha_pixels": sum(histogram[1:255]),
            "opaque_pixels": histogram[255],
            "alpha_bbox": alpha.getbbox(),
            "sha256_file": hashlib.sha256(path.read_bytes()).hexdigest(),
            "sha256_rgba_pixels": pixel_hash.hexdigest(),
        }


def checker(size: tuple[int, int], square: int = 12) -> Image.Image:
    result = Image.new("RGB", size, "#f1ece6")
    draw = ImageDraw.Draw(result)
    for y in range(0, size[1], square):
        for x in range(0, size[0], square):
            if (x // square + y // square) % 2:
                draw.rectangle((x, y, x + square - 1, y + square - 1), fill="#d5ccc2")
    return result


def contact_sheet(selected: list[dict], output: Path, canvas: tuple[int, int]):
    columns = min(7, max(1, math.ceil(math.sqrt(len(selected)))))
    rows = math.ceil(len(selected) / columns)
    cell_w, cell_h = 180, 290
    result = Image.new("RGB", (max(900, columns * cell_w), 82 + rows * cell_h), "#fbf8f3")
    draw = ImageDraw.Draw(result)
    draw.text((14, 12), "REAL FRAME SEQUENCE / original canvas, no alignment", fill="#43372d", font=font(21))
    draw.text((14, 43), f"{len(selected)} selected frames | source index is zero-based | not a completed sprite pack", fill="#756455", font=font(15))
    scale = min(164 / canvas[0], 246 / canvas[1])
    preview_w, preview_h = max(1, round(canvas[0] * scale)), max(1, round(canvas[1] * scale))
    for position, item in enumerate(selected):
        x = (position % columns) * cell_w + 8
        y = 76 + (position // columns) * cell_h
        tile = checker((preview_w, preview_h))
        with Image.open(item["source_path"]) as source:
            rgba = source.convert("RGBA")
            scaled = rgba.resize((max(1, round(rgba.width * scale)),
                                  max(1, round(rgba.height * scale))), Image.Resampling.LANCZOS)
            tile.paste(scaled, (0, 0), scaled)
        result.paste(tile, (x, y))
        draw.text((x, y + 249), f"p{position:02d} / source {item['source_index']:03d}", font=font(15), fill="#43372d")
        label = item["filename"]
        if len(label) > 23:
            label = label[:20] + "..."
        draw.text((x, y + 269), label, font=font(11), fill="#756455")
    result.save(output / "contact_sheet.jpg", quality=88, optimize=True)


HTML_TEMPLATE = r'''<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>走路原始帧检查</title>
<style>
:root{font:15px/1.5 system-ui,"Microsoft YaHei",sans-serif;color:#392d24;background:#f7f3ed;color-scheme:light}
*{box-sizing:border-box}body{max-width:1420px;margin:auto;padding:22px}h1{font-size:25px;margin:0 0 8px}
p{margin:8px 0}.muted{color:#786a5e}.panel{background:#fffdf9;border:1px solid #dfd4c8;border-radius:14px;padding:16px;margin:16px 0}
.controls{display:flex;gap:10px;flex-wrap:wrap;align-items:end}label{display:grid;gap:4px;font-size:13px}
button,input,select{font:inherit;border:1px solid #c5b3a0;border-radius:7px;padding:7px;background:white;color:inherit}
button{cursor:pointer;background:#f0e4d7}button:disabled{opacity:.5;cursor:default}input[type=number]{width:86px}
.scrub{display:flex;align-items:center;gap:12px;margin-top:15px}.scrub input{flex:1;min-width:80px;padding:0}
.views{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:14px}.viewtitle{font-weight:600;margin-bottom:7px}
.stage{position:relative;width:100%;overflow:hidden;border:1px solid #c5b3a0;border-radius:8px}
.stage img{position:absolute;left:0;top:0;height:auto;max-width:none;display:block}.light{background:#fff8ef}.dark{background:#24232b}
.checker{background-color:#eee8df;background-image:linear-gradient(45deg,#cbbfb0 25%,transparent 25%),linear-gradient(-45deg,#cbbfb0 25%,transparent 25%),linear-gradient(45deg,transparent 75%,#cbbfb0 75%),linear-gradient(-45deg,transparent 75%,#cbbfb0 75%);background-size:32px 32px;background-position:0 0,0 16px,16px -16px,-16px 0}
.guide .stage:after{content:"";position:absolute;inset:0;pointer-events:none;background:linear-gradient(to right,transparent calc(50% - .5px),#e74d8b99 calc(50% - .5px),#e74d8b99 calc(50% + .5px),transparent calc(50% + .5px)),linear-gradient(to bottom,transparent calc(98% - .5px),#e74d8b99 calc(98% - .5px),#e74d8b99 calc(98% + .5px),transparent calc(98% + .5px))}
code{word-break:break-all}a{color:#795232}.status{font-variant-numeric:tabular-nums;min-height:45px}.warning{color:#9f4226}
table{width:100%;border-collapse:collapse;font-size:13px}th,td{text-align:left;padding:8px;border-bottom:1px solid #e7ded3}th{white-space:nowrap}
.tablewrap{overflow:auto}.hash{font-family:monospace}.selected-row{background:#f5e7d4}summary{cursor:pointer}
@media(max-width:760px){body{padding:12px}.views{gap:7px}.viewtitle{font-size:13px}.panel{padding:10px}}
</style></head><body>
<h1>走路原始帧检查</h1>
<p>逐帧查看实际图片，三个背景同步播放。保留整张原图的画布、位置和比例；没有自动居中、补帧或修动作。</p>
<p class="muted">__SUMMARY__</p>
<div class="panel">
 <div class="controls">
  <button id="play">播放</button><button id="prev">← 上一帧</button><button id="next">下一帧 →</button>
  <label>帧率 FPS<input id="fps" type="number" min="0.1" max="120" step="0.1"></label>
  <label>循环起点（预览序号）<input id="start" type="number" min="0" step="1"></label>
  <label>循环终点（含）<input id="end" type="number" min="0" step="1"></label>
  <label>帧步长<input id="step" type="number" min="1" step="1" value="1"></label>
  <button id="apply">查看循环段</button><button id="reset">重置为全部所选帧</button>
  <label><span>画布参考线</span><input id="guides" type="checkbox"></label>
 </div>
 <div class="scrub"><span>循环内位置</span><input id="scrub" type="range" min="0" value="0" step="1"><span id="loopPosition"></span></div>
 <p id="status" class="status" aria-live="polite"></p><p id="rangeInfo" class="muted"></p><p id="loading" class="muted"></p>
 <p class="muted">预览序号 p 从 0 开始；source 是按自然文件名排序的原始目录索引。空格播放/暂停，左右键单帧查看。循环段只改变查看顺序，不导出或命名正式步态帧。</p>
</div>
<div id="views" class="views">
 <div><div class="viewtitle">浅色背景</div><div class="stage light"><img alt="浅色背景上的当前原始帧"></div></div>
 <div><div class="viewtitle">深色背景</div><div class="stage dark"><img alt="深色背景上的当前原始帧"></div></div>
 <div><div class="viewtitle">棋盘背景 / 透明边缘</div><div class="stage checker"><img alt="棋盘背景上的当前原始帧"></div></div>
</div>
<div class="panel"><p>如果源帧为 RGB 或 alpha 全为 255，三个背景会被源图遮住；预览不会假装它已透明。</p>
<p><a href="contact_sheet.jpg">打开带索引联系表</a> · <a href="manifest.json">下载尺寸、alpha 与完整 SHA-256 清单</a></p>
<details><summary>所选原始帧清单与重复图检测</summary><div class="tablewrap"><table><thead><tr><th>预览 / source</th><th>原图</th><th>尺寸 / 模式</th><th>Alpha 范围</th><th>透明 / 半透明像素</th><th>RGBA 像素 SHA-256（前 12 位）</th></tr></thead><tbody>__ROWS__</tbody></table></div></details>
</div>
<script id="preview-data" type="application/json">__DATA__</script>
<script>
'use strict';
const data=JSON.parse(document.getElementById('preview-data').textContent), frames=data.selected_frames;
const el=id=>document.getElementById(id), images=[...document.querySelectorAll('.stage img')];
const canvasW=data.preview_canvas.width, canvasH=data.preview_canvas.height;
document.querySelectorAll('.stage').forEach(s=>s.style.aspectRatio=`${canvasW}/${canvasH}`);
el('fps').value=data.fps;el('start').value=0;el('end').value=frames.length-1;
['start','end'].forEach(id=>el(id).max=frames.length-1);el('step').max=frames.length;
let sequence=frames.map((_,i)=>i), cursor=0, playing=false, last=0, loaded=0;
const failed=[];
function setPlaying(value){playing=value&&sequence.length>1;last=performance.now();el('play').textContent=playing?'暂停':'播放';}
function show(){
 const position=sequence[cursor], f=frames[position];
 images.forEach(img=>{img.style.width=`${f.width/canvasW*100}%`;img.src=f.preview_url;});
 el('scrub').value=cursor;el('loopPosition').textContent=`${cursor+1} / ${sequence.length}`;
 el('status').textContent=`p${position} / source ${f.source_index} · ${f.filename} · ${f.width}×${f.height} ${f.mode} · alpha ${f.alpha_min}–${f.alpha_max}`;
 document.querySelectorAll('tbody tr').forEach(row=>row.classList.toggle('selected-row',Number(row.dataset.position)===position));
}
function rangeStatus(){
 const fps=Number(el('fps').value);
 el('rangeInfo').textContent=`当前循环 source 索引：${sequence.map(i=>frames[i].source_index).join(', ')} · ${sequence.length} 帧 / ${fps} FPS = ${(sequence.length/fps).toFixed(3)} 秒。`;
}
function applyRange(){
 const start=Number(el('start').value), end=Number(el('end').value), step=Number(el('step').value), fps=Number(el('fps').value);
 if(!Number.isInteger(start)||!Number.isInteger(end)||!Number.isInteger(step)||start<0||end>=frames.length||end<start||step<1||!Number.isFinite(fps)||fps<0.1||fps>120){el('rangeInfo').textContent='范围无效：起点/终点须在所选帧内，终点不小于起点，步长为正整数，FPS 为 0.1–120。';return;}
 setPlaying(false);sequence=[];for(let i=start;i<=end;i+=step)sequence.push(i);cursor=0;
 el('scrub').max=sequence.length-1;el('play').disabled=sequence.length<2;rangeStatus();show();
}
el('play').onclick=()=>setPlaying(!playing);
function move(delta){setPlaying(false);cursor=(cursor+delta+sequence.length)%sequence.length;show();}
el('prev').onclick=()=>move(-1);el('next').onclick=()=>move(1);
el('scrub').oninput=()=>{setPlaying(false);cursor=Number(el('scrub').value);show();};
el('apply').onclick=applyRange;
el('reset').onclick=()=>{el('start').value=0;el('end').value=frames.length-1;el('step').value=1;applyRange();};
el('fps').onchange=()=>{const value=Number(el('fps').value);if(!Number.isFinite(value)||value<0.1||value>120){el('fps').value=data.fps;}last=performance.now();rangeStatus();};
el('guides').onchange=()=>el('views').classList.toggle('guide',el('guides').checked);
document.addEventListener('keydown',event=>{if(['INPUT','BUTTON','SELECT','TEXTAREA'].includes(event.target.tagName))return;if(event.code==='Space'){event.preventDefault();setPlaying(!playing);}if(event.code==='ArrowLeft'){event.preventDefault();move(-1);}if(event.code==='ArrowRight'){event.preventDefault();move(1);}});
document.addEventListener('visibilitychange',()=>{if(document.hidden)setPlaying(false);});
function tick(now){if(playing){const interval=1000/Number(el('fps').value), advance=Math.floor((now-last)/interval);if(advance>0){cursor=(cursor+advance)%sequence.length;last+=advance*interval;show();}}requestAnimationFrame(tick);}
function loadStatus(){el('loading').textContent=`原图加载 ${loaded}/${frames.length}`+(failed.length?`；无法加载：${failed.join(', ')}`:'');el('loading').classList.toggle('warning',failed.length>0);}
const preloaded=frames.map(f=>{const img=new Image();img.onload=()=>{loaded++;loadStatus();};img.onerror=()=>{failed.push(f.filename);loadStatus();};img.src=f.preview_url;return img;});
applyRange();loadStatus();requestAnimationFrame(tick);
</script></body></html>'''


def write_html(manifest: dict, output: Path):
    selected = manifest["selected_frames"]
    rows = []
    for position, item in enumerate(selected):
        rows.append(
            f'<tr data-position="{position}"><td>p{position} / {item["source_index"]}</td>'
            f'<td><a href="{html.escape(item["preview_url"], quote=True)}">{html.escape(item["filename"])}</a></td>'
            f'<td>{item["width"]}×{item["height"]} / {html.escape(item["mode"])}</td>'
            f'<td>{item["alpha_min"]}–{item["alpha_max"]}</td>'
            f'<td>{item["transparent_pixels"]} / {item["partial_alpha_pixels"]}</td>'
            f'<td class="hash">{item["sha256_rgba_pixels"][:12]}</td></tr>')
    selection = "显式候选索引" if manifest["selection_is_explicit"] else "全部原始帧"
    summary = (f'{len(manifest["all_source_frames"])} 张源 PNG；预览 {len(selected)} 张（{selection}）；'
               f'所选帧中 {manifest["selected_unique_pixel_hashes"]} 张具有不同 RGBA 像素。'
               f'输入：{manifest["input_directory"]}')
    if not manifest["uniform_source_dimensions"]:
        summary += " 注意：源图片尺寸不一致，预览以最大画布为边界，所有帧仍从原点绘制。"
    data = json.dumps(manifest, ensure_ascii=False).replace("&", "\\u0026").replace("<", "\\u003c").replace(">", "\\u003e")
    page = HTML_TEMPLATE.replace("__SUMMARY__", html.escape(summary)).replace("__ROWS__", "".join(rows)).replace("__DATA__", data)
    (output / "index.html").write_text(page, encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--input", type=Path, required=True, help="Directory of actual single-frame PNGs; natural filename order, non-recursive")
    parser.add_argument("--output", type=Path, required=True, help="Separate preview output directory")
    parser.add_argument("--fps", type=float, default=24, help="Initial preview FPS, 0.1–120 (default: 24)")
    parser.add_argument("--indices", help="Explicit comma-separated zero-based source indices in the desired order; default is every source frame")
    args = parser.parse_args()
    source_dir = args.input.resolve()
    output = args.output.resolve()
    if not source_dir.is_dir():
        parser.error(f"Input directory does not exist: {source_dir}")
    if not math.isfinite(args.fps) or not 0.1 <= args.fps <= 120:
        parser.error("--fps must be between 0.1 and 120")
    if output == source_dir or (output / "frames").resolve() == source_dir:
        parser.error("The output and its frames directory must be separate from the source directory")
    paths = sorted((p for p in source_dir.iterdir() if p.is_file() and p.suffix.casefold() == ".png"), key=natural_key)
    if not paths:
        parser.error(f"No PNG frames in {source_dir}")
    indices = list(range(len(paths)))
    if args.indices is not None:
        try:
            indices = [int(value.strip()) for value in args.indices.split(",")]
        except ValueError:
            parser.error("--indices must be comma-separated integer positions, for example 0,3,6,9")
        if not indices or any(index < 0 or index >= len(paths) for index in indices):
            parser.error(f"--indices must be between 0 and {len(paths)-1}")
        if len(indices) != len(set(indices)):
            parser.error("--indices contains a repeated frame index; select each real frame once and use playback looping")
    try:
        records = [frame_info(path, index) for index, path in enumerate(paths)]
    except (OSError, ValueError) as error:
        parser.error(str(error))
    copies = output / "frames"
    copies.mkdir(parents=True, exist_ok=True)
    selected = []
    for index in indices:
        record = dict(records[index])
        filename = f"{index:04d}_{paths[index].name}"
        target = copies / filename
        if target.resolve() == paths[index].resolve():
            parser.error("Refusing to overwrite an original source frame")
        shutil.copyfile(paths[index], target)
        if hashlib.sha256(target.read_bytes()).hexdigest() != record["sha256_file"]:
            raise OSError(f"Copied frame differs from original: {target}")
        record["preview_url"] = "frames/" + quote(filename, safe="")
        selected.append(record)
    canvas = max(item["width"] for item in selected), max(item["height"] for item in selected)
    duplicates = {}
    for item in records:
        duplicates.setdefault(item["sha256_rgba_pixels"], []).append(item["source_index"])
    manifest = {
        "schema_version": 1,
        "purpose": "Inspection of real source frames, not a finished walking sprite pack",
        "input_directory": str(source_dir),
        "source_order": "natural filename sort, non-recursive, zero-based indices",
        "fps": args.fps,
        "selection_is_explicit": args.indices is not None,
        "selected_source_indices": indices,
        "source_files_modified": False,
        "automatic_alignment": False,
        "preview_canvas": {"width": canvas[0], "height": canvas[1], "origin": "top-left"},
        "uniform_source_dimensions": len({(item["width"], item["height"]) for item in records}) == 1,
        "source_unique_file_hashes": len({item["sha256_file"] for item in records}),
        "source_unique_pixel_hashes": len(duplicates),
        "selected_unique_pixel_hashes": len({item["sha256_rgba_pixels"] for item in selected}),
        "duplicate_source_pixel_groups": [group for group in duplicates.values() if len(group) > 1],
        "all_source_frames": records,
        "selected_frames": selected,
    }
    (output / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    contact_sheet(selected, output, canvas)
    write_html(manifest, output)
    print(json.dumps({"preview": str(output / "index.html"), "contact_sheet": str(output / "contact_sheet.jpg"),
                      "source_count": len(paths), "selected_count": len(selected),
                      "unique_selected_pixels": manifest["selected_unique_pixel_hashes"]}, ensure_ascii=False))


if __name__ == "__main__":
    main()
