"""Check reviewed Xiaomian sofa clips; install only with --install.

Example (paths are local project output files):
  python scripts/install-xiaomian-sofa-life.py --clip greet=output/.../sample.mp4 --poster output/.../qa/first-frame.png
Repeat --clip ACTION=FILE to include additional reviewed transitions.
Use --scene cartoon_xiaomian_sofa_v1 for the separately reviewed cartoon scene;
omitting --scene preserves the existing realistic scene default.

Each clip needs qa/visual-review.json beside it, with these exact fields:
  {"scene_id":"realistic_xiaomian_sofa_v3", "action":"stand_cream",
   "from":"seated_cream", "to":"standing_cream", "video_sha256":"...",
   "decision":"usable_sofa_transition_candidate", "caption":""}
Use decision=usable_native_av_preview for greet (from/to seated_cream) or
greet_blue (from/to seated_blue). Both use the same desktop.greet interaction;
the initial poster still requires a cream seated first frame.
An empty caption and silent/quiet audio are valid. The source
image is verified against run.json.source_image/source_image_sha256, or against
review.input_image={"source":"output/.../first-frame.png","sha256":"..."}.
Input paths in JSON are absolute or relative to the project root.

The poster must exactly match a decoded first frame of a reviewed greet or
stand_cream clip. Existing different assets are refused, including same-action
revisions; retain them and create an explicitly reviewed revision separately.
No generation, re-encoding, user-setting changes, or application startup occurs.
"""
from __future__ import annotations

import argparse
import copy
from contextlib import contextmanager
from fractions import Fraction
import hashlib
import io
import json
import math
import os
from pathlib import Path
import shutil
import tempfile
import uuid

import av
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SCENE = "realistic_xiaomian_sofa_v3"
SCENE_PROFILES = {
    "realistic_xiaomian_sofa_v3": {"title": "真人小棉·奶油针织（小样）", "avatar_crop": (560, 24, 816, 280)},
    "cartoon_xiaomian_sofa_v1": {"title": "卡通小棉·沙发生活（小样）", "avatar_crop": (528, 8, 816, 296)},
}
DEST = ROOT / "assets/scenes" / SCENE
WIDTH, HEIGHT, FPS, AUDIO_RATE = 1024, 576, 24, 32000
MAX_SECONDS = 30
AVATAR_CROP = (560, 24, 816, 280)
SCENE_TITLE = SCENE_PROFILES[SCENE]["title"]
ACTIONS = {
    "greet": ("seated_cream", "seated_cream", "desktop.greet", "面对面打招呼"),
    "greet_blue": ("seated_blue", "seated_blue", "desktop.greet", "面对面打招呼"),
    "stand_cream": ("seated_cream", "standing_cream", "desktop.sofaStand", "从沙发站起来"),
    "sit_cream": ("standing_cream", "seated_cream", "desktop.sofaSit", "坐回沙发"),
    "leave_cream": ("standing_cream", "away_cream", "desktop.sofaLeave", "走出画面"),
    "return_cream": ("away_cream", "standing_cream", "desktop.sofaReturn", "走回沙发前"),
    "change_blue": ("away_cream", "standing_blue", "desktop.sofaChange", "换好蓝色上衣走回来"),
    "sit_blue": ("standing_blue", "seated_blue", "desktop.sofaSit", "坐回沙发"),
    "stand_blue": ("seated_blue", "standing_blue", "desktop.sofaStand", "从沙发站起来"),
    "leave_blue": ("standing_blue", "away_blue", "desktop.sofaLeave", "走出画面"),
    "return_blue": ("away_blue", "standing_blue", "desktop.sofaReturn", "走回沙发前"),
    "change_cream": ("away_blue", "standing_cream", "desktop.sofaChange", "换好奶油针织衫走回来"),
}


def require(value, message):
    if not value:
        raise ValueError(message)


def select_scene(scene):
    """Select only a compiled scene profile; never accept arbitrary output paths."""
    global SCENE, DEST, AVATAR_CROP, SCENE_TITLE
    require(scene in SCENE_PROFILES, f"Unsupported sofa scene: {scene}")
    SCENE = scene
    DEST = ROOT / "assets/scenes" / SCENE
    AVATAR_CROP = SCENE_PROFILES[scene]["avatar_crop"]
    SCENE_TITLE = SCENE_PROFILES[scene]["title"]


