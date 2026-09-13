"""Read PNG walk frames and report structural checks; never change images.

Usage (requires an existing Python environment with Pillow):
    python scripts/validate-generated-walk.py path/to/frames --output build/walk-check.json
    python scripts/validate-generated-walk.py path/to/pack --manifest path/to/manifest.json

Scans PNGs recursively. Expected names: walk_<direction>_01.png through _08.png,
with front, front_right, right, back_right, back, back_left, left, front_left.
An optional manifest can use an assets, image_frames, or frames list. Entries
use file/filename/path, optional sha256/png_sha256, and optional direction plus
frame_index/index (one-based). Direction aliases up/down and diagonals work.

Alpha mask measurements cannot assess likeness, anatomy, gait, foot contact,
direction correctness, or visual loop smoothness. A masked lower edge is only
a proxy for the sprite bottom: shadows, clothing and hair may move that edge.
Exit code: 0 = structural checks pass (warnings may remain), 1 = check failures,
2 = bad arguments/dependency. JSON is written to stdout, or only to --output.
"""

from __future__ import annotations

import argparse
from collections import defaultdict
import hashlib
import json
from pathlib import Path
import re
import sys

try:
    from PIL import Image
except ImportError:
    print("Pillow is required; select an existing Python environment with Pillow.", file=sys.stderr)
    raise SystemExit(2)


DIRECTIONS = ("front", "front_right", "right", "back_right", "back",
              "back_left", "left", "front_left")
ALIASES = {"down": "front", "up": "back", "down_right": "front_right",
           "up_right": "back_right", "up_left": "back_left", "down_left": "front_left"}
NAME_PATTERN = re.compile(r"^(?:walk_)?(.+?)_(\d+)\.png$", re.IGNORECASE)
METRICS = ("width", "height", "center_x", "center_y", "bottom_edge_y")


def issue(code: str, **details: object) -> dict:
    return {"code": code, **details}


def identify(filename: str, record: dict | None = None) -> tuple[str, int] | None:
    record = record or {}
    match = NAME_PATTERN.fullmatch(Path(filename).name)
    direction = record.get("direction", match.group(1) if match else None)
    index = record.get("frame_index", record.get("index", match.group(2) if match else None))
    if not isinstance(direction, str) or index is None or isinstance(index, bool):
        return None
    direction = direction.lower().replace("-", "_")
    direction = ALIASES.get(direction, direction)
    try:
        # Reject fractional values rather than silently truncating them.
        frame_index = int(str(index))
    except (TypeError, ValueError):
        return None
    return (direction, frame_index) if direction in DIRECTIONS else None


def bbox_metrics(box: tuple[int, int, int, int] | None) -> dict | None:
    if box is None:
        return None
    x0, y0, x1, y1 = box
    return {"bbox_xyxy_exclusive": list(box), "width": x1 - x0, "height": y1 - y0,
            "center_x": (x0 + x1) / 2, "center_y": (y0 + y1) / 2,
            "bottom_edge_y": y1}


def load_manifest(path: Path | None, root: Path, errors: list, warnings: list) -> dict:
    if path is None:
        return {}
    try:
        document = json.loads(path.read_text(encoding="utf-8-sig"))
    except (OSError, ValueError) as exc:
        errors.append(issue("manifest_unreadable", file=str(path), message=str(exc)))
        return {}
    if isinstance(document, list):
        entries = document
    elif isinstance(document, dict):
        entries = next((document[key] for key in ("assets", "image_frames", "frames")
                        if isinstance(document.get(key), list)), None)
    else:
        entries = None
    if entries is None:
        errors.append(issue("manifest_unsupported", message="Expected assets/image_frames/frames list."))
        return {}
    mapped = {}
    for position, entry in enumerate(entries):
        if not isinstance(entry, dict):
            errors.append(issue("manifest_invalid_entry", entry_index=position))
            continue
        filename = next((entry[key] for key in ("file", "filename", "path")
                         if isinstance(entry.get(key), str)), None)
        if filename is None:
            errors.append(issue("manifest_missing_filename", entry_index=position))
            continue
        relative = Path(filename)
        candidates = [(path.parent / relative).resolve(), (root / relative).resolve()]
        resolved = next((candidate for candidate in candidates if candidate.is_file()), candidates[0])
        if not resolved.is_relative_to(root):
            warnings.append(issue("manifest_entry_outside_scan", file=filename))
            continue
        if not resolved.is_file():
            errors.append(issue("manifest_file_missing", file=filename))
        if resolved in mapped:
            errors.append(issue("manifest_duplicate_entry", file=filename))
        mapped[resolved] = entry
    return mapped


