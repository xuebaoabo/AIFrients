"""Derive the inverse of a reviewed sit/stand action; never use for walking clips."""
import argparse
from fractions import Fraction
import hashlib
import json
from pathlib import Path
import av

def derive(source, target):
    if target.exists():
        raise ValueError("Refusing to overwrite an existing derived candidate")
    with av.open(str(source)) as container:
        stream = container.streams.video[0]
        rate = stream.average_rate
        frames = list(container.decode(video=0))
    target.parent.mkdir(parents=True, exist_ok=True)
    with av.open(str(target), "w") as output:
        video = output.add_stream("libx264", rate=rate)
        video.width, video.height = frames[0].width, frames[0].height
        video.pix_fmt = "yuv420p"
        video.options = {"crf": "12", "preset": "slow"}
        for index, frame in enumerate(reversed(frames)):
            frame.pts = index
            frame.time_base = 1 / rate
            for packet in video.encode(frame):
                output.mux(packet)
        for packet in video.encode():
            output.mux(packet)
    (target.parent / "derivation.json").write_text(json.dumps({"operation": "temporal_reverse_of_sit_stand", "source": str(source.resolve()), "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(), "output_sha256": hashlib.sha256(target.read_bytes()).hexdigest(), "frames": len(frames), "fps": str(rate), "encoding": "decoded YUV frames directly re-encoded to H.264 yuv420p CRF12; no RGB round-trip", "purpose": "Exact pose correspondence for inverse seated/standing edge; visual movement review still required", "review": "pending"}, indent=2) + "\n", encoding="utf-8")
    print(target)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("target", type=Path)
    args = parser.parse_args()
    derive(args.source, args.target)
