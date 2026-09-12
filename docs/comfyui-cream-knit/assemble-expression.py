"""Paste a reviewed ComfyUI face edit onto the original sprite; retain its alpha.

Usage: python assemble-expression.py --edited PATH --output PATH
The source/crop/mask are specific to the current cream_knit_v1/idle.png.
Review every result before using it in the application.
"""
import argparse
import hashlib
import json
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--edited", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--audit-dir", type=Path, help="Folder for mask and validation report.")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[2]
    protected = (root / "assets/characters").resolve()
    audit_dir = args.audit_dir or args.output.parent
    if args.output.resolve().is_relative_to(protected) or audit_dir.resolve().is_relative_to(protected):
        raise ValueError("Write review candidates outside assets/characters; original assets are protected.")
    source = root / "assets/characters/xiaomian/character_pack_v03/cream_knit_v1/idle.png"
    source_hash = hashlib.sha256(source.read_bytes()).hexdigest()
    original = Image.open(source).convert("RGBA")
    if original.size != (1024, 1536):
        raise ValueError("The mask requires the original 1024x1536 cream-knit sprite.")
    edited = Image.open(args.edited).convert("RGB")
    if edited.width != edited.height:
        raise ValueError("Expected a square face edit for crop (256, 0, 768, 512).")
    patch = edited.resize((512, 512), Image.Resampling.LANCZOS)

    # Feature masks are in original sprite coordinates; preserve the hairline,
    # silhouette and neckline. A short feather avoids a rectangular patch edge.
    mask = Image.new("L", original.size, 0)
    draw = ImageDraw.Draw(mask)
    draw.polygon([(405, 236), (418, 216), (450, 211), (475, 226),
                  (482, 249), (466, 273), (437, 278), (414, 263)], fill=255)
    draw.polygon([(521, 223), (540, 203), (574, 197), (603, 210),
                  (609, 232), (592, 257), (560, 266), (534, 251)], fill=255)
    draw.ellipse((477, 287, 546, 323), fill=255)
    mask = mask.filter(ImageFilter.GaussianBlur(5))
    layer = original.convert("RGB")
    layer.paste(patch, (256, 0))
    combined = Image.composite(layer, original.convert("RGB"), mask)
    combined.putalpha(original.getchannel("A"))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    combined.save(args.output)

    before = original.tobytes()
    after = combined.tobytes()
    mask_bytes = mask.tobytes()
    unchanged_outside = all(before[i * 4:i * 4 + 4] == after[i * 4:i * 4 + 4]
                            for i, value in enumerate(mask_bytes) if value == 0)
    alpha_identical = original.getchannel("A").tobytes() == combined.getchannel("A").tobytes()
    report = {
        "source": str(source), "edited": str(args.edited.resolve()),
        "output": str(args.output.resolve()), "size": list(combined.size),
        "source_sha256": source_hash,
        "alpha_identical": alpha_identical,
        "pixels_outside_feature_mask_identical": unchanged_outside,
        "mask_bbox": mask.getbbox(), "crop": [256, 0, 768, 512],
        "visual_review_required": True,
    }
    audit_dir.mkdir(parents=True, exist_ok=True)
    (audit_dir / (args.output.stem + ".validation.json")).write_text(
        json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")
    mask.save(audit_dir / (args.output.stem + "_mask.png"))
    print(json.dumps(report, indent=2, ensure_ascii=False))
    if not alpha_identical or not unchanged_outside:
        raise RuntimeError("The composite changed protected pixels.")


if __name__ == "__main__":
    main()
