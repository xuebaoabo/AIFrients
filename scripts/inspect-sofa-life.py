"""Inspect actual sofa video frames and persist exact decoded endpoints for chaining."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import av
import numpy as np
from PIL import Image, ImageDraw, ImageFont

def inspect(path):
    frames = []
    times = []
    with av.open(str(path)) as container:
        stream = container.streams.video[0]
        fps = float(stream.average_rate)
        codec = stream.codec_context.name
        audio_count = len(container.streams.audio)
        for frame in container.decode(video=0):
            frames.append(frame.to_image().convert("RGB"))
            times.append(float(frame.time or 0))
    if not frames:
        raise ValueError("No decoded video frames")
    width, height = frames[0].size
    output = path.parent / "qa"
    output.mkdir(exist_ok=True)
    frames[0].save(output / "first-frame.png")
    frames[-1].save(output / "last-frame.png")
    selected = [round(index * (len(frames) - 1) / 11) for index in range(12)]
    font = ImageFont.truetype("C:/Windows/Fonts/msyh.ttc", 17)
    for name, crop, tile_width in (("overview", (0, 0, width, height), 384),
                                   ("person", (width // 3, 0, width, height), 320)):
        tile_height = round(tile_width * (crop[3] - crop[1]) / (crop[2] - crop[0]))
        board = Image.new("RGB", (3 * (tile_width + 12) + 12, 46 + 4 * (tile_height + 32)), "#eee9df")
        draw = ImageDraw.Draw(board)
        draw.text((12, 12), f"{path.parent.name} / {name} / actual decoded frames", font=font, fill="#473d30")
        for cell, index in enumerate(selected):
            x, y = 12 + cell % 3 * (tile_width + 12), 46 + cell // 3 * (tile_height + 32)
            board.paste(frames[index].crop(crop).resize((tile_width, tile_height), Image.Resampling.LANCZOS), (x, y))
            draw.text((x, y + tile_height + 3), f"frame {index:03d} / {times[index]:.3f}s", font=font, fill="#473d30")
        board.save(output / f"{name}.png")
    delta = [float(np.abs(np.asarray(frames[i], dtype=np.int16) - np.asarray(frames[i - 1], dtype=np.int16)).mean()) for i in range(1, len(frames))]
    whole_rgb = [np.asarray(frame, dtype=np.float32).mean(axis=(0, 1)).tolist() for frame in frames]
    # The left wall/window is outside the actor's sit/stand/right-exit path.
    wall_box = (170, 35, 420, 280)
    wall_rgb = [np.asarray(frame.crop(wall_box), dtype=np.float32).mean(axis=(0, 1)).tolist() for frame in frames]
    wall_step = [np.subtract(wall_rgb[index], wall_rgb[index - 1]).tolist() for index in range(1, len(frames))]
    boundaries = [{"from": index - 1, "to": index, "whole_rgb_delta": np.subtract(whole_rgb[index], whole_rgb[index - 1]).tolist(), "wall_rgb_delta": wall_step[index - 1]} for index in range(24, len(frames), 24)]
    result = {"status": "measurements_only_requires_visual_review", "video": str(path),
              "sha256": hashlib.sha256(path.read_bytes()).hexdigest(), "width": width, "height": height,
              "frames": len(frames), "fps": fps, "duration_seconds": len(frames) / fps,
              "codec": codec, "audio_streams": audio_count, "sampled_frames": selected,
              "adjacent_frame_mean_absolute_difference": delta,
              "frame_mean_rgb": whole_rgb, "static_wall_box": wall_box,
              "static_wall_mean_rgb": wall_rgb, "static_wall_frame_delta_rgb": wall_step,
              "temporal_decode_boundaries_24_frames": boundaries,
              "first_frame": "qa/first-frame.png", "last_frame": "qa/last-frame.png"}
    (output / "measurements.json").write_text(json.dumps(result, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({key: result[key] for key in ("sha256", "width", "height", "frames", "fps", "duration_seconds")}, ensure_ascii=False))

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video", type=Path)
    inspect(parser.parse_args().video.resolve())
