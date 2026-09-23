"""Compare actual decoded desk videos; never modify or encode video pixels.

Run with the local ComfyUI Python (PyAV, NumPy, Pillow). The quantitative gate
does not constitute a direct visual review or user acceptance.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

import av
import numpy as np
from PIL import Image, ImageDraw, ImageFont

SCHEMA_VERSION = 1
CROPS = {"reference_wall": (250, 40, 400, 160),
         "independent_wall": (425, 35, 495, 135), "face": (575, 40, 825, 315)}
EXPECTED_FRAMES = {"reading": 97, "greet": 97, "blink": 97, "tea": 121,
                   "page_turn": 97, "smile": 73, "rest": 97, "listen": 97}
THRESHOLDS = {"wall_boundary_absolute_max_exclusive": 0.5,
              "wall_boundary_reduction_minimum": 0.75,
              "face_boundary_worsening_tolerance": 0.5,
              "all_adjacent_worsening_tolerance": 0.5}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def decode(path):
    path = path.resolve()
    require(path.suffix.lower() == ".mp4", "Expected an MP4 video")
    levels = {name: [] for name in CROPS}
    thumbnails, timestamps, durations = {}, [], []
    # Only contact-sheet thumbnails survive; video frames are decoded in order.
    with av.open(str(path)) as container:
        require(len(container.streams.video) == 1 and not container.streams.audio,
                f"Expected one silent video stream: {path}")
        stream = container.streams.video[0]
        require(stream.codec_context.name == "h264", f"Expected H.264: {path}")
        require((stream.width, stream.height) == (1024, 576), f"Expected 1024x576: {path}")
        require(stream.average_rate is not None and float(stream.average_rate) == 24,
                f"Expected 24 fps: {path}")
        media = {"path": str(path), "sha256": sha(path), "bytes": path.stat().st_size,
                 "codec": stream.codec_context.name, "width": stream.width, "height": stream.height,
                 "fps": float(stream.average_rate), "audio_track_count": 0,
                 "pixel_format": stream.codec_context.format.name,
                 "declared_frame_count": stream.frames,
                 "stream_time_base": str(stream.time_base),
                 "stream_duration_seconds": float(stream.duration * stream.time_base)
                 if stream.duration is not None else None,
                 "container_duration_seconds": container.duration / av.time_base
                 if container.duration is not None else None}
        for index, frame in enumerate(container.decode(stream)):
            require((frame.width, frame.height) == (1024, 576), "Frame dimensions changed")
            require(frame.pts is not None and frame.time_base is not None, "Missing frame timestamp")
            timestamps.append(float(frame.pts * frame.time_base))
            frame_duration = getattr(frame, "duration", None)
            durations.append(float(frame_duration * frame.time_base) if frame_duration else None)
            pixels = frame.to_ndarray(format="rgb24")
            for name, (left, top, right, bottom) in CROPS.items():
                # RGB mean matches the earlier wall measurements, on a 0..255 scale.
                levels[name].append(float(pixels[top:bottom, left:right].mean()))
            if index > 0 and index % 24 in (0, 23):
                thumbnails[index] = Image.fromarray(pixels).resize((256, 144), Image.Resampling.LANCZOS)
    count = len(timestamps)
    require(count in set(EXPECTED_FRAMES.values()), f"Unexpected decoded frame count: {count}")
    require(media["declared_frame_count"] == count, "Declared and decoded frame counts differ")
    require(all(abs(delta - 1 / 24) < 1e-8 for delta in np.diff(timestamps)),
            "Frame timestamps are not uniformly increasing at 24 fps")
    require(all(value is None or abs(value - 1 / 24) < 1e-8 for value in durations),
            "Unexpected per-frame duration")
    decoded_duration = timestamps[-1] - timestamps[0] + (durations[-1] or 1 / 24)
    require(abs(decoded_duration - count / 24) < 1e-8, "Unexpected decoded duration")
    for key in ("stream_duration_seconds", "container_duration_seconds"):
        require(media[key] is not None and abs(media[key] - decoded_duration) < 0.001,
                f"{key} does not match decoded duration")
    media.update({"decoded_frame_count": count, "duration_seconds": decoded_duration,
                  "timestamps_seconds": timestamps, "frame_durations_seconds": durations})
    # A final isolated frame is a clip endpoint, not evidence of another tile.
    boundaries = list(range(24, count - 1, 24))
    metrics = {}
    for name, brightness in levels.items():
        delta = np.diff(brightness)
        metrics[name] = {"crop_ltrb": list(CROPS[name]), "brightness_per_frame": brightness,
                         "signed_adjacent_deltas": delta.tolist(),
                         "maximum_adjacent_absolute_delta": float(np.abs(delta).max()),
                         "maximum_adjacent_at_frame": int(np.abs(delta).argmax()) + 1,
                         "brightness_range": float(np.ptp(brightness)),
                         "boundary_deltas": [{"before_frame": index - 1, "after_frame": index,
                                              "delta": float(delta[index - 1])} for index in boundaries],
                         "maximum_boundary_absolute_delta": max(abs(delta[index - 1]) for index in boundaries)}
    return media, metrics, thumbnails


def compare_videos(original, candidate, label):
    original_media, original_metrics, original_images = decode(original)
    candidate_media, candidate_metrics, candidate_images = decode(candidate)
    require(original_media["decoded_frame_count"] == candidate_media["decoded_frame_count"],
            "Original and candidate frame counts differ")
    if label in EXPECTED_FRAMES:
        require(original_media["decoded_frame_count"] == EXPECTED_FRAMES[label],
                f"Unexpected frame count for action {label}")
    for key in ("fps", "duration_seconds", "timestamps_seconds", "frame_durations_seconds",
                "stream_duration_seconds", "container_duration_seconds", "pixel_format"):
        require(original_media[key] == candidate_media[key], f"Candidate changed {key}")
    gates, crops = [], {}
    for name in CROPS:
        baseline, corrected = original_metrics[name], candidate_metrics[name]
        old_max, new_max = baseline["maximum_boundary_absolute_delta"], corrected["maximum_boundary_absolute_delta"]
        reduction = 1 - new_max / old_max if old_max else None
        crops[name] = {"original": baseline, "candidate": corrected,
                       "boundary_maximum_reduction_fraction": reduction}
        if name.endswith("wall"):
            gates.append({"name": f"{name}_boundary_absolute", "passed": bool(new_max < 0.5)})
            # A baseline already below the absolute limit needs no percentage reduction.
            gates.append({"name": f"{name}_boundary_reduction",
                          "passed": bool(old_max < 0.5 or reduction >= 0.75)})
        else:
            gates.append({"name": "face_each_boundary_not_significantly_worse",
                          "passed": all(abs(new["delta"]) <= abs(old["delta"]) + 0.5
                                        for old, new in zip(baseline["boundary_deltas"], corrected["boundary_deltas"]))})
        gates.append({"name": f"{name}_all_adjacent_not_significantly_worse",
                      "passed": corrected["maximum_adjacent_absolute_delta"] <=
                      baseline["maximum_adjacent_absolute_delta"] + 0.5})
    report = {"schema_version": SCHEMA_VERSION, "label": label,
              "analysis_script_sha256": sha(Path(__file__)), "quantitative_pass": all(gate["passed"] for gate in gates),
              "status": "measurements_only_visual_review_required", "visual_review_required": True,
              "measurement": "Mean decoded RGB brightness, 0..255; no video pixel changes or re-encoding",
              "thresholds": THRESHOLDS, "original": original_media, "candidate": candidate_media,
              "boundary_frame_indices": [entry["after_frame"] for entry in original_metrics["face"]["boundary_deltas"]],
              "excluded_terminal_boundary_frame": original_media["decoded_frame_count"] - 1,
              "gates": gates, "crops": crops, "contact_sheet": "temporal-boundaries.png"}
    return report, original_images, candidate_images


def write_contact_sheet(report, original_images, candidate_images, destination):
    rows = report["boundary_frame_indices"]
    board = Image.new("RGB", (1088, 60 + 178 * len(rows)), "#eee9df")
    draw = ImageDraw.Draw(board)
    font_path = Path("C:/Windows/Fonts/msyh.ttc")
    font = ImageFont.truetype(str(font_path), 15) if font_path.exists() else ImageFont.load_default()
    draw.text((12, 10), f"{report['label']} | actual decoded boundary frames | visual review required", font=font, fill="#473d30")
    for column, caption in enumerate(("original before", "original after", "candidate before", "candidate after")):
        draw.text((12 + column * 272, 34), caption, font=font, fill="#473d30")
    for row, index in enumerate(rows):
        for column, (images, frame_index) in enumerate(((original_images, index - 1), (original_images, index),
                                                        (candidate_images, index - 1), (candidate_images, index))):
            left, top = 12 + column * 272, 60 + row * 178
            board.paste(images[frame_index], (left, top))
            draw.text((left, top + 147), f"frame {frame_index:03d} | {frame_index / 24:.3f}s", font=font, fill="#473d30")
    board.save(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--original", type=Path, required=True)
    parser.add_argument("--candidate", type=Path, required=True)
    parser.add_argument("--label", required=True)
    args = parser.parse_args()
    report, original_images, candidate_images = compare_videos(args.original, args.candidate, args.label)
    output = args.candidate.resolve().parent / "qa"
    output.mkdir(exist_ok=True)
    write_contact_sheet(report, original_images, candidate_images, output / report["contact_sheet"])
    report_path = output / "temporal-comparison.json"
    report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"report": str(report_path), "quantitative_pass": report["quantitative_pass"],
                      "failed_gates": [gate["name"] for gate in report["gates"] if not gate["passed"]]}, ensure_ascii=False))
    return 0 if report["quantitative_pass"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
