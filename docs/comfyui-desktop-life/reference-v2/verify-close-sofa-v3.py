"""Collect existing Comfy outputs and verify preserved pixels; never edit images."""
from __future__ import annotations

import hashlib
import importlib.util
import json
import shutil
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
SPEC = importlib.util.spec_from_file_location("desktop_life", ROOT / "scripts/generate-desktop-life.py")
G = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(G)
CANDIDATE = G.OUTPUT / "realistic/sofaclose_poster_v3"


def main():
    _, job = G.load(CANDIDATE / "job.json")
    if job["status"] != "complete": raise ValueError("Wait for the authorized generation to finish.")
    qa = CANDIDATE / "qa"
    qa.mkdir(exist_ok=True)
    history = G.read(CANDIDATE / "history.json")
    for name, node in {"generated-outpaint.png": "21", "geometry-input.png": "22", "geometry-mask.png": "24"}.items():
        saved = history["outputs"][node]["images"]
        if len(saved) != 1 or saved[0]["type"] != "output": raise ValueError("Expected one saved intermediate.")
        saved = saved[0]
        original = G.inside(G.RUNTIME / "output" / saved["subfolder"] / saved["filename"],
            G.RUNTIME / "output" / job["output_subfolder"])
        destination = qa / name
        if destination.exists() and G.sha(destination) != G.sha(original):
            raise ValueError("Do not overwrite a different intermediate image.")
        if not destination.exists(): shutil.copyfile(original, destination)
    def read_image(path):
        with Image.open(path) as image:
            if image.size != (1024, 576): raise ValueError("Unexpected output geometry.")
            return np.asarray(image.convert("RGB"), dtype=np.int16)
    final = read_image(CANDIDATE / "poster.png")
    original = read_image(qa / "geometry-input.png")
    generated = read_image(qa / "generated-outpaint.png")
    mask_rgb = read_image(qa / "geometry-mask.png")
    mask = mask_rgb[:, :, 0]
    expected = np.full((576, 1024), 255, dtype=np.int16)
    expected[24:546, 200:1024] = 0
    if not np.array_equal(mask, expected) or not np.array_equal(mask_rgb, np.repeat(expected[:, :, None], 3, axis=2)):
        raise ValueError("Only the exact newly padded areas may be generated.")
    immutable_difference = np.abs(final[mask == 0] - original[mask == 0])
    generated_difference = np.abs(final[mask == 255] - generated[mask == 255])
    report = {
        "size": [1024, 576], "uniform_source_scale": 0.90625,
        "paste_offset": [200, 24], "immutable_rectangle": [200, 24, 1024, 546],
        "immutable_pixel_count": int((mask == 0).sum()), "outpaint_pixel_count": int((mask == 255).sum()),
        "immutable_pixel_max_abs_error": int(immutable_difference.max()),
        "immutable_pixel_mean_abs_error": float(immutable_difference.mean()),
        "outpaint_composite_max_abs_error": int(generated_difference.max()),
        "seam_neighbor_mean_absolute_difference": {
            "left_x200": float(np.abs(final[24:546, 199] - final[24:546, 200]).mean()),
            "top_y24": float(np.abs(final[23, 200:] - final[24, 200:]).mean()),
            "bottom_y546": float(np.abs(final[545, 200:] - final[546, 200:]).mean()),
        },
        "files": {p.name: {"sha256": hashlib.sha256(p.read_bytes()).hexdigest(), "bytes": p.stat().st_size}
            for p in [CANDIDATE / "poster.png", qa / "geometry-input.png", qa / "geometry-mask.png", qa / "generated-outpaint.png"]},
        "visual_review": "separate manual visual-review.json required; numeric checks do not prove a seamless background",
    }
    G.write(qa / "pixel-preservation.json", report)
    print(json.dumps(report, indent=2))
    if report["immutable_pixel_max_abs_error"] or report["outpaint_composite_max_abs_error"]:
        raise ValueError("Composite changed pixels outside the permitted mask.")


if __name__ == "__main__": main()