def sha_bytes(data):
    return hashlib.sha256(data).hexdigest()


def sha_file(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def json_bytes(value):
    return (json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False) + "\n").encode("utf-8")


def read_json(path, maximum=16 * 1024 * 1024):
    require(path.is_file() and path.stat().st_size <= maximum, f"Missing or oversized JSON: {path}")
    value = json.loads(path.read_text(encoding="utf-8-sig"))
    require(isinstance(value, dict), f"Expected a JSON object: {path}")
    return value


def source_file(path):
    candidate = Path(path)
    if not candidate.is_absolute():
        candidate = ROOT / candidate
    candidate = candidate.resolve()
    require(candidate.is_relative_to((ROOT / "output").resolve()) and candidate.is_file(),
            f"Use an existing project output file: {candidate}")
    return candidate


def relative(path):
    return path.relative_to(ROOT).as_posix()


def target_file(name):
    target = DEST / name
    # Refuse reparse-point redirection and arbitrary paths in an old manifest.
    require(target.resolve() == target.absolute() and target.resolve().is_relative_to(DEST.absolute()),
            f"Scene target escaped its fixed folder: {target}")
    return target


def input_image_record(video, review):
    run_path = video.parent / "run.json"
    run = read_json(run_path) if run_path.exists() else None
    record = review.get("input_image")
    if record is None and run:
        record = {"source": run.get("source_image"), "sha256": run.get("source_image_sha256")}
    require(isinstance(record, dict) and isinstance(record.get("source"), str),
            f"A hash-bound generation input image is required: {video}")
    image = source_file(record["source"])
    digest = sha_file(image)
    require(record.get("sha256") == digest, f"Generation input image changed: {image}")
    with Image.open(image) as original:
        require(original.size == (WIDTH, HEIGHT), f"Unexpected generation input canvas: {image}")
        original.verify()
    result = {"source": relative(image), "sha256": digest}
    if run:
        require(isinstance(run.get("source_image"), str)
                and source_file(run["source_image"]) == image and run.get("source_image_sha256") == digest,
                f"Review and run disagree on the generation input: {video}")
        if "video_sha256" in run:
            require(run["video_sha256"] == sha_file(video), f"Run record does not match video: {video}")
        result["run_source"] = relative(run_path)
        result["run_sha256"] = sha_file(run_path)
        result["run_id"] = run.get("run_id")
        result["workflow_sha256"] = run.get("workflow_sha256")
        workflow = video.parent / "workflow-reference.api.json"
        if run.get("workflow_sha256"):
            require(workflow.is_file() and sha_file(workflow) == run["workflow_sha256"],
                    f"Generation workflow changed: {workflow}")
            result["workflow_source"] = relative(workflow)
        if "source_last_image" in run or "last_image_sha256" in run:
            require(isinstance(run.get("source_last_image"), str), "Run is missing its final reference image path")
            last = source_file(run["source_last_image"])
            last_digest = sha_file(last)
            require(run.get("last_image_sha256") == last_digest, f"Final reference image changed: {last}")
            with Image.open(last) as image:
                require(image.size == (WIDTH, HEIGHT), f"Unexpected final reference canvas: {last}")
                image.verify()
            result["last_frame"] = {"source": relative(last), "sha256": last_digest}
    return result


