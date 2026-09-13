"""Remove an explicitly generated green key backdrop; never synthesize walk frames.

Preserves originals and canvas placement. Dimensions or missing phases are not
silently repaired. Alpha/edge processing is technical cleanup, not gait approval.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from PIL import Image


def extend_edge_colors(rgb: np.ndarray, foreground: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    """Propagate clean edge color at most five pixels using existing NumPy only."""
    known = foreground.copy()
    expected = rgb.copy()
    height, width = foreground.shape
    for _ in range(5):
        colors = np.zeros_like(rgb)
        counts = np.zeros((height, width), dtype=np.float32)
        padded_known = np.pad(known, 1)
        padded_colors = np.pad(expected * known[..., None], ((1, 1), (1, 1), (0, 0)))
        for y in range(3):
            for x in range(3):
                if x == 1 and y == 1:
                    continue
                counts += padded_known[y:y + height, x:x + width]
                colors += padded_colors[y:y + height, x:x + width]
        added = ~known & (counts > 0)
        expected[added] = colors[added] / counts[added, None]
        known |= added
    return expected, known


def extract_green(image: Image.Image) -> tuple[Image.Image, dict]:
    if image.size != (1024, 1536):
        raise ValueError(f"Expected 1024x1536, got {image.size}; no automatic per-frame scaling")
    rgb = np.asarray(image.convert("RGB"), dtype=np.float32)
    border = np.concatenate((rgb[:10].reshape(-1, 3), rgb[-10:].reshape(-1, 3),
                             rgb[:, :10].reshape(-1, 3), rgb[:, -10:].reshape(-1, 3)))
    green_border = (border[:, 1] > 160) & (border[:, 1] - np.maximum(border[:, 0], border[:, 2]) > 120)
    if float(green_border.mean()) < 0.97:
        raise ValueError("No clean green backdrop around canvas; refusing non-green/cropped input")
    backdrop = np.median(border[green_border], axis=0)
    excess = rgb[..., 1] - np.maximum(rgb[..., 0], rgb[..., 2])
    foreground = excess <= 5
    background = (excess >= 190) & (rgb[..., 1] >= 210)
    if not foreground.any() or foreground.mean() > .85 or foreground.mean() < .05:
        raise ValueError("Unexpected foreground coverage")
    # Estimate fringe colors from nearest unpolluted foreground. No geometric
    # deformation, image fitting, or repainting of solid character pixels.
    edge_colors, reached = extend_edge_colors(rgb, foreground)
    fringe = ~foreground & ~background & reached
    alpha = foreground.astype(np.float32)
    cleaned = rgb.copy()
    if fringe.any():
        expected = edge_colors[fringe]
        observed = rgb[fringe]
        delta = expected - backdrop
        a = np.clip(np.sum((observed - backdrop) * delta, axis=1)
                    / np.maximum(np.sum(delta * delta, axis=1), 1), 0, 1)
        a[a < .025] = 0
        alpha[fringe] = a
        restored = (observed - (1 - a[:, None]) * backdrop) / np.maximum(a[:, None], .025)
        # Only the semitransparent fringe may need desaturation of spill.
        restored[:, 1] = np.minimum(restored[:, 1], np.maximum(restored[:, 0], restored[:, 2]) + 5)
        cleaned[fringe] = np.clip(restored, 0, 255)
    cleaned[alpha == 0] = 0
    rgba = np.dstack((np.rint(cleaned).astype(np.uint8), np.rint(alpha * 255).astype(np.uint8)))
    result = Image.fromarray(rgba)
    bbox = result.getchannel("A").getbbox()
    return result, {
        "background_rgb_estimate": backdrop.tolist(),
        "transparent_fraction": float((rgba[..., 3] == 0).mean()),
        "partial_alpha_fraction": float(((rgba[..., 3] > 0) & (rgba[..., 3] < 255)).mean()),
        "opaque_fraction": float((rgba[..., 3] == 255).mean()),
        "alpha_bbox": bbox,
        "transform": "identity_no_rescale_no_translation",
        "visual_gait_quality": "not_approved_by_pixel_processing",
    }


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="One direction's green originals directory")
    parser.add_argument("destination", type=Path, help="Separate transparent-frame directory")
    parser.add_argument("--overwrite", action="store_true", help="Replace derived outputs, never originals")
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    source, destination = args.source.resolve(), args.destination.resolve()
    if source == destination or source in destination.parents or destination in source.parents:
        parser.error("Use separate, non-nested source and destination directories")
    files = sorted(source.glob("walk_*_0[1-8].png"))
    if not files:
        parser.error("No numbered walk originals found")
    outputs = [destination / p.name for p in files]
    if not args.overwrite and any(p.exists() for p in outputs):
        parser.error("Derived output already exists; use explicit --overwrite if intended")
    destination.mkdir(parents=True, exist_ok=True)
    report = {"source": str(source), "destination": str(destination), "frames": [], "errors": []}
    for original, target in zip(files, outputs):
        try:
            with Image.open(original) as image:
                prepared, info = extract_green(image)
            prepared.save(target, format="PNG")
            info.update(file=target.name, source_sha256=sha(original), sha256=sha(target))
            report["frames"].append(info)
        except (OSError, ValueError) as exc:
            report["errors"].append({"file": original.name, "error": str(exc)})
    report_path = args.report or destination / "processing.json"
    report_path.parent.mkdir(parents=True, exist_ok=True)
    report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"processed": len(report["frames"]), "errors": report["errors"],
                      "report": str(report_path)}, ensure_ascii=False))
    return 1 if report["errors"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
