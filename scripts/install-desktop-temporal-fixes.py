"""Validate and incrementally install reviewed temporal128 source regenerations.

Dry run by default. --action is repeatable; --install explicitly adds verified
clips/<action>_stable.mp4 files and temporal128-fixes.json only. Original scene
videos, poster, avatar and manifest remain byte-identical. No GPU work, video
processing, application startup or settings changes are performed.
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SCENE = ROOT / "assets/scenes/realistic_reading_v1"
CANDIDATES = ROOT / "output/character-resources/desktop_life_pilot_v1/realistic"
PLAN = ROOT / "docs/comfyui-desktop-life/realistic-interactions/source-decode-fix/plan.json"
SPEC = importlib.util.spec_from_file_location("desktop_temporal_compare", Path(__file__).with_name("compare-desktop-temporal-decode.py"))
C = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(C)
ACTIONS = tuple(C.EXPECTED_FRAMES)
require, sha = C.require, C.sha


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def inside(path, parent):
    path = path.resolve()
    require(path.is_relative_to(parent.resolve()), f"Path escaped expected directory: {path}")
    return path


def relative(path):
    return path.resolve().relative_to(ROOT.resolve()).as_posix()


def original_scene():
    manifest_path = SCENE / "manifest.json"
    manifest = read(manifest_path)
    require(manifest.get("schema_version") == 1 and manifest.get("scene_id") == "realistic_reading_v1",
            "Unexpected original scene index")
    require((manifest.get("width"), manifest.get("height")) == (1024, 576), "Unexpected original canvas")
    entries = manifest.get("clips", [])
    require(len(entries) == len(ACTIONS) and {entry.get("action") for entry in entries} == set(ACTIONS),
            "Original scene index must contain exactly the eight known actions")
    records, protected = {}, {manifest_path: sha(manifest_path)}
    for name in ("poster", "avatar"):
        require(manifest.get(name) == f"{name}.png", f"Unexpected {name} path")
        path = inside(SCENE / manifest[name], SCENE)
        require(sha(path) == manifest[f"{name}_sha256"], f"Original {name} changed")
        protected[path] = manifest[f"{name}_sha256"]
    for entry in entries:
        action = entry["action"]
        require(entry["file"] == f"clips/{action}.mp4" and entry["frames"] == C.EXPECTED_FRAMES[action]
                and entry["fps"] == 24, f"Unexpected original index entry: {action}")
        path = inside(SCENE / entry["file"], SCENE)
        require(sha(path) == entry["sha256"], f"Original clip changed: {action}")
        protected[path] = entry["sha256"]
        original_dir = inside(ROOT / entry["source_candidate"], CANDIDATES)
        review_path = original_dir / "qa/visual-review.json"
        require(sha(review_path) == entry["source_review_sha256"], f"Original visual review changed: {action}")
        protected[review_path] = entry["source_review_sha256"]
        records[action] = entry
    plans = read(PLAN)
    require(isinstance(plans, list) and len(plans) == len(ACTIONS)
            and {item.get("action") for item in plans} == set(ACTIONS), "Unexpected generation plan")
    return manifest, records, {item["action"]: item for item in plans}, protected


def verify_workflow(action, entry, plan, candidate, job):
    original_dir = inside(ROOT / entry["source_candidate"], CANDIDATES)
    original_job = read(original_dir / "job.json")
    original_workflow_path = original_dir / "workflow.api.json"
    workflow_path = candidate / "workflow.api.json"
    require(original_job["status"] == "complete" and original_job["sha256"] == entry["sha256"]
            and original_job["prompt_id"] == entry["prompt_id"], f"Original generation record changed: {action}")
    require(sha(original_workflow_path) == original_job["workflow_sha256"] == entry["workflow_sha256"],
            f"Original workflow fingerprint changed: {action}")
    require(sha(workflow_path) == job["workflow_sha256"], f"Candidate workflow fingerprint changed: {action}")
    require(plan["new_generation"] is True and plan["candidate"] == candidate.name
            and plan["original_clip"] == entry["file"] and plan["original_sha256"] == entry["sha256"]
            and inside(ROOT / plan["original_candidate"], CANDIDATES) == original_dir
            and inside(ROOT / plan["original_workflow"], CANDIDATES) == original_workflow_path.resolve()
            and inside(ROOT / plan["job"], CANDIDATES) == (candidate / "job.json").resolve()
            and plan["frames"] == entry["frames"], f"Generation plan mismatch: {action}")
    require(job["inputs"] == original_job["inputs"] and bool(job["inputs"]), f"Input fingerprints changed: {action}")
    for source in job["inputs"]:
        require(sha(inside(ROOT / source["path"], ROOT)) == source["sha256"], f"Input bytes changed: {action}")
    original, workflow = read(original_workflow_path), read(workflow_path)
    require(original["10"]["class_type"] == workflow["10"]["class_type"] == "VAEDecodeTiled"
            and original["13"]["class_type"] == workflow["13"]["class_type"] == "SaveVideo",
            "Unexpected source decode or output node")
    require(original["10"]["inputs"]["temporal_size"] == 32
            and workflow["10"]["inputs"]["temporal_size"] == 128, "Expected source temporal_size 32 -> 128")
    require(workflow["13"]["inputs"]["filename_prefix"] == f"desktop_life_pilot_v1/realistic/{candidate.name}/result",
            "Unexpected candidate output location")
    require(workflow["9"]["inputs"]["seed"] == plan["seed"]
            and workflow["8"]["inputs"]["length"] == entry["frames"], "Generation seed or length changed")
    normalized = copy.deepcopy(workflow)
    normalized["10"]["inputs"]["temporal_size"] = 32
    normalized["13"]["inputs"]["filename_prefix"] = original["13"]["inputs"]["filename_prefix"]
    require(normalized == original, "Only temporal_size and SaveVideo filename_prefix may change")
    require(job["prompt_id"] and job["prompt_id"] != original_job["prompt_id"], "Expected a new generation job")


def validate_candidate(action, entry, plan):
    candidate = inside(CANDIDATES / f"{action}_t128_v1", CANDIDATES)
    job_path = candidate / "job.json"
    job = read(job_path)
    require(job.get("status") == "complete", f"Candidate job is not complete: {action}")
    require(job.get("kind") == "video" and job.get("style") == "realistic"
            and job.get("name") == candidate.name and job.get("generator") == "local ComfyUI"
            and job.get("file") == "sample.mp4" and job.get("output_node") == "13"
            and job.get("output_subfolder") == f"desktop_life_pilot_v1/realistic/{candidate.name}",
            f"Unexpected generation record: {action}")
    source = inside(candidate / "sample.mp4", candidate)
    digest = sha(source)
    require(digest == job["sha256"] and digest != entry["sha256"], f"Candidate video fingerprint mismatch: {action}")
    verify_workflow(action, entry, plan, candidate, job)
    raw_output = inside(ROOT / job["comfy_output"], ROOT / "build/comfyui-validation/output" / job["output_subfolder"])
    require(raw_output.suffix.lower() == ".mp4" and sha(raw_output) == digest,
            "Candidate must be byte-identical to the ComfyUI source output; postprocessing is not accepted")
    report_path, review_path = candidate / "qa/temporal-comparison.json", candidate / "qa/visual-review.json"
    report, review = read(report_path), read(review_path)
    require(report.get("schema_version") == C.SCHEMA_VERSION and report.get("quantitative_pass") is True
            and report.get("analysis_script_sha256") == sha(Path(C.__file__)), f"Missing or outdated quantitative pass: {action}")
    require(report["original"]["sha256"] == entry["sha256"] and report["candidate"]["sha256"] == digest,
            f"Comparison fingerprints do not match: {action}")
    # Recompute rather than trusting a hand-edited pass flag or copied report.
    fresh, _, _ = C.compare_videos(SCENE / entry["file"], source, report["label"])
    require(fresh == report and fresh["quantitative_pass"], f"Quantitative report does not match fresh decode: {action}")
    require(review.get("action") == action and review.get("video_sha256") == digest
            and review.get("status") == "assistant_reviewed_candidate"
            and str(review.get("decision", "")).startswith("usable_"), f"Matching direct visual review is required: {action}")
    require(review.get("frames") == entry["frames"] and fresh["candidate"]["decoded_frame_count"] == entry["frames"],
            f"Visual review or candidate frame count mismatch: {action}")
    require(isinstance(review.get("limits"), list) and isinstance(review.get("observed_motion"), str),
            f"Visual review must describe observed motion and limitations: {action}")
    record = {"action": action, "file": f"clips/{action}_stable.mp4", "sha256": digest,
              "original_file": entry["file"], "original_sha256": entry["sha256"],
              "new_generation": True, "temporal_size": 128, "prompt_id": job["prompt_id"],
              "candidate_job_id": job["prompt_id"], "source_candidate": relative(candidate),
              "job_sha256": sha(job_path), "workflow": relative(candidate / "workflow.api.json"),
              "workflow_sha256": job["workflow_sha256"], "inputs": job["inputs"],
              "comparison": relative(report_path), "comparison_sha256": sha(report_path),
              "visual_review": relative(review_path), "visual_review_sha256": sha(review_path),
              "user_acceptance": "待用户验收", "observed_motion": review["observed_motion"],
              "decoded_format": {key: fresh["candidate"][key] for key in
                                 ("codec", "pixel_format", "width", "height", "fps", "audio_track_count",
                                  "decoded_frame_count", "duration_seconds")},
              "limits": review["limits"] + ["Different gesture clips remain separate generations; no seamless transition or loop is claimed."]}
    return source, record


def protected_unchanged(protected):
    for path, digest in protected.items():
        require(sha(path) == digest, f"Protected original changed during validation: {path}")


def install(actions, write):
    manifest, originals, plans, protected = original_scene()
    index_path = SCENE / "temporal128-fixes.json"
    existing = {}
    if index_path.exists():
        index = read(index_path)
        require(index.get("schema_version") == 1 and index.get("scene_id") == manifest["scene_id"]
                and index.get("new_generation") is True and index.get("temporal_size") == 128,
                "Unexpected temporal128 scene index")
        require(index.get("original_clips") == {action: originals[action]["sha256"] for action in ACTIONS}
                and index.get("poster_sha256") == manifest["poster_sha256"]
                and index.get("avatar_sha256") == manifest["avatar_sha256"], "Original assets differ from temporal128 index")
        for record in index.get("clips", []):
            action = record.get("action")
            require(action in ACTIONS and action not in existing and record.get("file") == f"clips/{action}_stable.mp4"
                    and record.get("original_sha256") == originals[action]["sha256"]
                    and record.get("new_generation") is True and record.get("temporal_size") == 128,
                    "Unexpected installed temporal128 record")
            require(sha(inside(SCENE / record["file"], SCENE)) == record["sha256"], f"Installed stable video changed: {action}")
            existing[action] = record
        expected_missing = [action for action in ACTIONS if action not in existing]
        require(index.get("missing_actions") == expected_missing
                and index.get("status") == ("partial" if expected_missing else "complete"), "Inconsistent temporal128 index status")
    # Retained entries must still have the same verified generation and review
    # evidence; a plausible-looking existing index is not itself provenance.
    validated = {action: validate_candidate(action, originals[action], plans[action])
                 for action in ACTIONS if action in actions or action in existing}
    for action, record in existing.items():
        require(validated[action][1] == record, f"Unexpected or changed installed temporal128 evidence: {action}")
    for action, (source, record) in validated.items():
        require(action not in existing or existing[action]["sha256"] == record["sha256"],
                f"Refusing to replace a different stable clip: {action}")
        target = inside(SCENE / record["file"], SCENE)
        require(not target.exists() or sha(target) == record["sha256"], f"Different stable file already exists: {target}")
        existing[action] = record
    for path in (SCENE / "clips").glob("*_stable.mp4"):
        require(path.name in {record["file"].split("/")[-1] for record in existing.values()},
                f"Unindexed stable video: {path}")
    missing = [action for action in ACTIONS if action not in existing]
    index = {"schema_version": 1, "scene_id": manifest["scene_id"], "status": "partial" if missing else "complete",
             "new_generation": True, "temporal_size": 128, "user_acceptance": "待用户验收",
             "original_manifest_sha256": protected[SCENE / "manifest.json"],
             "original_clips": {action: originals[action]["sha256"] for action in ACTIONS},
             "poster_sha256": manifest["poster_sha256"], "avatar_sha256": manifest["avatar_sha256"],
             "missing_actions": missing, "clips": [existing[action] for action in ACTIONS if action in existing],
             "limits": ["Quantitative checks and assistant visual review do not constitute user acceptance.",
                        "Different gestures and clip endpoints are not guaranteed seamless.",
                        "Only source temporal128 regeneration is installed; no exposure or color postprocessing is permitted."]}
    protected_unchanged(protected)
    if write:
        for source, record in validated.values():
            target = SCENE / record["file"]
            if not target.exists():
                # Exclusive creation prevents replacement if another process creates the target.
                data = source.read_bytes()
                require(hashlib.sha256(data).hexdigest() == record["sha256"], "Candidate changed after validation")
                with target.open("xb") as output:
                    output.write(data)
        protected_unchanged(protected)
        payload = json.dumps(index, ensure_ascii=False, indent=2) + "\n"
        if not index_path.exists() or index_path.read_text(encoding="utf-8") != payload:
            temporary = None
            try:
                with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=SCENE,
                                                 prefix=".temporal128-fixes-", suffix=".tmp", delete=False) as output:
                    temporary = Path(output.name)
                    output.write(payload)
                os.replace(temporary, index_path)
            finally:
                if temporary is not None:
                    temporary.unlink(missing_ok=True)
        protected_unchanged(protected)
    return {"installed": write, "status": index["status"], "requested_actions": list(actions),
            "installed_actions": [record["action"] for record in index["clips"]], "missing_actions": missing,
            "index": str(index_path), "original_assets_unchanged": True}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--action", action="append", choices=ACTIONS, required=True)
    parser.add_argument("--install", action="store_true")
    args = parser.parse_args()
    require(len(set(args.action)) == len(args.action), "Specify each action only once")
    print(json.dumps(install(args.action, args.install), ensure_ascii=False))


if __name__ == "__main__":
    main()
