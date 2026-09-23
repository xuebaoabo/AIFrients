"""Extract nine real frames plus face/hand details for desktop-action review."""
import argparse
import importlib.util
import json
from pathlib import Path

import av
from PIL import Image, ImageDraw, ImageFont

SPEC = importlib.util.spec_from_file_location("desktop_preview", Path(__file__).with_name("preview-desktop-life.py"))
P = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(P)


def inspect(path, label):
    path = path.resolve()
    metrics, _ = P.inspect_video(path)
    if (metrics["width"], metrics["height"]) != (1024, 576):
        raise ValueError("Review crops are calibrated to the approved 1024x576 realistic scene")
    selected = {round(index * (metrics["decoded_frame_count"] - 1) / 8) for index in range(9)}
    frames = []
    with av.open(str(path)) as container:
        for index, frame in enumerate(container.decode(video=0)):
            if index in selected:
                frames.append((index, float(frame.time or 0), frame.to_image().convert("RGB")))
    output = path.parent / "qa"
    output.mkdir(exist_ok=True)
    font_path = Path("C:/Windows/Fonts/msyh.ttc")
    font = ImageFont.truetype(str(font_path), 22)
    small = ImageFont.truetype(str(font_path), 15)
    for name, crop, tile_width in (("overview", (0, 0, 1024, 576), 384),
                                   ("face", (575, 40, 825, 315), 240),
                                   ("hands", (155, 95, 830, 575), 384)):
        tile_height = round(tile_width * (crop[3] - crop[1]) / (crop[2] - crop[0]))
        board = Image.new("RGB", (3 * (tile_width + 14) + 14, 64 + 3 * (tile_height + 42)), "#eee9df")
        draw = ImageDraw.Draw(board)
        draw.text((14, 16), f"{label} · {name} · 实际9帧候选 / 待检查", font=font, fill="#473d30")
        for cell, (index, timestamp, image) in enumerate(frames):
            x, y = 14 + cell % 3 * (tile_width + 14), 64 + cell // 3 * (tile_height + 42)
            image = image.crop(crop).resize((tile_width, tile_height), Image.Resampling.LANCZOS)
            board.paste(image, (x, y))
            draw.text((x, y + tile_height + 5), f"frame {index:03d} · {timestamp:.3f}s", font=small, fill="#473d30")
        board.save(output / f"{name}.png")
    report = {"status": "measurements_only_visual_review_required", "candidate": label,
              "source_sha256": metrics["sha256"], "video": metrics,
              "sampled_frame_indices": [frame[0] for frame in frames],
              "contact_sheets": ["overview.png", "face.png", "hands.png"]}
    (output / "measurements.json").write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({"qa": str(output), "frames": metrics["decoded_frame_count"],
                      "seconds": metrics["duration_seconds"], "sha256": metrics["sha256"]}, ensure_ascii=False))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--video", type=Path, required=True)
    parser.add_argument("--label", required=True)
    args = parser.parse_args()
    inspect(args.video, args.label)
