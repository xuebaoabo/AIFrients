"""Create a reversible quiet-reading loop from the reviewed micro-motion clip.

This is video postprocessing, not newly generated motion. The reviewed source
was regenerated with its original seed and a full temporal VAE decode window.
Only passive reading may be reversed; tea, page turns and gestures must not be.
No exposure/color correction, temporal blending, optical-flow synthesis,
duplicate endpoints or audio is used.
The original source and scene manifest are never modified by this script.
"""
from __future__ import annotations

import hashlib
import json
import argparse
from fractions import Fraction
from pathlib import Path

import av
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "output/character-resources/desktop_life_pilot_v1/realistic/reading_t128_v1/sample.mp4"
OUTPUT = ROOT / "output/character-resources/desktop_life_realistic_v1"


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def decode_rgb(path: Path) -> list[np.ndarray]:
    with av.open(str(path)) as container:
        return [frame.to_ndarray(format="rgb24") for frame in container.decode(video=0)]


def motion_metrics(frames: list[np.ndarray]) -> dict:
    result = {}
    for name, rect in {"full_frame": (0, 0, 1024, 576), "face": (575, 40, 825, 315)}.items():
        left, top, right, bottom = rect
        crop = [frame[top:bottom, left:right].astype(np.int16) for frame in frames]
        diffs = [float(np.abs(second - first).mean()) for first, second in zip(crop, crop[1:])]
        seam = float(np.abs(crop[0] - crop[-1]).mean())
        result[name] = {"consecutive_mean_abs_rgb": {
            "median": float(np.median(diffs)), "p95": float(np.percentile(diffs, 95)),
            "maximum": max(diffs), "all": diffs}, "last_to_first_mean_abs_rgb": seam,
            "seam_over_median": seam / float(np.median(diffs)),
            "seam_over_p95": seam / float(np.percentile(diffs, 95))}
    return result


