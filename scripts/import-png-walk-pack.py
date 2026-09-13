"""Import the selected cream-knit PNG walking pack without changing expressions.

Requires Pillow. Validates the complete delivery and existing destinations before
copying; rerunning with the same delivery is safe. Replacing a recorded pack
requires an explicit flag and a new backup directory. Modified runtime images
are never overwritten.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "output/character-resources/cream_knit_walk_png_v2/delivery/cream_knit_v1/walk_8dir_v1"
TARGET = ROOT / "assets/characters/xiaomian/character_pack_v03/cream_knit_v1/walk_8dir_v1"
DIRECTIONS = ("front", "front_right", "right", "back_right",
              "back", "back_left", "left", "front_left")
DURATIONS_MS = [167, 166, 167, 167, 166, 167, 166, 167]
DURATIONS_BY_PACK = {
    "cream_knit_walk_png_v2": DURATIONS_MS,
    "cream_knit_walk_png_v3": DURATIONS_MS,
    "cream_knit_walk_png_v4": [185, 175, 165, 185, 185, 175, 165, 185],
    "cream_knit_walk_png_v5": [185, 175, 165, 185, 185, 175, 165, 185],
}


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def validate_pack(directory: Path, manifest: dict) -> list[dict]:
    expected = {f"walk_{direction}_{index:02d}.png": (direction, index)
                for direction in DIRECTIONS for index in range(1, 9)}
    records = manifest["assets"]
    if (manifest["pack_id"] not in DURATIONS_BY_PACK
            or manifest["canvas"] != [1024, 1536]
            or manifest["anchor"] != [512, 1510]
            or manifest["recommended_preview_durations_ms"] != DURATIONS_BY_PACK[manifest["pack_id"]]
            or len(records) != 64
            or {r["file"] for r in records} != set(expected)
            or {p.name for p in directory.glob("*.png")} != set(expected)):
        raise ValueError(f"Unexpected manifest or PNG inventory: {directory}")
    for record in records:
        name = record["file"]
        if (record["direction"], record["frame_index"]) != expected[name]:
            raise ValueError(f"Wrong direction/frame metadata: {name}")
        source = directory / name
        if digest(source) != record["sha256"]:
            raise ValueError(f"Recorded image hash mismatch: {source}")
        with Image.open(source) as image:
            if image.mode != "RGBA" or image.size != (1024, 1536):
                raise ValueError(f"Expected RGBA 1024x1536: {name}")
            alpha = image.getchannel("A")
            if alpha.getextrema() != (0, 255) or alpha.getbbox() is None:
                raise ValueError(f"Invalid transparent sprite: {name}")
    return records


def overlaps(first: Path, second: Path) -> bool:
    return first.is_relative_to(second) or second.is_relative_to(first)


def report(records: list[dict], durations_ms: list[int], *, unchanged: bool, backup: Path | None = None) -> None:
    print(json.dumps({"directory": str(TARGET), "verified_pngs": len(records),
                      "directions": len(DIRECTIONS), "preview_cycle_ms": sum(durations_ms),
                      "unchanged": unchanged,
                      "backup": str(backup) if backup else None}))


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=SOURCE,
                        help="Directory containing a complete v2/v3/v4/v5 manifest and 64 PNGs")
    parser.add_argument("--replace-recorded", action="store_true",
                        help="Allow replacing an intact pack described by its runtime manifest")
    parser.add_argument("--backup", type=Path,
                        help="New or empty project directory for the previous 64 PNGs and manifest")
    args = parser.parse_args()
    source = args.source.resolve()
    target = TARGET.resolve()
    if overlaps(source, target):
        raise ValueError("Source and runtime directories must not overlap")
    backup = args.backup.resolve() if args.backup is not None else None
    if backup is not None:
        if (backup == ROOT or not backup.is_relative_to(ROOT)
                or overlaps(backup, source) or overlaps(backup, target)):
            raise ValueError("Backup must be inside the project and must not overlap source or runtime")
        if backup.exists() and not backup.is_dir():
            raise ValueError(f"Backup is not a directory: {backup}")

    source_manifest = source / "manifest.json"
    source_manifest_bytes = source_manifest.read_bytes()
    manifest = json.loads(source_manifest_bytes.decode("utf-8"))
    records = validate_pack(source, manifest)
    durations_ms = manifest["recommended_preview_durations_ms"]

    # Source metadata remains an immutable record of the exported candidate pack.
    runtime_manifest = dict(manifest)
    runtime_manifest.update({
        "status": "imported_for_user_evaluation",
        "installed_in_app": True,
        "appearance_id": "cream_knit_v1",
        "source_manifest": (source_manifest.relative_to(ROOT).as_posix()
                            if source_manifest.is_relative_to(ROOT) else source_manifest.as_posix()),
        "source_manifest_sha256": hashlib.sha256(source_manifest_bytes).hexdigest(),
        "runtime_preview_durations_ms": durations_ms,
        "runtime_preview_cycle_ms": sum(durations_ms),
        "roaming_timing": ("Preserves authored landing timing in preview and roaming; no calibrated stride profile."
                           if manifest["pack_id"] in {"cream_knit_walk_png_v4", "cream_knit_walk_png_v5"} else
                           "Uses existing roam.walkFrameDurationMs setting; no calibrated stride profile."),
        "expressions": "Original idle plus the ten accepted cream_knit_comfyui_v1 expressions remain unchanged.",
    })
    manifest_text = json.dumps(runtime_manifest, ensure_ascii=False, indent=2) + "\n"
    manifest_path = target / "manifest.json"
    previous_manifest_bytes = None
    replacing = False
    if manifest_path.exists():
        previous_manifest_bytes = manifest_path.read_bytes()
        previous_manifest = json.loads(previous_manifest_bytes.decode("utf-8"))
        previous_records = validate_pack(target, previous_manifest)
        if previous_manifest == runtime_manifest:
            # Idempotent reruns neither touch the runtime nor reuse an old backup.
            report(records, durations_ms, unchanged=True)
            return
        if not args.replace_recorded or backup is None:
            raise ValueError("A different recorded pack requires --replace-recorded and --backup")
        if backup.exists() and any(backup.iterdir()):
            raise ValueError(f"Refusing to overwrite an existing backup: {backup}")
        backup.mkdir(parents=True, exist_ok=True)
        for record in previous_records:
            shutil.copy2(target / record["file"], backup / record["file"])
        shutil.copy2(manifest_path, backup / "manifest.json")
        validate_pack(backup, previous_manifest)
        if (backup / "manifest.json").read_bytes() != previous_manifest_bytes:
            raise ValueError("Runtime manifest changed while making its backup")
        # Catch edits made during backup before changing any runtime file.
        validate_pack(target, previous_manifest)
        if manifest_path.read_bytes() != previous_manifest_bytes:
            raise ValueError("Runtime manifest changed while making its backup")
        replacing = True
    else:
        expected = {record["file"] for record in records}
        if {p.name for p in target.glob("*.png")} - expected:
            raise ValueError("Unrecorded runtime directory contains unexpected PNG files")
        for record in records:
            destination = target / record["file"]
            if destination.exists() and digest(destination) != record["sha256"]:
                raise ValueError(f"Refusing to overwrite an unrecorded runtime image: {destination}")

    target.mkdir(parents=True, exist_ok=True)
    try:
        for record in records:
            destination = target / record["file"]
            if not destination.exists() or digest(destination) != record["sha256"]:
                shutil.copy2(source / record["file"], destination)
            if digest(destination) != record["sha256"]:
                raise ValueError(f"Copied file hash mismatch: {destination}")
        if source_manifest.read_bytes() != source_manifest_bytes:
            raise ValueError("Source manifest changed during import")
        manifest_path.write_text(manifest_text, encoding="utf-8")
        validate_pack(target, runtime_manifest)
    except BaseException as import_error:
        if replacing:
            try:
                for record in previous_records:
                    shutil.copy2(backup / record["file"], target / record["file"])
                shutil.copy2(backup / "manifest.json", manifest_path)
                validate_pack(target, previous_manifest)
                if manifest_path.read_bytes() != previous_manifest_bytes:
                    raise ValueError("Restored runtime manifest differs from the backup")
            except BaseException as restore_error:
                raise RuntimeError(
                    f"Import failed ({import_error}); restoration also failed ({restore_error}). "
                    f"The unchanged backup is available at {backup}"
                ) from restore_error
            raise RuntimeError(f"Import failed; the previous pack was restored from {backup}") from import_error
        raise
    report(records, durations_ms, unchanged=False, backup=backup if replacing else None)


if __name__ == "__main__":
    main()