def decode_media(video):
    first_image = None
    first_time = previous = None
    count = 0
    with av.open(str(video)) as container:
        require(len(container.streams.video) == 1 and len(container.streams.audio) <= 1,
                f"Expected one video and at most one audio stream: {video}")
        stream = container.streams.video[0]
        audio_streams = len(container.streams.audio)
        require(stream.codec_context.name == "h264" and (stream.width, stream.height) == (WIDTH, HEIGHT)
                and stream.average_rate == Fraction(FPS, 1), f"Expected H264 1024x576 at 24 fps: {video}")
        declared_frames = stream.frames
        declared_duration = float(stream.duration * stream.time_base) if stream.duration is not None else None
        for frame in container.decode(stream):
            require((frame.width, frame.height) == (WIDTH, HEIGHT) and frame.pts is not None,
                    f"Missing timestamps or changing video canvas: {video}")
            timestamp = float(frame.pts * frame.time_base)
            require(math.isfinite(timestamp) and (previous is None or timestamp > previous),
                    f"Video presentation timestamps do not advance: {video}")
            if previous is not None:
                require(abs(timestamp - previous - 1 / FPS) <= .001,
                        f"Video timestamps do not describe constant 24 fps: {video}")
            if first_image is None:
                first_image, first_time = frame.to_image().convert("RGB"), timestamp
            previous = timestamp
            count += 1
            require(count <= FPS * MAX_SECONDS, f"Clip exceeds {MAX_SECONDS} seconds: {video}")
    require(count >= FPS and first_time is not None and -.001 <= first_time <= 1 / FPS,
            f"Empty video or nonzero initial presentation offset: {video}")
    duration = count / FPS
    require(not declared_frames or count == declared_frames, f"Decoded frame count disagrees with container: {video}")
    require(declared_duration is None or abs(declared_duration - duration) <= 1 / FPS + .001,
            f"Decoded video duration disagrees with container: {video}")
    require(abs(previous - first_time + 1 / FPS - duration) <= .002,
            f"Video duration disagrees with timestamps: {video}")
    media = {"codec": "h264", "width": WIDTH, "height": HEIGHT, "fps": FPS, "frames": count,
             "duration_seconds": duration, "first_timestamp_seconds": first_time,
             "last_timestamp_seconds": previous, "audio_streams": audio_streams,
             "first_frame_rgb_sha256": sha_bytes(first_image.tobytes())}
    if not audio_streams:
        return first_image, media, None

    chunks = []
    total = 0
    audio_first = audio_previous = audio_end = None
    with av.open(str(video)) as container:
        stream = container.streams.audio[0]
        require(stream.codec_context.name == "aac", f"Native clip audio must be AAC: {video}")
        sample_rate = stream.codec_context.sample_rate
        channels = stream.codec_context.channels
        require(sample_rate > 0 and 1 <= channels <= 2, f"Unsupported native audio layout: {video}")
        resampler = av.AudioResampler(format="fltp", layout="mono", rate=AUDIO_RATE)

        def collect(outputs):
            nonlocal total
            for output in outputs:
                samples = output.to_ndarray().reshape(-1)
                require(np.isfinite(samples).all(), f"Non-finite decoded PCM: {video}")
                total += len(samples)
                require(total <= AUDIO_RATE * (MAX_SECONDS + 1), f"Audio exceeds clip bound: {video}")
                chunks.append(samples)

        for frame in container.decode(stream):
            require(frame.pts is not None and frame.sample_rate > 0, f"Missing audio timing: {video}")
            timestamp = float(frame.pts * frame.time_base)
            require(math.isfinite(timestamp) and (audio_previous is None or timestamp > audio_previous),
                    f"Audio timestamps do not advance: {video}")
            if audio_end is not None:
                require(abs(timestamp - audio_end) <= .01, f"Discontinuous decoded audio: {video}")
            audio_first = timestamp if audio_first is None else audio_first
            audio_previous = timestamp
            audio_end = timestamp + frame.samples / frame.sample_rate
            collect(resampler.resample(frame))
        collect(resampler.resample(None))
    require(chunks and total > 0 and audio_first is not None, f"Audio stream has no decoded samples: {video}")
    pcm = np.concatenate(chunks)
    audio_duration = len(pcm) / AUDIO_RATE
    require(abs(audio_first - first_time) <= .1 and abs(audio_duration - duration) <= .2
            and abs(audio_end - audio_first - audio_duration) <= .05,
            f"Native AV durations/offsets differ beyond tolerance: {video}")
    rms = []
    for index in range(math.ceil(audio_duration * FPS)):
        block = pcm[round(index * AUDIO_RATE / FPS):round((index + 1) * AUDIO_RATE / FPS)]
        rms.append(float(np.sqrt(np.mean(np.square(block, dtype=np.float64)))) if len(block) else 0.0)
    scale = max(max(rms), .01)
    levels = [round(min(1.0, value / scale) * 1000) for value in rms]
    media["audio"] = {"codec": "aac", "sample_rate": sample_rate, "channels": channels,
                      "decoded_mono_sample_rate": AUDIO_RATE, "decoded_mono_samples": len(pcm),
                      "duration_seconds": audio_duration, "first_timestamp_seconds": audio_first,
                      "decoded_mono_peak_amplitude": float(np.max(np.abs(pcm))), "rms_normalization_floor": .01,
                      "rms_normalization_scale": scale}
    return first_image, media, levels


