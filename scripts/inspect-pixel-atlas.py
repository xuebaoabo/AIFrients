"""Suggest complete, non-overlapping sprite rectangles from transparent gutters.

Read-only: prints metadata; never edits the input PNG or a selection file.
"""
from __future__ import annotations

import argparse
import importlib.util
import json
from pathlib import Path

from PIL import Image


def gutter(projection: list, expected: float, radius: float) -> int:
    runs = []
    start = None
    for index, occupied in enumerate(list(projection) + [1]):
        if not occupied and start is None:
            start = index
        elif occupied and start is not None:
            if index - start >= 4:
                middle = (start + index) // 2
                if abs(middle - expected) <= radius:
                    runs.append(middle)
            start = None
    if not runs:
        raise ValueError(f"No safe transparent gutter near {expected:.1f}; inspect or regenerate this atlas")
    return min(runs, key=lambda value: abs(value - expected))


def inspect(path: Path) -> dict:
    with Image.open(path) as image:
        if image.mode != "RGBA":
            raise ValueError("Expected RGBA PNG")
        width, height = image.size
        visible = image.getchannel("A").point(lambda value: 255 if value >= 32 else 0)
        columns, _ = visible.getprojection()
        edges = [0] + [gutter(columns, width * column / 4, width / 10) for column in (1, 2, 3)] + [width]
        if edges != sorted(set(edges)):
            raise ValueError("Ambiguous sprite columns")
        top, bottom = [], []
        for left, right in zip(edges, edges[1:]):
            _, rows = visible.crop((left, 0, right, height)).getprojection()
            split = gutter(rows, height / 2, height / 8)
            top.append([left, 0, right - left, split])
            bottom.append([left, split, right - left, height - split])
        regions = top + bottom
    spec = importlib.util.spec_from_file_location("atlas_validation", Path(__file__).with_name("package-cafe-pixel-assets.py"))
    validator = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(validator)
    result = validator.image_info(path, atlas=True, regions=regions)
    return {"image": str(path), "size": result["size"], "sha256": result["sha256"],
            "frame_regions": regions, "frames": result["frames"]}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    arguments = parser.parse_args()
    print(json.dumps(inspect(arguments.image), ensure_ascii=False, indent=2))
