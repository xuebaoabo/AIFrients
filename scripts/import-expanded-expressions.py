"""Validate reviewed 17-expression ComfyUI batches; copy only with --install.

Each batch needs visual-review.json written after viewing its final candidates:
{"schema_version": 1, "style": "cream_knit", "batch": "example",
 "status": "assistant_reviewed", "user_acceptance": "待用户验收",
 "manifest_sha256": "<sha256 of manifest.json>",
 "assets": [{"name": "laughing", "sha256": "<sprite sha256>", "verdict": "pass"}, ...]}

This records assistant visual review, not user acceptance. Existing different
files are never replaced. All requested batches and destinations are checked
before any destination directory or file is created. Each installed style gets
17 PNGs and a manifest.json binding their source and visual-review evidence.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import os
import re
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parents[1]
STYLES = ("cream_knit", "winter", "christmas")
NAMES = (
    "laughing", "excited", "proud", "relieved", "touched", "worried",
    "embarrassed", "pouting", "angry", "determined", "serious", "skeptical",
    "bored", "tired", "crying", "mischievous", "speechless",
)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(data):
    return hashlib.sha256(data).hexdigest()


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def inside(path, root):
    resolved = path.resolve()
    require(resolved.is_relative_to(root.resolve()), f"Path escaped {root}: {path}")
    return resolved


def file_bytes(path, expected_hash):
    data = path.read_bytes()
    require(digest(data) == expected_hash, f"SHA-256 mismatch: {path}")
    return data


def sprite_pixels(data, label):
    with Image.open(io.BytesIO(data)) as image:
        require(image.format == "PNG" and image.mode == "RGBA"
                and image.size == (1024, 1536) and getattr(image, "n_frames", 1) == 1,
                f"Expected one RGBA 1024x1536 PNG: {label}")
        return np.array(image)


def by_name(entries, label):
    require(isinstance(entries, list), f"Expected asset list: {label}")
    names = [entry["name"] for entry in entries]
    require(len(names) == len(NAMES) and set(names) == set(NAMES),
            f"Expected exactly all 17 unique new expressions: {label}")
    return dict(zip(names, entries))


def validate_batch(batch):
    batch = inside(batch, ROOT / "output/character-resources")
    manifest_path = batch / "manifest.json"
    manifest_data = manifest_path.read_bytes()
    manifest = json.loads(manifest_data)
    style = manifest["style"]
    require(style in STYLES, f"Unsupported style: {style}")
    require(re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,79}", manifest["batch"]), "Invalid batch name")
    expected_batch = ROOT / f"output/character-resources/{style}_expressions_v2/batches" / manifest["batch"]
    require(batch == expected_batch.resolve() and batch.parent.name == "batches",
            "Manifest must be in its recorded style/batch directory")
    require(manifest["schema_version"] == 1 and manifest["complete"] is True
            and manifest["status"] == "candidate_visual_review_required",
            f"Batch is not a complete generation candidate: {batch}")
    require(len(manifest["expected_names"]) == len(NAMES)
            and set(manifest["expected_names"]) == set(NAMES), "Manifest must expect all 17 emotions")
    assets = by_name(manifest["assets"], "manifest")
    jobs = read_json(batch / "jobs.json")
    job_assets = by_name(jobs["jobs"], "jobs")
    profile = read_json(ROOT / "docs/comfyui-expressions-v2/profiles.json")[style]
    require(jobs["schema_version"] == 1 and jobs["style"] == style
            and jobs["batch"] == manifest["batch"] and jobs["profile"] == profile,
            "Generation profile or batch identity changed")
    require(manifest["appearance_id"] == profile["appearance_id"]
            and manifest["source_sha256"] == jobs["source_sha256"] == profile["source_sha256"],
            "Manifest source identity mismatch")
    source = inside(ROOT / profile["source"], ROOT / "assets/characters/xiaomian/character_pack_v03")
    source_data = file_bytes(source, profile["source_sha256"])
    file_bytes(batch / "references/source.png", profile["source_sha256"])
    before = sprite_pixels(source_data, str(source))

    mask_data = file_bytes(batch / "references/feature-mask.png", jobs["mask_sha256"])
    with Image.open(io.BytesIO(mask_data)) as image:
        require(image.format == "PNG" and image.mode == "L" and image.size == (1024, 1536),
                "Invalid saved feature mask")
        mask = np.array(image)
    expected_mask = Image.new("L", (1024, 1536), 0)
    draw = ImageDraw.Draw(expected_mask)
    for polygon in profile["eye_polygons"]:
        draw.polygon([tuple(point) for point in polygon], fill=255)
    draw.ellipse(profile["mouth_ellipse"], fill=255)
    expected_mask = expected_mask.filter(ImageFilter.GaussianBlur(profile["feather_px"]))
    require(np.array_equal(mask, np.asarray(expected_mask)), "Mask differs from the fixed style profile")

    review_path = batch / "visual-review.json"
    review_data = review_path.read_bytes()
    review = json.loads(review_data)
    require(review["schema_version"] == 1 and review["style"] == style
            and review["batch"] == manifest["batch"]
            and review["status"] == "assistant_reviewed"
            and review["user_acceptance"] == "待用户验收",
            "A recorded assistant visual review with pending user acceptance is required")
    require(review["manifest_sha256"] == digest(manifest_data),
            "Manifest changed since visual review; review the current candidates again")
    reviewed_assets = by_name(review["assets"], "visual review")
    files = []
    installed_assets = []
    for name in NAMES:
        asset, job, reviewed = assets[name], job_assets[name], reviewed_assets[name]
        require(asset["file"] == f"sprites/{name}.png" and asset["mask"] == "references/feature-mask.png"
                and asset["generated_face"] == f"references/{name}_generated.png"
                and asset["workflow"] == f"jobs/{name}.api.json",
                f"Unexpected source paths: {name}")
        require(asset["source"] == profile["source"] and asset["source_sha256"] == profile["source_sha256"]
                and asset["mask_sha256"] == jobs["mask_sha256"] and asset["size"] == [1024, 1536]
                and asset["alpha_exact"] is True and asset["outside_feature_mask_exact"] is True,
                f"Invalid asset audit: {name}")
        require(read_json(batch / "audit" / f"{name}.json") == asset, f"Asset audit differs from manifest: {name}")
        require(job["status"] == "collected" and job["output_sha256"] == asset["sha256"]
                and job["prompt_id"] == asset["prompt_id"] and job["seed"] == asset["seed"]
                and job["workflow"] == asset["workflow"]
                and job["workflow_sha256"] == asset["workflow_sha256"], f"Uncollected or changed generation: {name}")
        require(reviewed["verdict"] == "pass" and reviewed["sha256"] == asset["sha256"],
                f"Sprite lacks matching visual review: {name}")
        file_bytes(inside(batch / asset["workflow"], batch), asset["workflow_sha256"])
        file_bytes(inside(batch / asset["generated_face"], batch), asset["generated_face_sha256"])
        data = file_bytes(inside(batch / asset["file"], batch), asset["sha256"])
        after = sprite_pixels(data, name)
        require(np.array_equal(before[..., 3], after[..., 3]), f"Alpha changed: {name}")
        require(np.array_equal(before[mask == 0], after[mask == 0]), f"Protected pixels changed: {name}")
        changed = int(np.count_nonzero(np.any(before != after, axis=2)))
        require(changed > 0 and changed == asset["changed_pixels"], f"Empty or inconsistent facial edit: {name}")
        files.append((f"{name}.png", data))
        installed_asset = dict(asset)
        installed_asset["file"] = f"{name}.png"
        installed_asset["source"] = source.relative_to(ROOT).as_posix()
        installed_asset["candidate"] = (batch / asset["file"]).relative_to(ROOT).as_posix()
        for field in ("workflow", "generated_face", "mask"):
            installed_asset[field] = (batch / asset[field]).relative_to(ROOT).as_posix()
        installed_assets.append(installed_asset)
    installed_manifest = {
        "schema_version": 1, "style": style, "appearance_id": profile["appearance_id"],
        "batch": manifest["batch"], "status": "assistant_reviewed", "user_acceptance": "待用户验收",
        "source_batch": batch.relative_to(ROOT).as_posix(),
        "source_manifest": manifest_path.relative_to(ROOT).as_posix(),
        "source_manifest_sha256": digest(manifest_data),
        "visual_review": review_path.relative_to(ROOT).as_posix(), "visual_review_sha256": digest(review_data),
        "source": source.relative_to(ROOT).as_posix(), "source_sha256": profile["source_sha256"],
        "assets": installed_assets,
    }
    files.append(("manifest.json", (json.dumps(installed_manifest, ensure_ascii=False, indent=2) + "\n").encode("utf-8")))
    return style, files


def prepare_plan(batches, runtime_root=None):
    validated = [validate_batch(batch) for batch in batches]
    styles = [style for style, _ in validated]
    require(len(styles) == len(set(styles)), "Supply only one complete batch per style")
    roots = [ROOT]
    if runtime_root is not None:
        runtime_root = inside(runtime_root, ROOT / "build")
        require(runtime_root != (ROOT / "build").resolve(), "Runtime root must be a build subdirectory")
        roots.append(runtime_root)
    plan = []
    for style, files in validated:
        for root in roots:
            target_root = root / f"assets/characters/xiaomian/{style}_expressions_v2"
            inside(target_root, root)
            for filename, data in files:
                destination = inside(target_root / filename, target_root)
                require(not destination.exists() or destination.read_bytes() == data,
                        f"Refusing to replace a different existing asset: {destination}")
                plan.append((destination, data))
    return plan, styles


def install_plan(plan):
    copied = 0
    for destination, data in plan:
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.exists():
            require(destination.read_bytes() == data, f"Destination changed after preflight: {destination}")
            continue
        # A hard link publishes a complete same-directory temporary file and fails
        # if another process created the destination. It never replaces that file.
        temporary = None
        try:
            with tempfile.NamedTemporaryFile(dir=destination.parent, prefix=".expression-", suffix=".tmp", delete=False) as stream:
                temporary = Path(stream.name)
                stream.write(data)
                stream.flush()
                os.fsync(stream.fileno())
            try:
                os.link(temporary, destination)
                copied += 1
            except FileExistsError:
                require(destination.read_bytes() == data, f"Destination changed during copy: {destination}")
        finally:
            if temporary is not None:
                temporary.unlink(missing_ok=True)
    return copied


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--batch", type=Path, nargs="+", required=True, help="Complete reviewed batch directories")
    parser.add_argument("--runtime-root", type=Path, help="Also check/copy assets under this repository's build subdirectory")
    parser.add_argument("--install", action="store_true", help="Install after all batches and destinations pass validation")
    args = parser.parse_args()
    try:
        plan, styles = prepare_plan(args.batch, args.runtime_root)
        copied = install_plan(plan) if args.install else 0
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"Expression import rejected: {error}\n")
    print(json.dumps({"mode": "installed" if args.install else "checked", "styles": styles,
                      "verified_sprites": len(styles) * len(NAMES), "destinations": len(plan),
                      "copied": copied, "user_acceptance": "待用户验收"}, ensure_ascii=False))


if __name__ == "__main__":
    main()
