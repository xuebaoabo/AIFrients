"""Show all 17 expression sprites at 192x288 on white and dark backgrounds.

Only writes desktop-white.png and desktop-dark.png beside each batch's manifest.
Source sprite files are read without alteration.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def load_sprite(path):
    with Image.open(path) as image:
        if image.format != "PNG" or image.mode != "RGBA" or image.size != (1024, 1536):
            raise ValueError(f"Expected a 1024x1536 RGBA sprite: {path}")
        return image.copy()


def preview(batch):
    batch = batch.resolve()
    if not batch.is_relative_to((ROOT / "output/character-resources").resolve()):
        raise ValueError("Expected a candidate batch within output/character-resources")
    jobs = read_json(batch / "jobs.json")
    catalog = read_json(ROOT / "docs/comfyui-expressions-v2/catalog.json")
    reference = batch / "references/source.png"
    if hashlib.sha256(reference.read_bytes()).hexdigest() != jobs["source_sha256"]:
        raise ValueError("Batch reference hash changed")
    entries = [("idle", "原始待机", load_sprite(reference))]
    entries.extend((name, entry["label"], load_sprite(batch / "sprites" / f"{name}.png"))
                   for name, entry in catalog.items())
    font = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 20)
    small = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 15)
    for background, foreground, suffix in (("#ffffff", "#352c26", "white"), ("#202936", "#f2e9dc", "dark")):
        board = Image.new("RGB", (1440, 1085), background)
        draw = ImageDraw.Draw(board)
        title = jobs["profile"]["label"] + " · 192×288 实际小尺寸 · " + suffix
        draw.text((14, 12), title, font=font, fill=foreground)
        for index, (name, label, sprite) in enumerate(entries):
            thumbnail = sprite.resize((192, 288), Image.Resampling.LANCZOS)
            x, y = index % 6 * 240 + 24, index // 6 * 345 + 50
            board.paste(thumbnail, (x, y), thumbnail)
            draw.text((x, y + 288), label, font=font, fill=foreground)
            draw.text((x, y + 315), name, font=small, fill=foreground)
        destination = batch / f"desktop-{suffix}.png"
        board.save(destination)
        print(destination, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--batch", nargs="+", type=Path, required=True)
    args = parser.parse_args()
    for batch in args.batch:
        preview(batch)


if __name__ == "__main__":
    main()