def validate_clip(action, path):
    video = source_file(path)
    digest = sha_file(video)
    review_path = video.parent / "qa/visual-review.json"
    require(review_path.is_file(), f"Missing visual review: {review_path}")
    review_digest = sha_file(review_path)
    review = read_json(review_path, 128 * 1024)
    start, end, interaction, label = ACTIONS[action]
    required_decision = "usable_native_av_preview" if action in ("greet", "greet_blue") else "usable_sofa_transition_candidate"
    require(review.get("video_sha256") == digest, f"Review does not match exact video bytes: {action}")
    require(review.get("scene_id") == SCENE and review.get("action") == action
            and review.get("from") == start and review.get("to") == end
            and review.get("decision") == required_decision,
            f"Review has not accepted this scene/action/from/to: {action}")
    caption = review.get("caption", "")
    require(isinstance(caption, str) and len(caption.encode("utf-8")) <= 2048,
            f"Caption must fit the native text bound: {action}")
    input_image = input_image_record(video, review)
    first, media, levels = decode_media(video)
    if "frames" in review:
        require(review["frames"] == media["frames"], f"Reviewed frame count differs: {action}")
    if "duration_seconds" in review:
        require(isinstance(review["duration_seconds"], (int, float))
                and abs(review["duration_seconds"] - media["duration_seconds"]) <= .05,
                f"Reviewed duration differs: {action}")
    require(levels is not None or not caption.strip(), f"A clip without audio cannot claim spoken captions: {action}")
    record = {"action": action, "interaction": interaction, "label": label, "file": f"clips/{action}.mp4",
              "from": start, "to": end, "source": relative(video), "sha256": digest, **media,
              "caption": caption, "input_image": input_image,
              "review": {"source": relative(review_path), "sha256": review_digest,
                         "decision": required_decision, "snapshot": review},
              "user_acceptance": "pending"}
    speech = None
    if levels is not None:
        speech = {"caption": caption, "fps": FPS, "levels": levels, "video_sha256": digest,
                  "method": "Actual decoded mono PCM RMS per 1/24 second; normalized with a 0.01 floor",
                  "caption_timing": "Whole reviewed fixed line, if present; not word-level alignment"}
        record["speech_file"] = f"clips/{action}.speech.json"
        record["speech_sha256"] = sha_bytes(json_bytes(speech))
    # Detect source changes during inspection before anything can be installed.
    require(sha_file(video) == digest and sha_file(review_path) == record["review"]["sha256"],
            f"Candidate or review changed during validation: {action}")
    return video, first, record, speech


def previous_manifest():
    path = target_file("manifest.json")
    if not path.exists():
        return None
    manifest = read_json(path)
    require(manifest.get("scene_id") == SCENE and manifest.get("schema_version") == 1,
            "Existing manifest belongs to another scene or schema")
    require(manifest.get("initial_state") == "seated_cream" and isinstance(manifest.get("clips"), list),
            "Existing scene manifest has no supported initial state or clip list")
    seen = set()
    for clip in manifest["clips"]:
        action = clip.get("action")
        require(action in ACTIONS and action not in seen and clip.get("file") == f"clips/{action}.mp4",
                "Existing manifest contains duplicate or invalid action paths")
        require(clip.get("from") == ACTIONS[action][0] and clip.get("to") == ACTIONS[action][1],
                f"Existing manifest state transition is invalid: {action}")
        seen.add(action)
        file = target_file(clip["file"])
        require(file.is_file() and sha_file(file) == clip.get("sha256"), f"Installed clip changed: {action}")
        speech = target_file(f"clips/{action}.speech.json")
        if clip.get("speech_file"):
            require(clip["speech_file"] == f"clips/{action}.speech.json" and speech.is_file()
                    and sha_file(speech) == clip.get("speech_sha256"), f"Installed speech metadata changed: {action}")
        else:
            require(not speech.exists(), f"Unexpected speech metadata for a silent clip: {action}")
    for name in ("poster", "avatar"):
        file = target_file(f"{name}.png")
        require(file.is_file() and sha_file(file) == manifest.get(f"{name}_sha256"),
                f"Installed {name} changed")
    return manifest