def inspect_png(path: Path, root: Path, record: dict, args: argparse.Namespace,
                errors: list, warnings: list) -> dict:
    relative = path.relative_to(root).as_posix()
    result = {"file": relative}
    identity = identify(path.name, record)
    if identity:
        result.update(direction=identity[0], frame_index=identity[1])
    try:
        result["sha256"] = hashlib.sha256(path.read_bytes()).hexdigest()
        expected_hash = record.get("sha256", record.get("png_sha256"))
        if expected_hash is not None:
            result["manifest_hash_matches"] = str(expected_hash).lower() == result["sha256"]
            if not result["manifest_hash_matches"]:
                errors.append(issue("manifest_hash_mismatch", file=relative))
        with Image.open(path) as image:
            image.load()
            result.update(format=image.format, mode=image.mode, size=list(image.size))
            if image.format != "PNG":
                errors.append(issue("not_png", file=relative, actual_format=image.format))
            if image.size != (args.width, args.height):
                errors.append(issue("unexpected_dimensions", file=relative, actual=list(image.size),
                                    expected=[args.width, args.height]))
            result["has_alpha_channel_or_transparency"] = (
                "A" in image.getbands() or "transparency" in image.info)
            rgba = image.convert("RGBA")
            # Pixel hash ignores file metadata/compression, retaining all RGBA bytes.
            pixel_digest = hashlib.sha256()
            pixel_digest.update(f"{image.width}x{image.height}:RGBA:".encode("ascii"))
            pixel_digest.update(rgba.tobytes())
            result["rgba_pixel_sha256"] = pixel_digest.hexdigest()
            alpha = rgba.getchannel("A")
            histogram = alpha.histogram()
            pixels = image.width * image.height
            counts = {"transparent": histogram[0], "semi_transparent": sum(histogram[1:255]),
                      "opaque": histogram[255]}
            result["alpha"] = {"min": alpha.getextrema()[0], "max": alpha.getextrema()[1],
                               "pixel_counts": counts,
                               "ratios": {key: round(value / pixels, 9) for key, value in counts.items()}}
            result["alpha_bbox_nonzero"] = bbox_metrics(alpha.getbbox())
            threshold_mask = alpha.point(lambda value: 255 if value >= args.alpha_threshold else 0)
            result["alpha_bbox_threshold"] = bbox_metrics(threshold_mask.getbbox())
            if not result["has_alpha_channel_or_transparency"]:
                errors.append(issue("no_alpha_information", file=relative))
            if counts["transparent"] == 0:
                errors.append(issue("no_fully_transparent_background", file=relative))
            if counts["transparent"] == pixels:
                errors.append(issue("fully_transparent_image", file=relative))
            elif result["alpha_bbox_threshold"] is None:
                errors.append(issue("no_pixels_at_alpha_threshold", file=relative,
                                    threshold=args.alpha_threshold))
            box = result["alpha_bbox_nonzero"]
            if box:
                x0, y0, x1, y1 = box["bbox_xyxy_exclusive"]
                touched = [name for name, condition in (("left", x0 == 0), ("top", y0 == 0),
                           ("right", x1 == image.width), ("bottom", y1 == image.height)) if condition]
                if touched:
                    warnings.append(issue("alpha_touches_canvas_edge", file=relative, edges=touched))
    except (OSError, ValueError, Image.DecompressionBombError) as exc:
        errors.append(issue("image_unreadable", file=relative, message=str(exc)))
        result["read_error"] = str(exc)
    return result


def direction_report(direction: str, frames: list, count: int, errors: list) -> dict:
    frames = sorted(frames, key=lambda frame: (frame["frame_index"], frame["file"]))
    by_index = defaultdict(list)
    for frame in frames:
        by_index[frame["frame_index"]].append(frame["file"])
    expected = set(range(1, count + 1))
    present = set(by_index)
    missing, extra = sorted(expected - present), sorted(present - expected)
    duplicate_indices = {str(index): files for index, files in by_index.items() if len(files) > 1}
    if missing:
        errors.append(issue("missing_direction_frames", direction=direction, indices=missing))
    if extra:
        errors.append(issue("unexpected_frame_indices", direction=direction, indices=extra))
    if duplicate_indices:
        errors.append(issue("duplicate_frame_indices", direction=direction, indices=duplicate_indices))
    measurable = [frame for frame in frames if frame.get("alpha_bbox_threshold")]
    measurements = []
    for position, frame in enumerate(measurable):
        values = frame["alpha_bbox_threshold"]
        first = measurable[0]["alpha_bbox_threshold"]
        previous = measurable[position - 1]["alpha_bbox_threshold"] if position else None
        measurements.append({"file": frame["file"], "frame_index": frame["frame_index"],
                             **values,
                             "delta_from_first_px": {key: values[key] - first[key] for key in METRICS},
                             "delta_from_previous_available_px": {
                                 key: values[key] - previous[key] for key in METRICS} if previous else None})
    drift = {}
    for metric in METRICS:
        values = [frame["alpha_bbox_threshold"][metric] for frame in measurable]
        if not values:
            continue
        drift[metric] = {"min": min(values), "max": max(values), "range_px": max(values) - min(values),
                         "max_adjacent_available_delta_px": max(
                             (abs(right - left) for left, right in zip(values, values[1:])), default=0),
                         "last_to_first_delta_px": values[0] - values[-1]}
    return {"expected_frames": count, "found_files": len(frames), "missing_indices": missing,
            "unexpected_indices": extra, "duplicate_indices": duplicate_indices,
            "complete_unique_index_set": not (missing or extra or duplicate_indices),
            "alpha_threshold_measurements": measurements, "drift_px": drift}


