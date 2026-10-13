"""Validate and install Xiaomian's approved static chibi expression pack.

The default command is a read-only check. ``--install`` copies original PNG bytes
and creates a manifest and a self-contained HTML preview. Existing different
files are never overwritten. Pillow is used only to measure the source images.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import math
from pathlib import Path
from urllib.parse import quote

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
PACK = "cream_knit_chibi_pixel_v1"
APPROVED_MASTER = "output/character-resources/xiaomian_cream_pixel_chibi_v1/xiaomian-cream-pixel-chibi-v1.png"
APPROVED_HASH = "2203649278148ee65ff0baca4eb00f9634d0223b848893a0ae5929af46b43ba5"
EXPRESSIONS = ("idle", "smile", "happy", "shy", "thinking", "surprised",
               "sad", "sleepy", "wink", "starry", "curious")
LABELS = dict(zip(EXPRESSIONS, ("日常", "微笑", "开心", "害羞", "思考", "惊讶",
                              "难过", "困倦", "眨眼", "星星眼", "好奇")))


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def safe_path(directory: Path, relative: str, *, must_exist: bool = True) -> Path:
    if not isinstance(relative, str) or not relative or Path(relative).is_absolute() or Path(relative).drive:
        raise ValueError(f"Expected a relative path: {relative!r}")
    if ".." in Path(relative).parts:
        raise ValueError(f"Parent traversal is not allowed: {relative}")
    path = (directory / relative).resolve()
    if not path.is_relative_to(directory.resolve()):
        raise ValueError(f"Path leaves its allowed directory: {relative}")
    if must_exist and (not path.is_file() or path.stat().st_size == 0):
        raise ValueError(f"Missing or empty source: {relative}")
    return path


def image_info(path: Path) -> dict:
    content = path.read_bytes()
    with Image.open(io.BytesIO(content)) as image:
        image.load()
        if image.format != "PNG" or image.mode != "RGBA":
            raise ValueError(f"Expected an original RGBA PNG: {path}")
        width, height = image.size
        alpha = image.getchannel("A")
        low, high = alpha.getextrema()
        if low != 0 or high < 240:
            raise ValueError(f"Expected transparent background and solid character: {path}")
        # A threshold ignores faint alpha fringes. This mask is only measured;
        # it is never saved, and the source PNG is never transformed.
        bounds = alpha.point(lambda value: 255 if value >= 32 else 0).getbbox()
        if (not bounds or bounds[0] <= 0 or bounds[1] <= 0
                or bounds[2] >= width or bounds[3] >= height):
            raise ValueError(f"Character must be complete with transparent margins: {path}")
        histogram = alpha.histogram()
        if sum(histogram[32:]) < width * height * 0.05:
            raise ValueError(f"Visible character is too small: {path}")
        return {"size": [width, height], "alpha_extrema": [low, high],
                "transparent_pixels": histogram[0], "visible_pixels": sum(histogram[32:]),
                "visible_bounds": list(bounds), "nonzero_alpha_bounds": list(alpha.getbbox()),
                "visible_bounds_alpha_threshold": 32,
                "foot_baseline_y": bounds[3], "visible_center_x": (bounds[0] + bounds[2]) / 2,
                "sha256": hashlib.sha256(content).hexdigest(), "byte_count": len(content),
                "pixel_sha256": hashlib.sha256(image.tobytes()).hexdigest()}


def geometry(selection: dict, master: dict) -> None:
    canvas = selection.get("canvas")
    if canvas != master["size"]:
        raise ValueError("Selection canvas must match the approved master canvas")
    anchor, head = selection.get("anchor"), selection.get("head_region")
    if (not isinstance(anchor, list) or len(anchor) != 2
            or not all(type(value) in (int, float) and math.isfinite(value) for value in anchor)
            or not 0 < anchor[0] < canvas[0] or not 0 < anchor[1] < canvas[1]):
        raise ValueError("Expected an anchor within the approved canvas")
    if (not isinstance(head, list) or len(head) != 4
            or not all(type(value) in (int, float) and math.isfinite(value) for value in head)
            or not 0 <= head[0] < head[2] <= canvas[0]
            or not 0 <= head[1] < head[3] <= canvas[1]):
        raise ValueError("Expected head_region [left, top, right, bottom] within the approved canvas")


def compare_geometry(record: dict, master: dict) -> list[str]:
    width, height = record["size"]
    master_width, master_height = master["size"]
    canvas_scale = [width / master_width, height / master_height]
    if any(not 0.70 <= scale <= 1.35 for scale in canvas_scale):
        raise ValueError(f"Obvious canvas size drift: {record['id']} {record['size']}")
    if abs(canvas_scale[0] / canvas_scale[1] - 1) > 0.10:
        raise ValueError(f"Canvas aspect ratio drift exceeds 10%: {record['id']} {record['size']}")
    normalized = [record["visible_bounds"][index] / canvas_scale[index % 2] for index in range(4)]
    original = master["visible_bounds"]
    width_ratio = (normalized[2] - normalized[0]) / (original[2] - original[0])
    height_ratio = (normalized[3] - normalized[1]) / (original[3] - original[1])
    center_delta = (normalized[0] + normalized[2] - original[0] - original[2]) / 2
    foot_delta = normalized[3] - original[3]
    if (abs(width_ratio - 1) > 0.20 or abs(height_ratio - 1) > 0.12
            or abs(center_delta) > master_width * 0.05 or abs(foot_delta) > master_height * 0.05):
        raise ValueError(f"Obvious character size/placement drift: {record['id']} normalized bounds={normalized}")
    record["geometry_comparison"] = {
        "canvas_scale_to_master": canvas_scale,
        "visible_bounds_on_master_canvas": [round(value, 3) for value in normalized],
        "visible_width_ratio_to_master": round(width_ratio, 6),
        "visible_height_ratio_to_master": round(height_ratio, 6),
        "center_x_delta_on_master_canvas": round(center_delta, 3),
        "foot_baseline_delta_on_master_canvas": round(foot_delta, 3),
    }
    warnings = []
    if record["size"] != master["size"]:
        warnings.append(f"{record['id']}: canvas {width}x{height} differs from approved master {master_width}x{master_height}")
    if abs(foot_delta) > 2 or abs(center_delta) > 2 or abs(height_ratio - 1) > 0.01:
        warnings.append(f"{record['id']}: normalized foot delta={foot_delta:.2f}px, center delta={center_delta:.2f}px, height ratio={height_ratio:.4f}")
    return warnings


def validate_selection() -> tuple[dict, list[tuple[Path, str]]]:
    source = safe_path(ROOT, f"output/character-resources/{PACK}", must_exist=False)
    selection_path = safe_path(source, "selection.json")
    selection = json.loads(selection_path.read_text(encoding="utf-8-sig"))
    if selection.get("appearance_id") != PACK:
        raise ValueError("Selection appearance does not match the static chibi pack")
    if selection.get("ready_for_packaging") is not True:
        raise ValueError("Art selection is still under review; ready_for_packaging must be true")
    if set(selection.get("expressions", {})) != set(EXPRESSIONS):
        raise ValueError("The static pack requires exactly 11 authored expressions")
    if selection.get("walks") or selection.get("directions") or selection.get("animations"):
        raise ValueError("This pack contains static expressions only; action expansion is separate")
    approved = selection.get("approved_master", {})
    if approved.get("source") != APPROVED_MASTER or approved.get("sha256") != APPROVED_HASH:
        raise ValueError("Selection must reference the exact user-approved master")
    master_path = safe_path(ROOT, APPROVED_MASTER)
    master = image_info(master_path)
    if master["sha256"] != APPROVED_HASH:
        raise ValueError("User-approved master bytes changed")
    geometry(selection, master)
    records, copies, warnings = [], [], []
    for name in EXPRESSIONS:
        entry = selection["expressions"][name]
        image = safe_path(source, entry["source"])
        prompt = safe_path(source, entry["prompt"])
        if not prompt.read_text(encoding="utf-8-sig").strip():
            raise ValueError(f"Empty prompt/provenance: {name}")
        record = image_info(image)
        if record["size"] != master["size"]:
            raise ValueError(f"Expression canvas must match the {master['size']} runtime canvas: {name} has {record['size']}")
        record.update({"id": name, "kind": "expressions", "file": f"{name}.png",
                       "source": image.relative_to(ROOT.resolve()).as_posix(),
                       "prompt": prompt.relative_to(ROOT.resolve()).as_posix(),
                       "prompt_sha256": digest(prompt)})
        if name == "idle" and record["sha256"] != APPROVED_HASH:
            raise ValueError("Idle must preserve the approved master PNG byte for byte")
        warnings.extend(compare_geometry(record, master))
        records.append(record)
        copies.append((image, record["file"]))
    if len({record["sha256"] for record in records}) != len(EXPRESSIONS):
        raise ValueError("Distinct expressions must not reuse identical PNG bytes")
    if len({(tuple(record["size"]), record["pixel_sha256"]) for record in records}) != len(EXPRESSIONS):
        raise ValueError("Distinct expressions must not reuse identical decoded PNG pixels")
    manifest = {"schema_version": 3, "appearance_id": PACK, "theme": "cream_knit",
                "style": "detailed_pixel_chibi", "generation": "built-in image_gen",
                "status": "static_expressions_complete", "approved_master": approved,
                "canvas": selection["canvas"], "anchor": selection["anchor"],
                "head_region": selection["head_region"],
                "calibration_idle_sha256": master["sha256"],
                "selection_sha256": digest(selection_path),
                "authored_expressions": list(EXPRESSIONS), "directions": [],
                "animation_frames": 0, "assets": records, "geometry_warnings": warnings,
                "pixel_processing": "Original PNG bytes; no cropping, resampling, recoloring or generated intermediate frames"}
    return manifest, copies


def render_preview(manifest: dict) -> str:
    # Paths are relative to source-root/preview/index.html, so file:// also works.
    data = {"assets": [{"id": record["id"], "label": LABELS[record["id"]],
                        "url": quote("../../../../assets/characters/xiaomian/" + PACK + "/" + record["file"], safe="/"),
                        "size": record["size"]} for record in manifest["assets"]],
            "canvas": manifest["canvas"]}
    serialized = json.dumps(data, ensure_ascii=False).replace("<", "\\u003c")
    return """<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>小棉 · 奶油针织 Q 版</title><style>