def build_plan(entries, poster_path):
    require(DEST.resolve() == DEST.absolute(), "The scene output folder must not be redirected")
    videos, records, frames, payload = {}, {}, {}, {}
    for entry in entries:
        action, separator, path = entry.partition("=")
        require(separator and action in ACTIONS and action not in records, "Use one known action per --clip ACTION=FILE")
        video, first, record, speech = validate_clip(action, path)
        videos[record["file"]] = video
        records[action], frames[action] = record, first
        if speech is not None:
            payload[record["speech_file"]] = json_bytes(speech)
        else:
            require(not target_file(f"clips/{action}.speech.json").exists(), f"Stale speech metadata exists: {action}")
    manifest_path = target_file("manifest.json")
    previous_hash = sha_file(manifest_path) if manifest_path.exists() else None
    previous = previous_manifest()
    existing = {record["action"]: record for record in previous["clips"]} if previous else {}
    for action, record in records.items():
        require(action not in existing or existing[action]["sha256"] == record["sha256"],
                f"Different installed action already exists; explicit revision required: {action}")
    poster = source_file(poster_path)
    poster_bytes = poster.read_bytes()
    with Image.open(io.BytesIO(poster_bytes)) as image:
        require(image.format == "PNG" and image.size == (WIDTH, HEIGHT), "Poster must be a 1024x576 PNG")
        require("A" not in image.getbands() or image.getchannel("A").getextrema() == (255, 255),
                "Poster cannot introduce transparency into the actual decoded frame")
        poster_rgb = image.convert("RGB")
    poster_pixels = poster_rgb.tobytes()
    initial_action = None
    for action in ("greet", "stand_cream"):
        if action in frames and frames[action].tobytes() == poster_pixels:
            initial_action = action
            break
        if action in existing:
            with av.open(str(target_file(existing[action]["file"]))) as container:
                first = next(container.decode(video=0), None)
                if first is not None and first.to_image().convert("RGB").tobytes() == poster_pixels:
                    initial_action = action
                    break
    require(initial_action is not None,
            "Poster must exactly match the decoded first frame of a reviewed seated greet or stand_cream clip")
    payload["poster.png"] = poster_bytes
    avatar_buffer = io.BytesIO()
    poster_rgb.crop(AVATAR_CROP).save(avatar_buffer, format="PNG")
    payload["avatar.png"] = avatar_buffer.getvalue()

    manifest = copy.deepcopy(previous) if previous else {
        "schema_version": 1, "scene_id": SCENE, "title": SCENE_TITLE,
        "width": WIDTH, "height": HEIGHT, "fps": FPS, "initial_state": "seated_cream",
        "playback": {"mode": "manual_directed_transitions", "preload_paused": True,
                     "hold_opaque_final_frame": True, "crossfade": False, "autoplay": False},
        "limits": ["Only explicitly reviewed installed actions are available.",
                   "Native speech is the clip's fixed reviewed line; arbitrary chat uses the existing TTS.",
                   "Visual review and exact source hashes do not assert pixel-perfect seamless boundaries."]}
    merged = {**records, **existing}  # Previously installed records remain unchanged.
    manifest.update({"user_acceptance": "pending", "clips": [merged[action] for action in ACTIONS if action in merged],
                     "missing_clips": [action for action in ACTIONS if action not in merged],
                     "poster": "poster.png", "poster_source": relative(poster),
                     "poster_sha256": sha_bytes(poster_bytes), "poster_frame_source_action": initial_action,
                     "poster_frame_index": 0, "poster_rgb_sha256": sha_bytes(poster_pixels),
                     "avatar": "avatar.png", "avatar_sha256": sha_bytes(payload["avatar.png"]),
                     "avatar_crop": list(AVATAR_CROP)})
    for name, source in videos.items():
        target = target_file(name)
        require(not target.exists() or sha_file(target) == sha_file(source), f"Refusing to replace installed video: {name}")
    for name, data in payload.items():
        target = target_file(name)
        require(not target.exists() or target.read_bytes() == data, f"Refusing to replace installed asset: {name}")
    require((sha_file(manifest_path) if manifest_path.exists() else None) == previous_hash,
            "Scene manifest changed during validation; rerun the check")
    return manifest, videos, payload, previous_hash


