"""Recompose complete candidate batches from saved faces, without inference.

Default: preflight only. --apply backs up all old candidate evidence to each
batch's revisions/<revision>/, then updates masks, sprites, audits, records,
previews and only those styles' checked-in mask profiles. Run after the collector exits.
The old production expression assets are never written by this tool.
"""
from __future__ import annotations

import argparse
import copy
import importlib.util
import io
import json
import os
from pathlib import Path
import re
import tempfile

import numpy as np
import psutil
from PIL import Image

SPEC = importlib.util.spec_from_file_location(
    "expression_generator", Path(__file__).with_name("generate-expanded-expressions.py"))
G = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(G)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def encoded_json(value):
    return (json.dumps(value, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


def png_bytes(image):
    output = io.BytesIO()
    image.save(output, format="PNG")
    return output.getvalue()


def hash_bytes(value):
    return G.hashlib.sha256(value).hexdigest()


def no_generator_process():
    # Also catches collectors started before the shared operation lock existed.
    # No WMI or subprocess is needed; never expose unrelated command lines.
    expected_script = (G.ROOT / "scripts/generate-expanded-expressions.py").resolve()
    for process in psutil.process_iter(["pid", "name"]):
        if process.info["pid"] == os.getpid() or (process.info["name"] or "").lower() != "python.exe":
            continue
        try:
            arguments = iter(process.cmdline()[1:])
            script = None
            for argument in arguments:
                if argument in ("-c", "-m"):
                    break
                if argument in ("-W", "-X"):
                    next(arguments, None)
                    continue
                if argument.startswith("-"):
                    continue
                script = Path(argument)
                break
            if script is None or script.name.lower() != expected_script.name.lower():
                continue
            if not script.is_absolute():
                script = Path(process.cwd()) / script
            require(script.resolve() != expected_script,
                    "A generator/collector for this workspace is still running; wait for it to exit before recomposition")
        except (psutil.NoSuchProcess, psutil.AccessDenied, psutil.ZombieProcess):
            # Processes outside this user's readable session cannot be matched.
            continue


def snapshot_batch(batch):
    files = [path for path in batch.iterdir() if path.is_file()]
    for directory in ("references", "sprites", "audit", "jobs"):
        files.extend(path for path in (batch / directory).rglob("*") if path.is_file())
    snapshot = {}
    for path in files:
        G.inside(path, batch)
        require(not path.name.endswith(".tmp"), f"Unfinished write in batch: {path}")
        snapshot[path.relative_to(batch).as_posix()] = path.read_bytes()
    return snapshot


def prepare_batch(batch, profile, old_profile, revision, expected_names):
    batch = G.inside(batch, G.ROOT / "output/character-resources")
    _, jobs = G.load_manifest(batch / "jobs.json")
    style = jobs["style"]
    require(jobs["profile"] == old_profile, f"Batch does not use the current profile: {style}")
    require(not (batch / "revisions" / revision).exists(), f"Revision already exists: {style}/{revision}")
    names = [job["name"] for job in jobs["jobs"]]
    require(len(names) == 17 and set(names) == expected_names
            and all(job["status"] == "collected" for job in jobs["jobs"]),
            f"Every one of the 17 expressions must already be collected: {style}")
    manifest = G.read_json(batch / "manifest.json")
    require(manifest["complete"] is True and manifest["style"] == style
            and manifest["batch"] == jobs["batch"] and manifest["source_sha256"] == jobs["source_sha256"]
            and len(manifest["assets"]) == 17 and {item["name"] for item in manifest["assets"]} == expected_names,
            f"Incomplete or inconsistent candidate manifest: {style}")
    status = G.read_json(batch / "status.json")
    require(set(status["collected"]) == expected_names
            and not any(status.get(state) for state in
                        ("prepared", "submitting", "submission_uncertain", "submitted", "generation_failed")),
            f"Batch status still has pending or failed jobs: {style}")
    snapshot = snapshot_batch(batch)
    source_path, original = G.source_image(profile)
    require(G.sha(source_path) == jobs["source_sha256"], f"Recomposition changed source identity: {style}")
    mask = G.feature_mask(profile, original.size)
    mask_data = png_bytes(mask)
    mask_hash = hash_bytes(mask_data)
    require(mask_hash != jobs["mask_sha256"], f"The proposed mask does not change {style}")
    before, mask_array = np.asarray(original), np.asarray(mask)
    x0, y0, x1, y1 = profile["crop"]
    require(0 <= x0 < x1 <= 1024 and 0 <= y0 < y1 <= 1536, f"Invalid facial crop: {style}")
    outside_crop = mask_array.copy()
    outside_crop[y0:y1, x0:x1] = 0
    require(not np.any(outside_crop), f"New mask extends outside the generated face crop: {style}")
    replacement = {"references/feature-mask.png": mask_data}
    new_jobs, new_manifest = copy.deepcopy(jobs), copy.deepcopy(manifest)
    new_jobs["profile"], new_jobs["mask_sha256"] = profile, mask_hash
    changed_at = G.now()
    assets = {item["name"]: item for item in manifest["assets"]}
    new_assets = []
    for job in new_jobs["jobs"]:
        name = job["name"]
        old_audit = assets[name]
        require(old_audit == G.read_json(batch / "audit" / f"{name}.json"), f"Audit changed: {style}/{name}")
        require(old_audit["file"] == f"sprites/{name}.png"
                and old_audit["generated_face"] == f"references/{name}_generated.png"
                and old_audit["source_sha256"] == jobs["source_sha256"]
                and old_audit["mask_sha256"] == jobs["mask_sha256"], f"Candidate provenance changed: {style}/{name}")
        require(hash_bytes(snapshot[old_audit["file"]]) == old_audit["sha256"] == job["output_sha256"]
                and job["prompt_id"] == old_audit["prompt_id"] and job["seed"] == old_audit["seed"]
                and job["workflow_sha256"] == old_audit["workflow_sha256"], f"Candidate hash or generation identity changed: {style}/{name}")
        raw_data = snapshot[old_audit["generated_face"]]
        require(hash_bytes(raw_data) == old_audit["generated_face_sha256"], f"Saved raw face changed: {style}/{name}")
        history = G.read_json(batch / "jobs" / f"{name}.history.json")
        require(history["status"]["status_str"] == "success"
                and history["status"]["completed"] is True
                and history["prompt"][1] == job["prompt_id"], f"Generation history is not a matching completed job: {style}/{name}")
        with Image.open(io.BytesIO(raw_data)) as image:
            require(image.format == "PNG" and image.width == image.height
                    and getattr(image, "n_frames", 1) == 1, f"Invalid raw face: {style}/{name}")
            face = image.convert("RGB")
        layer = original.convert("RGB")
        layer.paste(face.resize((x1 - x0, y1 - y0), Image.Resampling.LANCZOS), (x0, y0))
        combined = Image.composite(layer, original.convert("RGB"), mask)
        combined.putalpha(original.getchannel("A"))
        after = np.asarray(combined)
        changed_pixels = int(np.count_nonzero(np.any(before != after, axis=2)))
        require(np.array_equal(before[..., 3], after[..., 3])
                and np.array_equal(before[mask_array == 0], after[mask_array == 0]) and changed_pixels > 0,
                f"Protected pixels, alpha or nonempty edit validation failed: {style}/{name}")
        data = png_bytes(combined)
        replacement[f"sprites/{name}.png"] = data
        audit = copy.deepcopy(old_audit)
        audit.update(sha256=hash_bytes(data), mask_sha256=mask_hash, changed_pixels=changed_pixels,
                     alpha_exact=True, outside_feature_mask_exact=True, visual_review_required=True,
                     compositing_revision=revision, recomposed_at=changed_at)
        replacement[f"audit/{name}.json"] = encoded_json(audit)
        job.update(output_sha256=audit["sha256"], compositing_revision=revision, recomposed_at=changed_at)
        replacement[f"jobs/{name}.job.json"] = encoded_json(job)
        new_assets.append(audit)
    new_jobs.update(compositing_revision=revision, recomposed_at=changed_at,
                    review_status="candidate_visual_review_required")
    new_manifest.update(assets=new_assets, compositing_revision=revision,
                        recomposed_at=changed_at, status="candidate_visual_review_required")
    status["review_status"] = "candidate_visual_review_required"
    replacement.update({"jobs.json": encoded_json(new_jobs), "manifest.json": encoded_json(new_manifest),
                        "status.json": encoded_json(status)})
    # Render previews in an isolated temporary tree, before changing the batch.
    with tempfile.TemporaryDirectory(prefix="expression-recompose-") as temporary:
        stage = Path(temporary)
        (stage / "references").mkdir()
        (stage / "references/source.png").write_bytes(snapshot["references/source.png"])
        (stage / "sprites").mkdir()
        for name in expected_names:
            (stage / f"sprites/{name}.png").write_bytes(replacement[f"sprites/{name}.png"])
        G.preview(stage, new_jobs)
        for filename in ("expression-preview.png", "desktop-preview.png"):
            replacement[filename] = (stage / filename).read_bytes()
    white = Image.new("RGBA", original.size, "white")
    white.alpha_composite(original)
    tint = Image.new("RGBA", original.size, (255, 40, 40, 0))
    tint.putalpha(mask.point(lambda value: value // 3))
    white.alpha_composite(tint)
    replacement["references/mask-preview.png"] = png_bytes(white.crop(tuple(profile["crop"])).convert("RGB"))
    return {"batch": batch, "style": style, "snapshot": snapshot, "replacement": replacement}


def prepare_plan(batches, profiles_path, revision):
    require(re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,79}", revision), "Invalid revision name")
    profiles_path = G.inside(profiles_path, G.ROOT)
    proposed = G.read_json(profiles_path)
    config_path = G.CONFIG / "profiles.json"
    old_config = config_path.read_bytes()
    current = json.loads(old_config)
    require(set(proposed) == set(current) == set(G.STYLES), "Supply exactly all three style profiles")
    for style in G.STYLES:
        require(set(proposed[style]) == set(current[style]), f"Profile fields changed: {style}")
        for key in current[style]:
            if key not in ("eye_polygons", "mouth_ellipse", "review_note"):
                require(proposed[style][key] == current[style][key], f"Only facial mask shapes may change: {style}/{key}")
        G.source_image(proposed[style])
    expected_names = set(G.read_json(G.CONFIG / "catalog.json"))
    require(len(expected_names) == 17 and 1 <= len(batches) <= 3,
            "Supply one to three complete 17-expression batches")
    plans = []
    for batch in batches:
        style = G.read_json(G.inside(batch, G.ROOT / "output/character-resources") / "jobs.json")["style"]
        require(style in G.STYLES, "Unknown batch style")
        plans.append(prepare_batch(batch, proposed[style], current[style], revision, expected_names))
    selected = {plan["style"] for plan in plans}
    require(len(selected) == len(plans), "Provide at most one batch for each style")
    updated = copy.deepcopy(current)
    for style in selected:
        updated[style] = proposed[style]
    return plans, config_path, old_config, encoded_json(updated)


def atomic_write(path, data):
    temporary = path.with_name(path.name + ".recompose.tmp")
    with temporary.open("xb") as stream:
        stream.write(data)
    temporary.replace(path)


def apply_plan(plans, config_path, old_config, new_config, revision):
    require(config_path.read_bytes() == old_config, "Profiles changed during preflight")
    for plan in plans:
        require(snapshot_batch(plan["batch"]) == plan["snapshot"], "Batch changed during preflight")
    # Finish and hash-verify every backup before replacing any current evidence.
    for plan in plans:
        backup = plan["batch"] / "revisions" / revision
        backup.mkdir(parents=True, exist_ok=False)
        for relative, data in plan["snapshot"].items():
            target = G.inside(backup / relative, backup)
            target.parent.mkdir(parents=True, exist_ok=True)
            with target.open("xb") as stream:
                stream.write(data)
            require(G.sha(target) == hash_bytes(data), f"Backup verification failed: {target}")
        (backup / "profiles.before.json").write_bytes(old_config)
        (backup / "profiles.proposed.json").write_bytes(new_config)
        (backup / "revision.json").write_bytes(encoded_json({
            "schema_version": 1, "revision": revision, "backed_up_at": G.now(),
            "style": plan["style"], "status": "backup_complete",
            "files": {name: hash_bytes(data) for name, data in plan["snapshot"].items()}}))
    no_generator_process()
    try:
        for plan in plans:
            for relative, data in plan["replacement"].items():
                atomic_write(G.inside(plan["batch"] / relative, plan["batch"]), data)
            # Old review survives in revisions, but cannot approve revised pixels.
            (plan["batch"] / "visual-review.json").unlink(missing_ok=True)
        atomic_write(config_path, new_config)
    except Exception:
        for plan in plans:
            for relative in set(plan["replacement"]) | {"visual-review.json"}:
                target = G.inside(plan["batch"] / relative, plan["batch"])
                target.with_name(target.name + ".recompose.tmp").unlink(missing_ok=True)
                if relative in plan["snapshot"]:
                    atomic_write(target, plan["snapshot"][relative])
                else:
                    target.unlink(missing_ok=True)
        config_path.with_name(config_path.name + ".recompose.tmp").unlink(missing_ok=True)
        atomic_write(config_path, old_config)
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--batch", nargs="+", type=Path, required=True)
    parser.add_argument("--profiles", type=Path, required=True, help="Proposed complete three-style profiles.json")
    parser.add_argument("--revision", required=True, help="Unique evidence backup directory name")
    parser.add_argument("--apply", action="store_true", help="Back up evidence and replace only candidate composites and mask profiles")
    args = parser.parse_args()
    try:
        with G.exclusive_operation():
            no_generator_process()
            plan, config, old, new = prepare_plan(args.batch, args.profiles, args.revision)
            if args.apply:
                apply_plan(plan, config, old, new, args.revision)
    except (OSError, RuntimeError, ValueError, KeyError, TypeError, psutil.Error) as error:
        parser.exit(1, f"Recomposition rejected: {error}\n")
    print(json.dumps({"mode": "recomposed" if args.apply else "checked", "revision": args.revision,
                      "styles": [item["style"] for item in plan], "sprites": len(plan) * 17,
                      "inference_jobs_submitted": 0, "visual_review_required": True}, ensure_ascii=False))


if __name__ == "__main__":
    main()
