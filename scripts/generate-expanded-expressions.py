"""Prepare, resume and collect local ComfyUI expression candidates.

Uses the installed Qwen workflow. Preparation never submits a generation job;
collection never installs candidates into assets/characters.
"""
from __future__ import annotations

import argparse
import contextlib
import datetime as dt
import hashlib
import json
import os
import re
import shutil
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / "build/comfyui-validation"
CONFIG = ROOT / "docs/comfyui-expressions-v2"
TEMPLATE = ROOT / "docs/comfyui-cream-knit/qwen_expression_edit.api.json"
STYLES = ("cream_knit", "winter", "christmas")


@contextlib.contextmanager
def exclusive_operation():
    """Serialize generation, collection and offline recomposition in this project."""
    lock_path = ROOT / "output/character-resources/.expressions-v2-operation.lock"
    lock_path.parent.mkdir(parents=True, exist_ok=True)
    with lock_path.open("a+b") as lock:
        if lock.tell() == 0:
            lock.write(b"\0")
            lock.flush()
        lock.seek(0)
        if os.name == "nt":
            import msvcrt
            try:
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError as error:
                raise RuntimeError("Another expression prepare/submit/collect/recompose operation is running") from error
            try:
                yield
            finally:
                lock.seek(0)
                msvcrt.locking(lock.fileno(), msvcrt.LK_UNLCK, 1)
        else:
            import fcntl
            try:
                fcntl.flock(lock.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            except OSError as error:
                raise RuntimeError("Another expression operation is running") from error
            try:
                yield
            finally:
                fcntl.flock(lock.fileno(), fcntl.LOCK_UN)


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def write_json(path, data):
    temporary = path.with_suffix(path.suffix + ".tmp")
    temporary.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    temporary.replace(path)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def now():
    return dt.datetime.now(dt.timezone.utc).isoformat()


def inside(path, root):
    resolved = path.resolve()
    if not resolved.is_relative_to(root.resolve()):
        raise ValueError(f"Path escaped {root}: {path}")
    return resolved


def local_url(url):
    parsed = urllib.parse.urlsplit(url)
    if (parsed.scheme != "http" or parsed.hostname not in ("127.0.0.1", "localhost", "::1")
            or parsed.username or parsed.password or parsed.query or parsed.fragment
            or parsed.path not in ("", "/")):
        raise ValueError("Use a local ComfyUI HTTP address without credentials or a path")
    return url.rstrip("/")


def request(url, route, body=None):
    payload = None if body is None else json.dumps(body).encode("utf-8")
    req = urllib.request.Request(local_url(url) + route, payload, {"Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=30) as response:
            return json.load(response)
    except urllib.error.HTTPError as error:
        raise RuntimeError(error.read().decode("utf-8", errors="replace")) from error


def selected_names(names, available):
    selected = list(dict.fromkeys(names or available))
    unknown = set(selected) - set(available)
    if unknown:
        raise ValueError("Unknown expression(s): " + ", ".join(sorted(unknown)))
    return selected


def feature_mask(profile, size):
    mask = Image.new("L", size, 0)
    draw = ImageDraw.Draw(mask)
    for polygon in profile["eye_polygons"]:
        draw.polygon([tuple(point) for point in polygon], fill=255)
    draw.ellipse(profile["mouth_ellipse"], fill=255)
    return mask.filter(ImageFilter.GaussianBlur(profile["feather_px"]))


def source_image(profile):
    source = inside(ROOT / profile["source"], ROOT / "assets/characters")
    if sha(source) != profile["source_sha256"]:
        raise ValueError(f"Reference sprite changed: {source}")
    with Image.open(source) as image:
        if image.size != (1024, 1536) or image.mode != "RGBA":
            raise ValueError("Expected an original 1024x1536 RGBA sprite")
        original = image.copy()
    return source, original


def make_prompt(profile, expression):
    return (
        "Edit only the facial expression of this same illustrated adult character. "
        + expression + " Keep exact character identity, eye positions and proportions, head position, "
        "head angle, facial outline, nose, brown hair and bangs, skin tone, "
        + profile["clothing_description"] + ", body pose, framing, lighting and illustration style. "
        "Do not move or resize any body part. Preserve every detail outside the eyes, eyebrows and mouth. "
        "Keep eyebrow motion small and close to the original eyebrows. Do not change cheeks or face shape. "
        "Same square input composition with a plain white background. No captions, symbols, logos or watermarks."
    )


def prepare(args):
    catalog = read_json(CONFIG / "catalog.json")
    profiles = read_json(CONFIG / "profiles.json")
    names = selected_names(args.names, catalog)
    batch = args.batch or dt.datetime.now().strftime("%Y%m%d_%H%M%S_") + uuid.uuid4().hex[:6]
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,79}", batch):
        raise ValueError("Batch names must use 1-80 ASCII letters, digits, underscores or hyphens")
    if args.seed < 0 or args.seed + 300 >= 2**64:
        raise ValueError("Seed must fit an unsigned 64-bit integer including per-job offsets")
    url = local_url(args.url)
    for style in dict.fromkeys(args.style):
        profile = profiles[style]
        source, original = source_image(profile)
        output = inside(ROOT / f"output/character-resources/{style}_expressions_v2/batches/{batch}", ROOT / "output")
        if output.exists():
            raise ValueError(f"Batch already exists; resume its jobs.json or choose a new --batch: {output}")
        for folder in ("sprites", "audit", "jobs", "references"):
            (output / folder).mkdir(parents=True, exist_ok=False)
        shutil.copyfile(source, output / "references/source.png")
        mask = feature_mask(profile, original.size)
        mask.save(output / "references/feature-mask.png")
        white = Image.new("RGBA", original.size, "white")
        white.alpha_composite(original)
        face = white.crop(tuple(profile["crop"])).convert("RGB")
        face.save(output / "references/face.png")
        overlay = white.copy()
        tint = Image.new("RGBA", original.size, (255, 40, 40, 0))
        tint.putalpha(mask.point(lambda value: value // 3))
        overlay.alpha_composite(tint)
        overlay.crop(tuple(profile["crop"])).convert("RGB").save(output / "references/mask-preview.png")
        input_relative = f"expressions_v2/{style}/{batch}/face.png"
        input_path = inside(RUNTIME / "input" / input_relative, RUNTIME / "input")
        input_path.parent.mkdir(parents=True, exist_ok=False)
        shutil.copyfile(output / "references/face.png", input_path)
        manifest = {
            "schema_version": 1, "created_at": now(), "style": style, "batch": batch,
            "profile": profile, "source_sha256": sha(source), "url": url,
            "input": input_relative, "input_sha256": sha(input_path),
            "mask_sha256": sha(output / "references/feature-mask.png"),
            "template_sha256": sha(TEMPLATE), "jobs": [],
            "review_status": "candidate_visual_review_required",
        }
        for name in names:
            entry = catalog[name]
            seed = args.seed + STYLES.index(style) * 100 + list(catalog).index(name)
            graph = read_json(TEMPLATE)
            graph["1"]["inputs"]["image"] = input_relative
            graph["9"]["inputs"]["prompt"] = make_prompt(profile, entry["prompt"])
            graph["14"]["inputs"]["seed"] = seed
            prefix = f"expressions_v2/{style}/{batch}/{name}"
            graph["16"]["inputs"]["filename_prefix"] = prefix
            graph_path = output / "jobs" / f"{name}.api.json"
            write_json(graph_path, graph)
            (output / "jobs" / f"{name}.txt").write_text(graph["9"]["inputs"]["prompt"] + "\n", encoding="utf-8")
            manifest["jobs"].append({
                "name": name, "label": entry["label"], "seed": seed, "status": "prepared",
                "prompt_id": str(uuid.uuid4()), "workflow": f"jobs/{name}.api.json",
                "workflow_sha256": sha(graph_path), "output_prefix": prefix,
            })
        write_json(output / "jobs.json", manifest)
        print(json.dumps({"prepared": str(output / "jobs.json"), "count": len(names)}, ensure_ascii=False), flush=True)


def load_manifest(path):
    path = inside(path, ROOT / "output/character-resources")
    manifest = read_json(path)
    style, batch = manifest["style"], manifest["batch"]
    if style not in STYLES or not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,79}", batch):
        raise ValueError("Invalid manifest style or batch")
    expected = (ROOT / f"output/character-resources/{style}_expressions_v2/batches/{batch}/jobs.json").resolve()
    if path != expected:
        raise ValueError("Manifest is not in its recorded batch directory")
    local_url(manifest["url"])
    if manifest["profile"]["source_sha256"] != manifest["source_sha256"]:
        raise ValueError("Profile and batch reference hashes disagree")
    source_image(manifest["profile"])
    if sha(path.parent / "references/source.png") != manifest["source_sha256"]:
        raise ValueError("Saved reference changed")
    if sha(path.parent / "references/feature-mask.png") != manifest["mask_sha256"]:
        raise ValueError("Saved feature mask changed")
    catalog = read_json(CONFIG / "catalog.json")
    names = [job["name"] for job in manifest["jobs"]]
    if len(names) != len(set(names)) or set(names) - set(catalog):
        raise ValueError("Manifest has duplicate or unknown expressions")
    for job in manifest["jobs"]:
        uuid.UUID(job["prompt_id"])
        expected_prefix = f"expressions_v2/{style}/{batch}/{job['name']}"
        graph_path = inside(path.parent / job["workflow"], path.parent / "jobs")
        if sha(graph_path) != job["workflow_sha256"] or job["output_prefix"] != expected_prefix:
            raise ValueError("Workflow or output prefix changed after preparation")
    return path, manifest


def save_job_state(path, manifest, job, state, **fields):
    job.update(status=state, updated_at=now(), **fields)
    write_json(path, manifest)
    write_json(path.parent / "jobs" / f"{job['name']}.job.json", job)


def submit(path, names):
    path, manifest = load_manifest(path)
    wanted = selected_names(names, [job["name"] for job in manifest["jobs"]])
    input_path = inside(RUNTIME / "input" / manifest["input"], RUNTIME / "input")
    if sha(input_path) != manifest["input_sha256"]:
        raise ValueError("ComfyUI input changed after preparation")
    for job in manifest["jobs"]:
        if job["name"] not in wanted or job["status"] in ("submitted", "collected", "generation_failed"):
            continue
        if job["status"] in ("submitting", "submission_uncertain"):
            history = request(manifest["url"], "/history/" + job["prompt_id"])
            queue = request(manifest["url"], "/queue")
            queued = any(row[1] == job["prompt_id"] for key in ("queue_running", "queue_pending") for row in queue.get(key, []))
            if job["prompt_id"] in history or queued:
                save_job_state(path, manifest, job, "submitted", recovered=True)
                print("Recovered " + job["name"], flush=True)
                continue
            raise RuntimeError(f"Submission outcome unknown for {job['name']}; no automatic retry. Check this prompt ID in ComfyUI: {job['prompt_id']}")
        if job["status"] != "prepared":
            continue
        graph = read_json(path.parent / job["workflow"])
        save_job_state(path, manifest, job, "submitting", submitted_at=now())
        try:
            result = request(manifest["url"], "/prompt", {
                "prompt": graph, "prompt_id": job["prompt_id"],
                "client_id": "aifriends-expanded-expressions",
                "extra_data": {"expression_batch": manifest["batch"], "expression_style": manifest["style"], "expression_name": job["name"]},
            })
        except (OSError, RuntimeError, ValueError) as error:
            save_job_state(path, manifest, job, "submission_uncertain", submission_error=str(error))
            raise
        if result.get("prompt_id") != job["prompt_id"]:
            save_job_state(path, manifest, job, "submission_uncertain", response=result)
            raise RuntimeError("Server did not preserve the prepared prompt ID")
        save_job_state(path, manifest, job, "submitted", queue_number=result.get("number"))
        print("Queued " + manifest["style"] + "/" + job["name"], flush=True)


def output_image(saved, job):
    if saved.get("type") != "output":
        raise ValueError("Expected a persistent ComfyUI output image")
    filename = saved["filename"]
    if Path(filename).name != filename or "/" in filename or "\\" in filename or not filename.endswith(".png"):
        raise ValueError("Invalid ComfyUI result filename")
    candidate = inside(RUNTIME / "output" / saved["subfolder"] / filename, RUNTIME / "output")
    prefix = RUNTIME / "output" / job["output_prefix"]
    if candidate.parent != prefix.parent.resolve() or not filename.startswith(prefix.name + "_"):
        raise ValueError("ComfyUI result does not belong to this expression batch")
    return candidate


def composite(path, manifest, job, entry):
    output = path.parent
    source, original = source_image(manifest["profile"])
    images = entry.get("outputs", {}).get("16", {}).get("images", [])
    if len(images) != 1:
        raise ValueError("Expected exactly one face result from SaveImage node 16")
    edited_path = output_image(images[0], job)
    with Image.open(edited_path) as edited:
        if edited.format != "PNG" or edited.width != edited.height or getattr(edited, "n_frames", 1) != 1:
            raise ValueError("Expected one square PNG face result")
        face = edited.convert("RGB")
    mask = Image.open(output / "references/feature-mask.png").convert("L")
    x0, y0, x1, y1 = manifest["profile"]["crop"]
    layer = original.convert("RGB")
    layer.paste(face.resize((x1 - x0, y1 - y0), Image.Resampling.LANCZOS), (x0, y0))
    combined = Image.composite(layer, original.convert("RGB"), mask)
    combined.putalpha(original.getchannel("A"))
    before, after, mask_array = np.asarray(original), np.asarray(combined), np.asarray(mask)
    alpha_exact = bool(np.array_equal(before[..., 3], after[..., 3]))
    outside_exact = bool(np.array_equal(before[mask_array == 0], after[mask_array == 0]))
    changed_pixels = int(np.count_nonzero(np.any(before != after, axis=2)))
    if not alpha_exact or not outside_exact or changed_pixels == 0:
        raise ValueError("Composite failed alpha, protected pixel or non-empty edit checks")
    target = output / "sprites" / f"{job['name']}.png"
    if target.exists():
        with Image.open(target) as existing:
            if not np.array_equal(np.asarray(existing.convert("RGBA")), after):
                raise ValueError("Existing candidate differs; use a new batch instead of overwriting")
    else:
        temporary = target.with_suffix(".tmp.png")
        combined.save(temporary)
        temporary.replace(target)
    raw = output / "references" / f"{job['name']}_generated.png"
    if raw.exists() and sha(raw) != sha(edited_path):
        raise ValueError("Existing raw face differs from the recorded ComfyUI result")
    if not raw.exists():
        shutil.copyfile(edited_path, raw)
    audit = {
        "name": job["name"], "label": job["label"], "file": f"sprites/{job['name']}.png",
        "sha256": sha(target), "source": str(source.relative_to(ROOT)).replace("\\", "/"),
        "source_sha256": manifest["source_sha256"], "prompt_id": job["prompt_id"], "seed": job["seed"],
        "workflow": job["workflow"], "workflow_sha256": job["workflow_sha256"],
        "generated_face": str(raw.relative_to(output)).replace("\\", "/"), "generated_face_sha256": sha(raw),
        "size": list(combined.size), "alpha_exact": alpha_exact, "outside_feature_mask_exact": outside_exact,
        "changed_pixels": changed_pixels, "mask": "references/feature-mask.png", "mask_sha256": manifest["mask_sha256"],
        "visual_review_required": True,
    }
    write_json(output / "audit" / f"{job['name']}.json", audit)
    save_job_state(path, manifest, job, "collected", output_sha256=audit["sha256"], collected_at=now())
    print("Collected " + manifest["style"] + "/" + job["name"], flush=True)


def preview(output, manifest):
    entries = [("source", "原始待机", output / "references/source.png")]
    entries += [(job["name"], job["label"], output / "sprites" / f"{job['name']}.png") for job in manifest["jobs"]]
    font_path = Path("C:/Windows/Fonts/msyh.ttc")
    font = ImageFont.truetype(str(font_path), 21) if font_path.exists() else ImageFont.load_default()
    small = ImageFont.truetype(str(font_path), 16) if font_path.exists() else ImageFont.load_default()
    for full_body, filename in ((False, "expression-preview.png"), (True, "desktop-preview.png")):
        width, height = (256, 354) if full_body else (320, 320)
        board = Image.new("RGB", (width * 4, 65 + ((len(entries) + 3) // 4) * height), "#eee7df")
        draw = ImageDraw.Draw(board)
        draw.text((20, 18), manifest["profile"]["label"] + " · 新表情候选（待审核）", font=font, fill="#543d32")
        for index, (name, label, image_path) in enumerate(entries):
            x, y = index % 4 * width, 65 + index // 4 * height
            draw.rectangle((x + 7, y, x + width - 7, y + height - 8), fill="#ffffff")
            if image_path.exists():
                with Image.open(image_path) as source:
                    image = source.convert("RGBA")
                if not full_body:
                    image = image.crop((320, 115, 704, 435))
                image.thumbnail((192, 288) if full_body else (288, 256), Image.Resampling.LANCZOS)
                board.paste(image, (x + (width - image.width) // 2, y + 8), image)
            else:
                draw.text((x + 22, y + 100), "待生成", font=font, fill="#888888")
            draw.text((x + 15, y + height - 57), label, font=font, fill="#543d32")
            draw.text((x + 15, y + height - 29), name, font=small, fill="#75665e")
        board.save(output / filename)


def collect_once(path, names):
    path, manifest = load_manifest(path)
    wanted = selected_names(names, [job["name"] for job in manifest["jobs"]])
    output = path.parent
    for job in manifest["jobs"]:
        if job["name"] not in wanted or job["status"] in ("prepared", "generation_failed"):
            continue
        if job["status"] == "collected":
            audit = read_json(output / "audit" / f"{job['name']}.json")
            if sha(output / "sprites" / f"{job['name']}.png") != audit["sha256"]:
                raise ValueError("Collected sprite changed: " + job["name"])
            continue
        history_path = output / "jobs" / f"{job['name']}.history.json"
        entry = read_json(history_path) if history_path.exists() else request(manifest["url"], "/history/" + job["prompt_id"]).get(job["prompt_id"])
        if not entry:
            continue
        status = entry.get("status", {})
        if not status.get("completed") and status.get("status_str") != "error":
            continue
        write_json(history_path, entry)
        if status.get("status_str") != "success":
            save_job_state(path, manifest, job, "generation_failed", generation_status=status)
            continue
        composite(path, manifest, job, entry)
    status = {state: [job["name"] for job in manifest["jobs"] if job["status"] == state]
              for state in ("prepared", "submitting", "submission_uncertain", "submitted", "collected", "generation_failed")}
    status["review_status"] = "candidate_visual_review_required"
    write_json(output / "status.json", status)
    assets = [read_json(output / "audit" / f"{job['name']}.json") for job in manifest["jobs"] if job["status"] == "collected"]
    write_json(output / "manifest.json", {
        "schema_version": 1, "style": manifest["style"], "appearance_id": manifest["profile"]["appearance_id"],
        "batch": manifest["batch"], "status": "candidate_visual_review_required", "source_sha256": manifest["source_sha256"],
        "expected_names": [job["name"] for job in manifest["jobs"]], "complete": len(assets) == len(manifest["jobs"]),
        "generator": "local ComfyUI Qwen Image Edit 2511 INT8 + Lightning 4 steps", "assets": assets,
    })
    preview(output, manifest)
    print(json.dumps({"style": manifest["style"], **status}, ensure_ascii=False), flush=True)
    pending = any(job["name"] in wanted and job["status"] in ("submitting", "submission_uncertain", "submitted") for job in manifest["jobs"])
    return pending, bool(status["generation_failed"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    prepare_parser = commands.add_parser("prepare", help="Write inputs and immutable batch workflows; never queue jobs")
    prepare_parser.add_argument("--style", nargs="+", choices=STYLES, default=list(STYLES))
    prepare_parser.add_argument("--names", nargs="+")
    prepare_parser.add_argument("--batch")
    prepare_parser.add_argument("--seed", type=int, default=2026091701)
    prepare_parser.add_argument("--url", default="http://127.0.0.1:8190")
    for command in ("submit", "collect"):
        command_parser = commands.add_parser(command)
        command_parser.add_argument("--manifest", nargs="+", required=True, type=Path)
        command_parser.add_argument("--names", nargs="+")
        if command == "collect":
            command_parser.add_argument("--watch", action="store_true")
            command_parser.add_argument("--interval", type=float, default=8)
    args = parser.parse_args()
    with exclusive_operation():
        run(args)


def run(args):
    if args.command == "prepare":
        prepare(args)
    elif args.command == "submit":
        for path in args.manifest:
            submit(path, args.names)
    else:
        if args.interval < 1 or args.interval > 60:
            raise ValueError("--interval must be between 1 and 60 seconds")
        while True:
            results = [collect_once(path, args.names) for path in args.manifest]
            if any(failed for _, failed in results):
                raise SystemExit(1)
            if not args.watch or not any(pending for pending, _ in results):
                break
            time.sleep(args.interval)


if __name__ == "__main__":
    main()