def install(manifest, videos, payload, previous_hash):
    # Stage and hash all bytes before publishing any new file. Hard links publish
    # complete files exclusively without overwriting a concurrent existing file.
    DEST.mkdir(parents=True, exist_ok=True)
    lock = target_file(".install.lock")
    try:
        with lock.open("xb") as stream:
            stream.write(f"pid={os.getpid()}\n".encode("ascii"))
    except FileExistsError as error:
        raise ValueError("Another installation or an interrupted installation lock needs inspection") from error
    try:
        _install_locked(manifest, videos, payload, previous_hash)
    finally:
        lock.unlink()


@contextmanager
def published_copy(source, target):
    # A Windows TemporaryDirectory can have a private DACL. Its inode must not
    # become the public asset through rename/hard-link. Create a complete copy
    # under the final parent so it inherits that parent's normal permissions.
    pending = target.parent / (".asset-publish-" + uuid.uuid4().hex + ".tmp")
    try:
        with source.open("rb") as input_stream, pending.open("xb") as output_stream:
            shutil.copyfileobj(input_stream, output_stream)
            output_stream.flush()
            os.fsync(output_stream.fileno())
        require(sha_file(pending) == sha_file(source), f"Published copy changed: {target}")
        yield pending
    finally:
        pending.unlink(missing_ok=True)


def _install_locked(manifest, videos, payload, previous_hash):
    manifest_target = target_file("manifest.json")
    require((sha_file(manifest_target) if manifest_target.exists() else None) == previous_hash,
            "Scene manifest changed after validation; rerun the check")
    with tempfile.TemporaryDirectory(prefix=".install-", dir=DEST) as temporary:
        staging = Path(temporary)
        for name, source in videos.items():
            stage = staging / name
            stage.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, stage)
            expected = next(record["sha256"] for record in manifest["clips"] if record["file"] == name)
            require(sha_file(stage) == expected, f"Video changed while copying: {source}")
        for name, data in payload.items():
            stage = staging / name
            stage.parent.mkdir(parents=True, exist_ok=True)
            stage.write_bytes(data)
        for name in (*videos, *payload):
            stage, target = staging / name, target_file(name)
            target.parent.mkdir(parents=True, exist_ok=True)
            if target.exists():
                require(sha_file(target) == sha_file(stage), f"Concurrent different installed file: {target}")
                continue
            with published_copy(stage, target) as published:
                try:
                    os.link(published, target)
                except FileExistsError:
                    require(sha_file(target) == sha_file(stage), f"Concurrent different installed file: {target}")
        manifest_stage = staging / "manifest.json"
        manifest_stage.write_bytes(json_bytes(manifest))
        require((sha_file(manifest_target) if manifest_target.exists() else None) == previous_hash,
                "Scene manifest changed during installation; existing records were preserved")
        with published_copy(manifest_stage, manifest_target) as published:
            published.replace(manifest_target)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--scene", choices=tuple(SCENE_PROFILES), default=SCENE,
                        help="Reviewed scene profile; existing realistic scene is the default")
    parser.add_argument("--clip", action="append", required=True, metavar="ACTION=FILE", help="One reviewed local MP4 per action")
    parser.add_argument("--poster", type=Path, required=True, help="Unmodified PNG of the actual first seated frame")
    parser.add_argument("--install", action="store_true", help="Write checked assets; omitted means read-only dry-run")
    args = parser.parse_args()
    if args.scene != SCENE:
        select_scene(args.scene)
    manifest, videos, payload, previous_hash = build_plan(args.clip, args.poster)
    if args.install:
        install(manifest, videos, payload, previous_hash)
    print(json.dumps({"installed": args.install, "scene": str(DEST), "scene_id": SCENE,
                      "checked_actions": [Path(name).stem for name in videos],
                      "installed_actions_after_apply": [record["action"] for record in manifest["clips"]],
                      "missing_clips": manifest["missing_clips"], "poster_frame_source_action": manifest["poster_frame_source_action"],
                      "audio_tracks": {record["action"]: record["audio_streams"] for record in manifest["clips"]},
                      "user_acceptance": "pending"}, ensure_ascii=False))


if __name__ == "__main__":
    main()
