"""Validate reviewed local videos and install the realistic desktop scene.

Use --clip action=candidate_directory for each chosen take. No generation,
re-encoding, application startup or user-setting changes are performed.
"""
from __future__ import annotations
import argparse
import hashlib
import io
import json
from pathlib import Path

import av
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
ACTIONS = ('reading', 'greet', 'blink', 'tea', 'page_turn', 'smile', 'rest', 'listen')
POSTER = ROOT / 'output/character-resources/desktop_life_pilot_v1/realistic/poster_v1/poster.png'

def sha(data):
    return hashlib.sha256(data).hexdigest()

def require(value, message):
    if not value:
        raise ValueError(message)

def inside(path, parent):
    path = path.resolve()
    require(path.is_relative_to(parent.resolve()), f'Path escaped its expected folder: {path}')
    return path

def read(path):
    return json.loads(path.read_text(encoding='utf-8'))

def validate(action, candidate):
    candidate = inside(candidate, ROOT / 'output/character-resources')
    job = read(candidate / 'job.json')
    review = read(candidate / 'qa/visual-review.json')
    data = (candidate / 'sample.mp4').read_bytes()
    digest = sha(data)
    require(job['status'] == 'complete' and job['kind'] == 'video' and job['style'] == 'realistic',
            f'Incomplete or incorrect job: {action}')
    require(job['sha256'] == digest and review['video_sha256'] == digest,
            f'Video changed since generation/review: {action}')
    require(review['status'] == 'assistant_reviewed_candidate' and review['action'] == action
            and review['decision'].startswith('usable_'), f'The requested action has not passed review: {action}')
    require(sha((candidate / 'workflow.api.json').read_bytes()) == job['workflow_sha256'],
            f'Workflow changed: {action}')
    require(any(source['sha256'] == sha(POSTER.read_bytes()) for source in job['inputs']),
            f'The clip does not use the chosen realistic woman: {action}')
    with av.open(io.BytesIO(data)) as container:
        require(len(container.streams.video) == 1 and len(container.streams.audio) == 0,
                f'Expected one silent video stream: {action}')
        stream = container.streams.video[0]
        require(stream.codec_context.name == 'h264' and (stream.width, stream.height) == (1024, 576),
                f'Unexpected codec or canvas: {action}')
        require(stream.average_rate is not None and float(stream.average_rate) == 24.0,
                f'Unexpected frame rate: {action}')
        frames = 0
        previous = None
        for frame in container.decode(stream):
            require((frame.width, frame.height) == (1024, 576), f'Changing frame size: {action}')
            require(frame.pts is not None and (previous is None or frame.pts > previous),
                    f'Invalid timestamps: {action}')
            previous = frame.pts
            frames += 1
    require(frames == review['frames'] and 24 <= frames <= 240, f'Unexpected decoded frame count: {action}')
    record = {'action': action, 'file': f'clips/{action}.mp4', 'sha256': digest,
              'frames': frames, 'fps': 24, 'duration_seconds': frames / 24,
              'source_candidate': candidate.relative_to(ROOT).as_posix(),
              'source_review_sha256': sha((candidate / 'qa/visual-review.json').read_bytes()),
              'prompt_id': job['prompt_id'], 'workflow_sha256': job['workflow_sha256'],
              'observed_motion': review['observed_motion'], 'limits': review['limits']}
    return data, record

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clip', action='append', required=True, metavar='ACTION=CANDIDATE')
    parser.add_argument('--allow-partial', action='store_true', help='Development preparation only; report missing actions')
    parser.add_argument('--runtime-root', action='append', type=Path, default=[])
    parser.add_argument('--install', action='store_true')
    args = parser.parse_args()
    clips = {}
    for entry in args.clip:
        action, separator, path = entry.partition('=')
        require(separator and action in ACTIONS and action not in clips, 'Use one known action per --clip')
        clips[action] = Path(path)
    missing = [action for action in ACTIONS if action not in clips]
    require(args.allow_partial or not missing, f'Missing reviewed interactions: {missing}')
    payload, records = {}, []
    poster_data = POSTER.read_bytes()
    poster_job = read(POSTER.parent / 'job.json')
    require(poster_job['sha256'] == sha(poster_data), 'Chosen scene poster changed')
    with Image.open(io.BytesIO(poster_data)) as image:
        require(image.size == (1024, 576), 'Unexpected scene poster size')
        avatar = image.convert('RGB').crop((572, 34, 828, 290))
        buffer = io.BytesIO()
        avatar.save(buffer, format='PNG')
    payload['poster.png'] = poster_data
    payload['avatar.png'] = buffer.getvalue()
    for action in ACTIONS:
        if action in clips:
            data, record = validate(action, clips[action])
            payload[f'clips/{action}.mp4'] = data
            records.append(record)
    roots = [ROOT]
    for path in args.runtime_root:
        path = inside(path, ROOT / 'build')
        require(path != (ROOT / 'build').resolve(), 'Use a concrete runtime folder')
        roots.append(path)
    targets = [root / 'assets/scenes/realistic_reading_v1' for root in roots]
    manifest = {'schema_version': 1, 'scene_id': 'realistic_reading_v1',
                'status': 'development_partial' if missing else 'assistant_reviewed_pending_user_acceptance',
                'user_acceptance': '待用户验收', 'width': 1024, 'height': 576,
                'poster': 'poster.png', 'poster_sha256': sha(poster_data),
                'poster_source': POSTER.relative_to(ROOT).as_posix(),
                'avatar': 'avatar.png', 'avatar_sha256': sha(payload['avatar.png']),
                'avatar_crop': [572, 34, 828, 290], 'missing_actions': missing,
                'transition': {'mode': 'opaque_hold_and_preload', 'return_to_poster_ms': 0,
                               'automatic_gesture_carousel': False,
                               'seamless_loop_claimed': False}, 'clips': records}
    # Check every destination before writing. Existing same-video records may
    # grow from the explicitly partial development pack into the complete pack.
    for target in targets:
        for name, data in payload.items():
            destination = inside(target / name, target)
            require(not destination.exists() or destination.read_bytes() == data,
                    f'Refusing to replace a different installed asset: {destination}')
        previous_path = target / 'manifest.json'
        if previous_path.exists():
            previous = read(previous_path)
            require(previous['poster_sha256'] == manifest['poster_sha256'], 'Different existing scene identity')
            current = {record['action']: record['sha256'] for record in records}
            require(all(current.get(record['action']) == record['sha256'] for record in previous['clips']),
                    'A scene update must retain every already installed clip unchanged')
    if args.install:
        for target in targets:
            for name, data in payload.items():
                destination = target / name
                destination.parent.mkdir(parents=True, exist_ok=True)
                if not destination.exists():
                    with destination.open('xb') as stream:
                        stream.write(data)
                require(sha(destination.read_bytes()) == sha(data), 'Copy verification failed')
            temporary = target / 'manifest.tmp.json'
            temporary.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
            temporary.replace(target / 'manifest.json')
    print(json.dumps({'installed': args.install, 'reviewed_actions': list(clips),
                      'missing_actions': missing, 'roots': [str(root) for root in roots]}, ensure_ascii=False))

if __name__ == '__main__':
    main()
