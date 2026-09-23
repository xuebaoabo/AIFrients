"""Validate and install a reviewed, voiced H3 greeting into its own scene."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import shutil

import av
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
DEST = ROOT / 'assets/scenes/realistic_sofa_close_v2'


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def write(path, value):
    temporary = path.with_suffix(path.suffix + '.tmp')
    temporary.write_text(json.dumps(value, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    temporary.replace(path)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('video', type=Path)
    parser.add_argument('--install', action='store_true')
    args = parser.parse_args()
    video = args.video.resolve()
    if not video.is_relative_to(ROOT / 'output') or not video.is_file():
        raise ValueError('Use a generated project output file')
    video_hash = digest(video)
    review = json.loads((video.parent / 'qa/visual-review.json').read_text(encoding='utf-8'))
    if review.get('video_sha256') != video_hash or review.get('decision') != 'usable_native_av_preview':
        raise ValueError('A visual review bound to these exact video bytes is required')
    caption = review['caption']
    if not isinstance(caption, str) or not 0 < len(caption) < 500:
        raise ValueError('Reviewed spoken caption is missing')
    first = None
    frames = 0
    last_time = -1.0
    with av.open(str(video)) as source:
        if len(source.streams.video) != 1 or len(source.streams.audio) != 1:
            raise ValueError('Expected one H264 video and one native audio stream')
        stream = source.streams.video[0]
        width, height, fps = stream.width, stream.height, float(stream.average_rate)
        if stream.codec_context.name != 'h264' or (width, height) not in ((512, 288), (1024, 576)) or fps != 24:
            raise ValueError('Unexpected H3 preview video format')
        for frame in source.decode(video=0):
            if frame.time is None or frame.time <= last_time:
                raise ValueError('Video presentation timestamps do not advance')
            last_time = frame.time
            if first is None:
                first = frame.to_image()
            frames += 1
            if frames > 24 * 15:
                raise ValueError('Preview exceeds 15 seconds')
    if frames < 24 * 4:
        raise ValueError('Incomplete H3 preview')
    chunks = []
    with av.open(str(video)) as source:
        resampler = av.AudioResampler(format='fltp', layout='mono', rate=32000)
        total = 0
        for frame in source.decode(audio=0):
            for out in resampler.resample(frame):
                samples = out.to_ndarray().reshape(-1)
                total += len(samples)
                if total > 32000 * 16:
                    raise ValueError('Audio exceeds preview length bound')
                chunks.append(samples)
        for out in resampler.resample(None):
            chunks.append(out.to_ndarray().reshape(-1))
    pcm = np.concatenate(chunks)
    if not np.isfinite(pcm).all() or np.max(np.abs(pcm)) < .01:
        raise ValueError('Missing, silent or non-finite native audio')
    if abs(len(pcm) / 32000 - frames / fps) > .2:
        raise ValueError('Native AV durations differ by more than 200 ms')
    rms = [float(np.sqrt(np.mean(pcm[round(i * 32000 / 24):round((i + 1) * 32000 / 24)] ** 2)))
           for i in range(int(np.ceil(len(pcm) / 32000 * 24)))]
    scale = max(max(rms), .01)
    speech = {'caption': caption, 'fps': 24,
              'levels': [round(min(1.0, value / scale) * 1000) for value in rms],
              'video_sha256': video_hash, 'method': 'Actual decoded mono PCM RMS per 1/24 second, normalized by clip maximum',
              'caption_timing': 'Whole fixed spoken line; not word-level alignment'}
    manifest = {'schema_version': 1, 'scene_id': 'realistic_sofa_close_v2', 'title': '小棉的近景沙发问候',
                'width': width, 'height': height, 'generator': 'Local MiniMax H3 native AV',
                'user_acceptance': '待用户验收',
                'clips': [{'file': 'clips/greet.mp4', 'action': 'desktop.greet', 'sha256': video_hash,
                           'source': video.relative_to(ROOT).as_posix(), 'frames': frames,
                           'duration_seconds': frames / fps, 'caption': caption}],
                'playback': 'Manual play once, preload successor paused, hold opaque final frame; native audio is master clock',
                'limits': ['Fixed spoken greeting; arbitrary chat still uses the existing TTS.',
                           'This greeting is not a seamless loop or a complete sit/leave/change/return sequence.']}
    target = DEST / 'clips/greet.mp4'
    if target.exists() and digest(target) != video_hash:
        raise ValueError('Different preview already installed; retain it and use an explicit reviewed revision')
    if args.install:
        target.parent.mkdir(parents=True, exist_ok=True)
        temporary_video = target.with_suffix('.mp4.tmp')
        shutil.copyfile(video, temporary_video)
        if digest(temporary_video) != video_hash:
            raise ValueError('Installed candidate copy does not match the reviewed source')
        temporary_video.replace(target)
        first.save(DEST / 'poster.png.tmp', format='PNG')
        (DEST / 'poster.png.tmp').replace(DEST / 'poster.png')
        # Crop from this exact decoded first frame, preserving the generated face.
        first.crop((int(width * .59), int(height * .05), int(width * .78), int(height * .05 + width * .19))) \
            .resize((256, 256), Image.Resampling.LANCZOS).save(DEST / 'avatar.png.tmp', format='PNG')
        (DEST / 'avatar.png.tmp').replace(DEST / 'avatar.png')
        write(target.with_suffix('.speech.json'), speech)
        write(DEST / 'manifest.json', manifest)
    print(json.dumps({'installed': args.install, 'scene': str(DEST), 'sha256': video_hash,
                      'width': width, 'height': height, 'frames': frames, 'rms_samples': len(rms)}, ensure_ascii=False))


if __name__ == '__main__':
    main()