:root{font-family:system-ui,"Microsoft YaHei",sans-serif;color:#654d43;background:#fbf7f1}
*{box-sizing:border-box}body{margin:0}main{max-width:1240px;margin:auto;padding:32px 24px 48px}
h1{font-size:28px;margin:5px 0 10px}p{line-height:1.65}.eyebrow{font-size:12px;letter-spacing:.18em;color:#a7826d}
.intro{margin-bottom:28px}.intro p{margin:0;color:#907668}.workspace{display:grid;grid-template-columns:minmax(250px,1fr) 1.1fr;gap:26px}
.panel{border:1px solid #e6d9cc;border-radius:22px;background:#fffdf8;padding:20px;min-width:0}
.stage{display:grid;place-items:center;min-height:440px;height:60vh;max-height:670px;border-radius:15px;overflow:hidden}
.checker{background-color:#fff;background-image:linear-gradient(45deg,#eee7df 25%,transparent 25%),linear-gradient(-45deg,#eee7df 25%,transparent 25%),linear-gradient(45deg,transparent 75%,#eee7df 75%),linear-gradient(-45deg,transparent 75%,#eee7df 75%);background-size:24px 24px;background-position:0 0,0 12px,12px -12px,-12px 0}
.cream{background:#f6eadb}.dark{background:#38302e}.green{background:#dce5db}
.stage img{display:block;width:100%;height:100%;max-height:100%;object-fit:contain;image-rendering:pixelated}
.caption{display:flex;align-items:center;justify-content:space-between;gap:10px;padding-top:18px}.caption strong{font-size:20px}
a{color:#886754;text-underline-offset:4px}.toolbar{display:flex;flex-wrap:wrap;align-items:center;gap:8px;margin:18px 0 0;font-size:13px}
button{font:inherit;color:inherit;cursor:pointer;border:1px solid #d9c7b7;background:#fffdfa;border-radius:9px;padding:8px 12px}
button:focus-visible,a:focus-visible{outline:3px solid #be8968;outline-offset:3px}button[aria-pressed=true]{border-color:#a77a5b;background:#f3e5d4;box-shadow:0 0 0 1px #a77a5b}
.grid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:12px}.choice{padding:7px 5px 11px}.choice img{display:block;width:100%;height:138px;object-fit:contain;image-rendering:pixelated}.choice span{font-size:13px}.note{font-size:13px;color:#947b6b;margin:16px 0 0}
@media(max-width:760px){main{padding:22px 14px}.workspace{grid-template-columns:1fr}.stage{min-height:340px;height:52vh}.grid{grid-template-columns:repeat(4,minmax(0,1fr))}.choice img{height:110px}}@media(max-width:420px){.grid{grid-template-columns:repeat(3,minmax(0,1fr))}}
</style></head><body><main><header class="intro"><div class="eyebrow">XIAO MIAN · CHIBI PIXEL</div>
<h1>小棉 · 奶油针织 Q 版</h1><p>栗棕卷发、奶油针织裙与云朵小包。11 种静态表情，陪你度过软乎乎的日常。</p></header>
<div class="workspace"><section class="panel" aria-label="角色预览"><div id="stage" class="stage checker"><img id="hero" alt="小棉日常表情"></div>
<div class="caption"><strong id="current">日常</strong><a id="original" href="#" target="_blank" rel="noopener">查看透明原图</a></div>
<div class="toolbar" role="group" aria-label="预览背景"><span>背景</span><button data-bg="checker" aria-pressed="true">透明格</button><button data-bg="cream" aria-pressed="false">奶油</button><button data-bg="dark" aria-pressed="false">深色</button><button data-bg="green" aria-pressed="false">浅绿</button></div>
<p class="note">已采纳的日常形象作为基准；动作将在下一阶段扩展。</p></section>
<section class="panel" aria-label="选择表情"><div id="expressions" class="grid"></div><p class="note" id="status" aria-live="polite">点击小棉，切换表情。</p></section></div></main>
<script type="application/json" id="pack-data">""" + serialized + """</script><script>
const data=JSON.parse(document.getElementById('pack-data').textContent);
const hero=document.getElementById('hero'),original=document.getElementById('original'),current=document.getElementById('current');
function select(asset){hero.src=asset.url;hero.alt=`小棉${asset.label}表情`;current.textContent=asset.label;original.href=asset.url;document.querySelectorAll('.choice').forEach(button=>button.setAttribute('aria-pressed',String(button.dataset.id===asset.id)));document.getElementById('status').textContent=`已选择：${asset.label}`;}
for(const asset of data.assets){const button=document.createElement('button');button.className='choice';button.dataset.id=asset.id;button.setAttribute('aria-pressed','false');button.setAttribute('aria-label',asset.label);const img=document.createElement('img');img.src=asset.url;img.alt='';img.loading='lazy';const label=document.createElement('span');label.textContent=asset.label;button.append(img,label);button.addEventListener('click',()=>select(asset));document.getElementById('expressions').append(button);}
document.querySelectorAll('[data-bg]').forEach(button=>button.addEventListener('click',()=>{document.getElementById('stage').className='stage '+button.dataset.bg;document.querySelectorAll('[data-bg]').forEach(item=>item.setAttribute('aria-pressed',String(item===button)));}));
hero.addEventListener('error',()=>{document.getElementById('status').textContent='原图加载失败，请检查资源文件是否完整。';});select(data.assets[0]);
</script></body></html>
"""


def checked_write(path: Path, content: bytes) -> None:
    if not content:
        raise ValueError(f"Refusing to write empty output: {path}")
    if path.exists():
        if not path.is_file() or path.read_bytes() != content:
            raise ValueError(f"Refusing to replace an existing, different file: {path}")
        return
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("xb") as handle:
        handle.write(content)
    if path.read_bytes() != content:
        raise ValueError(f"Output verification failed: {path}")


def install(manifest: dict, copies: list[tuple[Path, str]]) -> Path:
    target = safe_path(ROOT, f"assets/characters/xiaomian/{PACK}", must_exist=False)
    preview = safe_path(ROOT, f"output/character-resources/{PACK}/preview/index.html", must_exist=False)
    outputs = [(safe_path(target, "manifest.json", must_exist=False),
                (json.dumps(manifest, ensure_ascii=False, indent=2) + "\n").encode("utf-8")),
               (preview, render_preview(manifest).encode("utf-8"))]
    expected = {record["file"]: record["sha256"] for record in manifest["assets"]}
    # Read the validated PNGs once, then preflight every output before any writes.
    for source, relative in copies:
        content = source.read_bytes()
        if hashlib.sha256(content).hexdigest() != expected[relative]:
            raise ValueError(f"Selected source changed after validation: {source}")
        outputs.append((safe_path(target, relative, must_exist=False), content))
    for path, content in outputs:
        if path.exists() and (not path.is_file() or path.read_bytes() != content):
            raise ValueError(f"Refusing to replace an existing, different file: {path}")
        for parent in path.parents:
            if parent.exists() and not parent.is_dir():
                raise ValueError(f"Output parent is not a directory: {parent}")
            if parent == ROOT.resolve():
                break
    # Write images first; metadata exists only once all asset copies succeed.
    for path, content in outputs[2:] + outputs[:2]:
        checked_write(path, content)
    return preview


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", action="store_true", help="Copy original PNGs and write manifest/HTML preview")
    parser.add_argument("--inspect", metavar="REPO_RELATIVE_PNG", help="Measure one PNG without validating or installing a pack")
    args = parser.parse_args()
    if args.inspect:
        if args.install:
            parser.error("--inspect and --install cannot be combined")
        print(json.dumps(image_info(safe_path(ROOT, args.inspect)), ensure_ascii=False, indent=2))
        return
    manifest, copies = validate_selection()
    preview = install(manifest, copies) if args.install else None
    report = {"pack": PACK, "installed": args.install, "expressions": len(EXPRESSIONS),
              "animation_frames": 0, "geometry_warnings": manifest["geometry_warnings"],
              "images": [{key: record[key] for key in ("id", "size", "visible_bounds", "foot_baseline_y", "geometry_comparison")}
                         for record in manifest["assets"]]}
    if preview:
        report["preview"] = str(preview)
    print(json.dumps(report, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
