"""Collect completed local ComfyUI edits and build a comparison sheet."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import time
import urllib.request

from PIL import Image, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
LABELS = {"idle": "原始 / Idle", "smile": "微笑 / Smile", "happy": "开心 / Happy",
          "shy": "害羞 / Shy", "thinking": "思考 / Thinking", "surprised": "惊讶 / Surprised",
          "sad": "难过 / Sad", "sleepy": "困倦 / Sleepy", "wink": "眨单眼 / Wink",
          "starry": "星星眼 / Starry", "question": "好奇 / Curious"}


def preview(output):
    cell_w, cell_h = 320, 330
    sheet = Image.new("RGB", (1280, 1080), "#f6f1eb")
    draw = ImageDraw.Draw(sheet)
    font_path = "C:/Windows/Fonts/msyh.ttc"
    title_font = ImageFont.truetype(font_path, 26)
    label_font = ImageFont.truetype(font_path, 20)
    draw.text((24, 20), "AIFrients · 奶油针织表情候选", font=title_font, fill="#543d32")
    for i, (name, label) in enumerate(LABELS.items()):
        p = output / "sprites" / (name + ".png")
        x, y = (i % 4) * cell_w, 70 + (i // 4) * cell_h
        draw.rounded_rectangle((x + 10, y, x + 310, y + 316), radius=16, fill="white")
        if p.exists():
            im = Image.open(p).convert("RGBA").crop((320, 115, 704, 435))
            im.thumbnail((288, 256), Image.Resampling.LANCZOS)
            sheet.paste(im, (x + (320 - im.width) // 2, y + 10), im)
        draw.text((x + 20, y + 278), label, font=label_font, fill="#543d32")
    sheet.save(output / "expression_preview.jpg", quality=95)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--output", type=Path,
                        default=ROOT / "output/character-resources/cream_knit_comfyui_v1")
    parser.add_argument("--watch", action="store_true")
    args = parser.parse_args()
    manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
    args.output.mkdir(parents=True, exist_ok=True)
    while True:
        url = manifest["url"].rstrip("/")
        history = json.load(urllib.request.urlopen(url + "/history", timeout=30))
        args.manifest.with_name("history.json").write_text(
            json.dumps(history, indent=2), encoding="utf-8")
        completed = []
        failed = []
        for job in manifest["jobs"]:
            result = history.get(job["prompt_id"])
            if not result:
                continue
            if result["status"]["status_str"] != "success":
                failed.append({"name": job["name"], "status": result["status"]})
                continue
            completed.append(job["name"])
            target = args.output / "sprites" / (job["name"] + ".png")
            if target.exists():
                continue
            image = result["outputs"]["16"]["images"][0]
            source = ROOT / "build/comfyui-validation/output" / image["subfolder"] / image["filename"]
            subprocess.run([sys.executable, "-B", str(HERE / "assemble-expression.py"),
                            "--edited", str(source), "--output", str(target),
                            "--audit-dir", str(args.output / "audit")], check=True,
                           stdout=subprocess.DEVNULL)
            print("Collected:", job["name"], flush=True)
        report = {"completed": completed, "failed": failed,
                  "pending": len(manifest["jobs"]) - len(completed) - len(failed)}
        (args.output / "batch_status.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
        preview(args.output)
        if not args.watch or report["pending"] == 0:
            print(json.dumps(report), flush=True)
            if failed:
                raise SystemExit(1)
            return
        time.sleep(10)


if __name__ == "__main__":
    main()
