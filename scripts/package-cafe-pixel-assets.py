"""Validate and optionally copy the two cafe pixel packs without editing images.

The selection file names the exact generated source PNGs. Run without --install
for a read-only report. Existing, different runtime assets are never overwritten.
"""
from __future__ import annotations

import argparse
import hashlib
import importlib.util
import json
import math
import shutil
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
PACKS = ("cafe_pixel_detailed_v1", "cafe_pixel_simple_v1")
EXPRESSIONS = ("idle", "smile", "happy", "shy", "thinking", "surprised",
               "sad", "sleepy", "wink", "starry", "curious")
DIRECTIONS = ("front", "front_right", "right", "back_right", "back",
              "back_left", "left", "front_left")
DURATIONS = [185, 175, 165, 185, 185, 175, 165, 185]
HEAD_REGIONS = {"cafe_pixel_detailed_v1": [340, 160, 680, 455],
                "cafe_pixel_simple_v1": [295, 240, 735, 620]}


def verify_header_contract() -> str:
    specification = importlib.util.spec_from_file_location("cafe_preview", ROOT / "scripts/prepare-cafe-pixel-preview.py")
    preview = importlib.util.module_from_spec(specification)
    specification.loader.exec_module(preview)
    layouts = {style: json.loads((ROOT / "output/character-resources" / f"cafe_pixel_{style}_v1" / "render-layout.json")
                                 .read_text(encoding="utf-8-sig")) for style in ("detailed", "simple")}
    header = ROOT / "apps/character-host/src/character/CafePixelAtlasLayout.h"
    if header.read_text(encoding="utf-8") != preview.render_header(layouts):
        raise ValueError("C++ atlas layout is stale; run prepare-cafe-pixel-preview.py --write-header and rebuild")
    return digest(header)


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def image_info(path: Path, *, atlas: bool, regions: list | None = None) -> dict:
    with Image.open(path) as image:
        image.load()
        if image.format != "PNG" or image.mode != "RGBA":
            raise ValueError(f"Expected an original RGBA PNG: {path}")
        width, height = image.size
        alpha = image.getchannel("A")
        low, high = alpha.getextrema()
        if low != 0 or high < 240:
            raise ValueError(f"Expected transparent background and solid character: {path}")
        # The generator can return solid pixels at alpha 253/254, not exactly 255.
        solid = alpha.point(lambda value: 255 if value >= 32 else 0)
        bbox = solid.getbbox()
        if not bbox or bbox[0] <= 0 or bbox[1] <= 0 or bbox[2] >= width or bbox[3] >= height:
            raise ValueError(f"The full character must have transparent margins: {path}")
        result = {"size": [width, height], "alpha_extrema": [low, high],
                  "visible_bounds": list(bbox), "sha256": digest(path)}
        if not atlas:
            if image.size != (1024, 1536):
                raise ValueError(f"Expression canvas must be 1024x1536: {path}")
            return result
        if regions is None and (width % 4 or height % 2):
            raise ValueError(f"Atlas must divide into four columns and two rows: {path}")
        cell_width, cell_height = width // 4, height // 2
        if regions is None:
            regions = [[(i % 4) * cell_width, (i // 4) * cell_height, cell_width, cell_height] for i in range(8)]
        if len(regions) != 8 or any(len(region) != 4 or any(type(value) is not int for value in region) for region in regions):
            raise ValueError(f"Expected eight integer source rectangles: {path}")
        frames = []
        covered_pixels = 0
        rectangles = []
        for index, source_rect in enumerate(regions):
            left, top, frame_width, frame_height = source_rect
            if min(left, top) < 0 or min(frame_width, frame_height) <= 0 or left + frame_width > width or top + frame_height > height:
                raise ValueError(f"Source rectangle outside atlas in frame {index + 1}: {path}")
            region = (left, top, left + frame_width, top + frame_height)
            # Crops are in-memory measurements only; source pixels are not saved or edited.
            frame_alpha = solid.crop(region)
            bounds = frame_alpha.getbbox()
            if not bounds or bounds[2] - bounds[0] < frame_width * 0.12:
                raise ValueError(f"Missing character in atlas frame {index + 1}: {path}")
            if bounds[0] <= 1 or bounds[1] <= 1 or bounds[2] >= frame_width - 1 or bounds[3] >= frame_height - 1:
                raise ValueError(f"Character touches atlas cell edge in frame {index + 1}: {path}")
            for previous in rectangles:
                overlap = (max(region[0], previous[0]), max(region[1], previous[1]),
                           min(region[2], previous[2]), min(region[3], previous[3]))
                if overlap[0] < overlap[2] and overlap[1] < overlap[3] and solid.crop(overlap).getbbox():
                    raise ValueError(f"A visible pixel belongs to multiple atlas frames: {path}")
            rectangles.append(region)
            covered_pixels += frame_alpha.histogram()[255]
            frames.append({"index": index, "source_rect": source_rect,
                           "visible_bounds_in_cell": list(bounds), "duration_ms": DURATIONS[index]})
        if covered_pixels != solid.histogram()[255]:
            raise ValueError(f"Some visible atlas pixels are not included in a frame: {path}")
        result.update({"grid": [4, 2], "nominal_cell_size": [cell_width, cell_height]
                       if width % 4 == 0 and height % 2 == 0 else None, "frames": frames})
        return result


def validate_selection(pack: str) -> tuple[dict, list[tuple[Path, str]]]:
    source = ROOT / "output/character-resources" / pack
    selection_path = source / "selection.json"
    selection = json.loads(selection_path.read_text(encoding="utf-8-sig"))
    if selection.get("ready_for_packaging") is not True:
        raise ValueError("The art selection is still being reviewed; it is not ready for packaging")
    layout_path = source / "render-layout.json"
    layout = json.loads(layout_path.read_text(encoding="utf-8-sig"))
    if selection.get("appearance_id") != pack:
        raise ValueError("Selection appearance does not match its directory")
    if selection.get("anchor") != [512, 1480] or selection.get("head_region") != HEAD_REGIONS[pack]:
        raise ValueError("Selection geometry differs from the compiled character definition")
    if layout.get("canvas") != [1024, 1536] or layout.get("anchor") != [512, 1480]:
        raise ValueError("Layout geometry differs from the compiled character definition")
    if set(selection["expressions"]) != set(EXPRESSIONS) or set(selection["walks"]) != set(DIRECTIONS):
        raise ValueError("A complete pack requires exactly 11 expressions and eight direction atlases")
    records = []
    copies = []
    for kind, keys in (("expressions", EXPRESSIONS), ("walks", DIRECTIONS)):
        for key in keys:
            entry = selection[kind][key]
            path = (source / entry["source"]).resolve()
            prompt = (source / entry["prompt"]).resolve()
            if not path.is_relative_to(source.resolve()) or not prompt.is_relative_to(source.resolve()):
                raise ValueError("Selected sources and prompts must stay in the pack source directory")
            if not path.is_file() or not prompt.is_file():
                raise ValueError(f"Missing selected PNG or prompt: {key}")
            destination = f"walk/walk_{key}.png" if kind == "walks" else f"{key}.png"
            record = image_info(path, atlas=kind == "walks", regions=entry.get("frame_regions"))
            if key == "idle" and layout.get("calibration_idle_sha256") != record["sha256"]:
                raise ValueError("Idle calibration image changed; regenerate the render layout")
            record.update({"id": key, "kind": kind, "file": destination,
                           "source": path.relative_to(ROOT).as_posix(),
                           "prompt": prompt.relative_to(ROOT).as_posix(),
                           "prompt_sha256": digest(prompt)})
            if kind == "walks":
                placements = layout["walks"][key]
                if placements["sha256"] != record["sha256"] or placements["path"] != record["source"]:
                    raise ValueError(f"Render layout is stale for {key}; regenerate it from selected images")
                if len(placements["frames"]) != 8:
                    raise ValueError(f"Expected eight frame placements: {key}")
                for measured, placement in zip(record["frames"], placements["frames"]):
                    destination_rect = placement["destination_rect"]
                    if (placement["source_rect"] != measured["source_rect"] or len(destination_rect) != 4
                            or not all(math.isfinite(v) for v in destination_rect)
                            or destination_rect[2] <= 0 or destination_rect[3] <= 0):
                        raise ValueError(f"Invalid atlas placement: {key}")
                    measured["destination_rect"] = destination_rect
            records.append(record)
            copies.append((path, destination))
    if len({record["sha256"] for record in records}) != len(records):
        raise ValueError("Distinct expressions and directions must not reuse identical generated PNGs")
    manifest = {"schema_version": 1, "appearance_id": pack,
                "theme": "coffee_shop_staff", "generation": "built-in image_gen",
                "pixel_processing": "Original PNG bytes, no resampling, recoloring or generated intermediate frames",
                "status": "installed_for_user_evaluation", "canvas": [1024, 1536],
                "anchor": selection["anchor"], "head_region": selection["head_region"],
                "authored_expressions": list(EXPRESSIONS), "directions": list(DIRECTIONS),
                "cycle_ms": sum(DURATIONS), "selection_sha256": digest(selection_path),
                "render_layout_sha256": digest(layout_path),
                "layout_header_sha256": verify_header_contract(),
                "assets": records}
    return manifest, copies


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pack", choices=PACKS, required=True)
    parser.add_argument("--install", action="store_true")
    args = parser.parse_args()
    manifest, copies = validate_selection(args.pack)
    target = ROOT / "assets/characters/xiaomian" / args.pack
    expected = {record["file"]: record["sha256"] for record in manifest["assets"]}
    manifest_text = json.dumps(manifest, ensure_ascii=False, indent=2) + "\n"
    manifest_path = target / "manifest.json"
    if manifest_path.exists() and manifest_path.read_text(encoding="utf-8") != manifest_text:
        raise ValueError(f"Refusing to replace a different runtime manifest: {manifest_path}")
    for source, relative in copies:
        destination = target / relative
        if digest(source) != expected[relative]:
            raise ValueError(f"Selected source changed after validation: {source}")
        if destination.exists() and digest(destination) != expected[relative]:
            raise ValueError(f"Refusing to replace an existing, different runtime image: {destination}")
    if args.install:
        for source, relative in copies:
            destination = target / relative
            if digest(source) != expected[relative]:
                raise ValueError(f"Selected source changed before copy: {source}")
            destination.parent.mkdir(parents=True, exist_ok=True)
            if not destination.exists():
                shutil.copyfile(source, destination)
            if digest(destination) != expected[relative] or digest(source) != expected[relative]:
                raise ValueError(f"Copy verification failed: {destination}")
        if not manifest_path.exists():
            manifest_path.write_text(manifest_text, encoding="utf-8")
    print(json.dumps({"pack": args.pack, "installed": args.install,
                      "expressions": len(EXPRESSIONS), "direction_atlases": len(DIRECTIONS),
                      "animation_frames": 8 * len(DIRECTIONS), "manifest": manifest}, ensure_ascii=False))


if __name__ == "__main__":
    main()