def duplicate_groups(frames: list, key: str) -> list:
    groups = defaultdict(list)
    for frame in frames:
        if key in frame:
            groups[frame[key]].append(frame["file"])
    return [{"hash": value, "files": files} for value, files in groups.items() if len(files) > 1]


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("directory", type=Path, help="PNG directory, scanned recursively")
    parser.add_argument("--manifest", type=Path)
    parser.add_argument("--output", type=Path, help="Write JSON here instead of stdout; input images stay unchanged")
    parser.add_argument("--width", type=int, default=1024)
    parser.add_argument("--height", type=int, default=1536)
    parser.add_argument("--frames-per-direction", type=int, default=8)
    parser.add_argument("--alpha-threshold", type=int, default=128,
                        help="Mask threshold for drift measurement (default: 128)")
    args = parser.parse_args()
    if min(args.width, args.height, args.frames_per_direction) < 1 or not 1 <= args.alpha_threshold <= 255:
        parser.error("Dimensions/frame count must be positive and alpha threshold must be 1..255.")
    root = args.directory.resolve()
    if not root.is_dir():
        parser.error(f"Not a directory: {root}")
    manifest_path = args.manifest.resolve() if args.manifest else None
    output_path = args.output.resolve() if args.output else None
    if output_path and (output_path.suffix.lower() != ".json" or output_path == manifest_path):
        parser.error("--output must be a .json file different from the input manifest.")
    errors, warnings = [], []
    manifest = load_manifest(manifest_path, root, errors, warnings)
    files = sorted(path for path in root.rglob("*") if path.is_file() and path.suffix.lower() == ".png")
    frames = [inspect_png(path, root, manifest.get(path, {}), args, errors, warnings) for path in files]
    directions = {direction: direction_report(direction,
                  [frame for frame in frames if frame.get("direction") == direction],
                  args.frames_per_direction, errors) for direction in DIRECTIONS}
    duplicates = {"file_sha256": duplicate_groups(frames, "sha256"),
                  "rgba_pixel_sha256": duplicate_groups(frames, "rgba_pixel_sha256")}
    if duplicates["rgba_pixel_sha256"]:
        warnings.append(issue("duplicate_rgba_images", group_count=len(duplicates["rgba_pixel_sha256"])))
    if not files:
        errors.append(issue("no_png_files"))
    unclassified = [frame["file"] for frame in frames if "direction" not in frame]
    report = {"schema_version": 1, "root": str(root),
              "manifest": str(manifest_path) if manifest_path else None,
              "structural_checks_passed": not errors,
              "visual_gait_quality": "not_evaluated_requires_visual_review",
              "limitations": [
                  "No likeness, anatomy, gait, orientation, foot contact, or loop-smoothness validation.",
                  "Bottom edge measures alpha mask bounds, not actual soles or ground contact.",
                  "Drift is descriptive; natural pose changes can legitimately change these metrics.",
                  "Drift across available frames may span gaps; check completeness separately.",
                  "Alpha cannot distinguish a real cutout from an image with only a transparent border.",
                  "RGBA hashes compare exact pixels, not perceptual similarity."],
              "expected": {"size": [args.width, args.height], "directions": list(DIRECTIONS),
                           "frames_per_direction": args.frames_per_direction,
                           "measurement_alpha_threshold": args.alpha_threshold},
              "summary": {"png_files": len(frames), "classified_walk_frames": len(frames) - len(unclassified),
                          "complete_directions": sum(item["complete_unique_index_set"] for item in directions.values()),
                          "errors": len(errors), "warnings": len(warnings)},
              "unclassified_pngs": unclassified, "errors": errors, "warnings": warnings,
              "duplicate_groups": duplicates, "directions": directions, "files": frames}
    text = json.dumps(report, ensure_ascii=False, indent=2) + "\n"
    if output_path:
        output_path.parent.mkdir(parents=True, exist_ok=True)
        output_path.write_text(text, encoding="utf-8")
    else:
        sys.stdout.reconfigure(encoding="utf-8")
        print(text, end="")
    return 0 if not errors else 1


if __name__ == "__main__":
    raise SystemExit(main())