def sheet(frames: list[np.ndarray], indices: list[int], name: str, directory: Path) -> None:
    width, height, label_height = 384, 216, 34
    board = Image.new("RGB", (width * 3, (height + label_height) * ((len(indices) + 2) // 3)), "#ede9e0")
    draw = ImageDraw.Draw(board)
    font = ImageFont.truetype("C:/Windows/Fonts/arial.ttf", 16)
    for cell, index in enumerate(indices):
        x, y = cell % 3 * width, cell // 3 * (height + label_height)
        board.paste(Image.fromarray(frames[index]).resize((width, height)), (x, y))
        draw.text((x + 8, y + height + 7), f"Frame {index:03d} / {index / 24:.3f}s", font=font, fill="#31392f")
    board.save(directory / name)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-frames", type=int, choices=(49, 97), default=49,
                        help="49 produces a 4-second loop, 97 an 8-second comparison candidate")
    parser.add_argument("--start-frame", type=int, default=None,
                        help="Defaults to 6 for the short loop (skip I2V startup settling), 0 for the full clip")
    args = parser.parse_args()
    count = args.source_frames
    first = args.start_frame if args.start_frame is not None else (6 if count == 49 else 0)
    if first < 0 or first + count > 97:
        parser.error("The selected continuous excerpt must fit within the 97 source frames")
    directory = OUTPUT / ("reading_loop_t128_v4" if (first, count) == (6, 49)
                          else "reading_loop_t128_8s_v1" if (first, count) == (0, 97)
                          else f"reading_loop_t128_s{first}_f{count}_v1")
    source_job = json.loads((SOURCE.parent / "job.json").read_text(encoding="utf-8"))
    source_review = json.loads((SOURCE.parent / "qa/visual-review.json").read_text(encoding="utf-8"))
    source_sha256 = digest(SOURCE)
    if (source_job["status"] != "complete" or source_job["sha256"] != source_sha256
            or source_review["video_sha256"] != source_sha256
            or not source_review["decision"].startswith("usable_") or source_review["action"] != "reading"):
        raise ValueError("Only the completed and reviewed passive reading source can be reversed")
    directory.mkdir(parents=True, exist_ok=True)
    output = directory / "reading_loop.mp4"
    if output.exists():
        raise FileExistsError(f"Refusing to replace existing candidate: {output}")
    protected = {str(path.relative_to(ROOT)): digest(path) for path in
                 (ROOT / "assets/scenes/realistic_reading_v1").rglob("*") if path.is_file()}
    with av.open(str(SOURCE)) as source:
        video = source.streams.video[0]
        assert video.average_rate == 24 and video.width == 1024 and video.height == 576
        assert not source.streams.audio
        originals = [frame.to_ndarray(format="yuv420p") for frame in source.decode(video=0)]
    assert len(originals) == 97
    # Default 6..54,53..7: both turnarounds advance by one source frame,
    # including source 7 -> 6 when looping. Neither endpoint is repeated.
    order = list(range(first, first + count)) + list(range(first + count - 2, first, -1))
    with av.open(str(output), "w") as target:
        # Independent frames at fixed quantization avoid an extra appearance
        # change between the last predicted frame and the first keyframe.
        stream = target.add_stream("libx264", rate=24, options={"qp": "12", "preset": "medium"})
        stream.width, stream.height, stream.pix_fmt = 1024, 576, "yuv420p"
        stream.codec_context.gop_size = 1
        stream.codec_context.max_b_frames = 0
        for index, source_index in enumerate(order):
            frame = av.VideoFrame.from_ndarray(originals[source_index], format="yuv420p")
            frame.pts, frame.time_base = index, Fraction(1, 24)
            for packet in stream.encode(frame):
                target.mux(packet)
        for packet in stream.encode():
            target.mux(packet)
    frames = decode_rgb(output)
    assert len(frames) == 2 * count - 2
    duration = len(frames) / 24
    sheet(frames, [round(i * (len(frames) - 1) / 8) for i in range(9)], "overview.png", directory)
    sheet(frames, [len(frames) - 3, len(frames) - 2, len(frames) - 1, 0, 1, 2,
                   count - 3, count - 2, count - 1, count, count + 1, count + 2], "turnaround-and-seam.png", directory)
    report = {"schema_version": 1, "status": "candidate_requires_motion_review", "action": "reading_loop",
              "method": "ping_pong",
              "description": "Reviewed passive reading micro-motion forward, then backward; no repeated endpoints, color/exposure correction or temporal frame blending.",
              "new_generation": False, "prompt": None, "prompt_not_applicable": "Existing video postprocessing; no generation service used.",
              "source": str(SOURCE.relative_to(ROOT)), "source_sha256": source_sha256,
              "source_generation_job": str((SOURCE.parent / "job.json").relative_to(ROOT)),
              "source_generation_prompt_id": source_job["prompt_id"],
              "source_generation_workflow_sha256": source_job["workflow_sha256"],
              "output_sha256": digest(output), "codec": "h264", "pixel_format": "yuv420p",
              "width": 1024, "height": 576, "fps": 24, "frames": len(frames), "duration_seconds": duration,
              "audio_streams": 0, "source_frame_order": order, "total_source_frames": len(originals),
              "used_source_frame_indices": list(range(first, first + count)),
              "encoding": {"encoder": "libx264", "constant_qp": 12, "gop_size": 1, "max_b_frames": 0,
                           "preset": "medium", "pixel_format": "yuv420p"},
              "metrics": {"source_excerpt": motion_metrics(decode_rgb(SOURCE)[first:first + count]), "candidate": motion_metrics(frames)},
              "protected_original_files": protected,
              "limits": ["Reversal changes the direction of the passive micro-motion at two points per loop.",
                         "This does not repair mismatched poses in the other interaction clips.",
                         "Pixel continuity metrics are not a guarantee of natural motion or user acceptance."]}
    assert all(digest(ROOT / name) == value for name, value in protected.items())
    (directory / "provenance.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    preview = '''<!doctype html><html lang="zh-CN"><meta charset="utf-8"><title>安静阅读循环检查</title>
<style>body{margin:0;padding:24px;background:#ece9df;color:#243d31;font:16px system-ui}video{display:block;width:min(100%,1280px);max-height:82vh;background:#111}button{font:inherit;margin:14px 12px 0 0;padding:10px 16px}p{max-width:900px}</style>
<h1>安静阅读循环检查</h1><p>阅读微动作正向播放后倒回，共 DURATION 秒。源片已扩大 VAE 时间解码窗口。无调色、叠化、补帧或重复端点。本页用于检查循环边界与转向。</p>
<video id="v" src="reading_loop.mp4" controls loop playsinline preload="auto"></video>
<button id="play" onclick="v.play()">播放循环</button><button onclick="v.pause()">暂停</button>
<button onclick="v.currentTime=v.duration/2-.4;v.play()">查看中段转向</button><button onclick="v.currentTime=v.duration-.4;v.play()">查看循环边界</button>
<p id="t"></p><script>v.ontimeupdate=()=>t.textContent=v.currentTime.toFixed(3)+' / '+v.duration.toFixed(3)+' 秒';</script></html>'''
    (directory / "index.html").write_text(preview.replace("DURATION", f"{duration:g}"), encoding="utf-8")
    print(json.dumps({"output": str(output), "frames": len(frames), "duration_seconds": len(frames) / 24,
                      "sha256": report["output_sha256"], "metrics": {name: data["last_to_first_mean_abs_rgb"]
                      for name, data in report["metrics"]["candidate"].items()}}, indent=2))


if __name__ == "__main__":
    main()
