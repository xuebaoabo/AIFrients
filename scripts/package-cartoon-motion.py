"""Prepare a reviewed cartoon greet/stand/sit as a separate silent MP4.

By default this only validates the source and prints a plan. --prepare writes a
NEW directory under project output; it never installs assets or changes a source.
H264 packets are copied, not encoded. Every decoded RGB frame and presentation
timestamp must remain identical before a delivery review is written.
"""
from __future__ import annotations

import argparse
from fractions import Fraction
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import uuid

import av
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SCENE = 'cartoon_xiaomian_sofa_v1'
ACTIONS = ('greet', 'stand_cream', 'sit_cream')
spec = importlib.util.spec_from_file_location('cartoon_delivery_validation', ROOT / 'scripts/install-xiaomian-sofa-life.py')
validation = importlib.util.module_from_spec(spec)
spec.loader.exec_module(validation)
validation.select_scene(SCENE)
require = validation.require
sha = validation.sha_file


def output_path(value):
    path = Path(value)
    if not path.is_absolute():
        path = ROOT / path
    resolved = path.resolve()
    require(resolved == path.absolute() and resolved.is_relative_to(ROOT / 'output')
            and resolved != ROOT / 'output', 'Use an unredirected path strictly inside project output')
    return resolved


def new_destination(value, source):
    target = output_path(value)
    require(not target.exists(), 'Destination already exists; use a new version without overwriting')
    require(not target.is_relative_to(source.parent) and not source.is_relative_to(target),
            'Delivery must have its own directory outside the source candidate')
    return target


def check_snapshot(snapshot):
    for path, digest in snapshot.items():
        require(path.is_file() and sha(path) == digest, f'Source or provenance changed during packaging: {path}')


def make_plan(action, source, target):
    require(action in ACTIONS, 'Only cartoon greet, stand_cream and sit_cream are supported')
    source = output_path(source)
    target = new_destination(target, source)
    # Use the same exact scene/action/pose/hash, input image, workflow and media
    # validation that installation requires, without invoking any write path.
    video, _, record, _ = validation.validate_clip(action, source)
    require(record['caption'] == '', 'A silent motion must not inherit spoken captions')
    image = record['input_image']
    snapshot = {video: record['sha256']}
    for item in (record['review'], image, image.get('last_frame')):
        if item:
            snapshot[validation.source_file(item['source'])] = item['sha256']
    for path_key, hash_key in (('run_source', 'run_sha256'), ('workflow_source', 'workflow_sha256')):
        if image.get(path_key):
            snapshot[validation.source_file(image[path_key])] = image[hash_key]
    check_snapshot(snapshot)
    return {'action': action, 'source': video, 'target': target, 'record': record, 'snapshot': snapshot}


def inspect_video(path):
    frames, packets = [], []
    first = last = None
    with av.open(str(path)) as container:
        require(len(container.streams.video) == 1, 'Expected exactly one video stream')
        stream = container.streams.video[0]
        metadata = {'codec': stream.codec_context.name, 'width': stream.width, 'height': stream.height,
                    'fps': str(stream.average_rate), 'audio_streams': len(container.streams.audio),
                    'extra_streams': len(container.streams) - 1 - len(container.streams.audio),
                    'codec_extradata_sha256': hashlib.sha256(stream.codec_context.extradata or b'').hexdigest()}
        for frame in container.decode(stream):
            require(frame.pts is not None and len(frames) < 24 * 30, 'Invalid or excessive decoded frame timing')
            pts = Fraction(frame.pts) * frame.time_base
            rgb = frame.to_ndarray(format='rgb24')
            frames.append({'pts_seconds': [pts.numerator, pts.denominator],
                           'rgb24_sha256': hashlib.sha256(rgb.tobytes()).hexdigest()})
            last = Image.fromarray(rgb)
            if first is None:
                first = last
    with av.open(str(path)) as container:
        for packet in container.demux(container.streams.video[0]):
            if packet.dts is not None:
                packets.append(hashlib.sha256(bytes(packet)).hexdigest())
    require(first is not None and packets, 'Video has no decoded frames or H264 packets')
    return {'metadata': metadata, 'frames': frames, 'packets': packets}, first, last


def copy_video_packets(source, target):
    with av.open(str(source)) as original, av.open(str(target), mode='w', format='mp4') as output:
        source_stream = original.streams.video[0]
        target_stream = output.add_stream_from_template(source_stream)
        for packet in original.demux(source_stream):
            if packet.dts is None:
                continue
            packet.stream = target_stream
            output.mux(packet)


def verify_equivalence(before, after, expected_frames):
    require(after['metadata']['audio_streams'] == 0 and after['metadata']['extra_streams'] == 0,
            'Delivery must contain only one video stream')
    for field in ('codec', 'width', 'height', 'fps', 'codec_extradata_sha256'):
        require(before['metadata'][field] == after['metadata'][field], f'Copied codec metadata changed: {field}')
    require(len(after['frames']) == expected_frames and before['frames'] == after['frames'],
            'Decoded RGB pixels or presentation timestamps changed')
    require(before['packets'] == after['packets'], 'H264 packet bytes changed; no encoding is permitted')


def write_json(path, value):
    with path.open('xb') as stream:
        stream.write(validation.json_bytes(value))


def prepare(plan):
    source, target, record = plan['source'], plan['target'], plan['record']
    new_destination(target, source)
    check_snapshot(plan['snapshot'])
    before, first, last = inspect_video(source)
    target.parent.mkdir(parents=True, exist_ok=True)
    new_destination(target, source)
    staging = target.parent / ('.cartoon-package-' + uuid.uuid4().hex)
    staging.mkdir()  # Inherit the actual output parent's ACL, not a private tempfile ACL.
    claimed_target = False
    try:
        (staging / 'qa').mkdir()
        video = staging / 'sample.mp4'
        copy_video_packets(source, video)
        after, _, _ = inspect_video(video)
        verify_equivalence(before, after, record['frames'])
        check_snapshot(plan['snapshot'])
        digest = sha(video)
        first.save(staging / 'qa/first-frame.png')
        last.save(staging / 'qa/last-frame.png')
        provenance = {
            'schema_version': 1, 'scene_id': SCENE, 'action': plan['action'],
            'from': record['from'], 'to': record['to'],
            'operation': 'H264 packet copy into video-only MP4; no re-encoding',
            'reason': 'Quiet cartoon motion; ordinary speech remains with application TTS.',
            'source_video': validation.relative(source), 'source_video_sha256': record['sha256'],
            'source_visual_review': record['review']['source'],
            'source_visual_review_sha256': record['review']['sha256'],
            'source_visual_review_snapshot': record['review']['snapshot'],
            'input_image': record['input_image'], 'video_sha256': digest,
            'decoded_frame_count': len(after['frames']), 'duration_seconds': record['duration_seconds'],
            'decoded_rgb_and_pts_identical_for_every_frame': True,
            'h264_packet_bytes_identical': True, 'codec_metadata': after['metadata'],
            'frame_checks': after['frames'], 'h264_packet_sha256': after['packets'],
            'audio_streams': 0, 'source_av_retained': True, 'video_reencoded': False,
            'user_video_acceptance': 'pending',
        }
        write_json(staging / 'provenance.json', provenance)
        write_json(staging / 'qa/visual-review.json', {
            'scene_id': SCENE, 'action': plan['action'], 'from': record['from'], 'to': record['to'],
            'video_sha256': digest, 'decision': record['review']['decision'], 'caption': '',
            'frames': record['frames'], 'duration_seconds': record['duration_seconds'],
            'input_image': record['input_image'],
            'visual_review_source': record['review']['source'],
            'visual_review_source_sha256': record['review']['sha256'],
            'equivalence_record': validation.relative(target / 'provenance.json'),
            'equivalence_record_sha256': sha(staging / 'provenance.json'),
            'visual_observation': 'The exact previously reviewed motion is retained; every decoded RGB frame, PTS and H264 packet is identical.',
            'audio_review': 'Delivery has no audio stream. Original generated AV is retained separately.',
            'user_video_acceptance': 'pending',
            'limits': ['This derivation does not approve a new motion or the removed audio.',
                       'Equal source/delivery frames do not establish seamless joins with other clips.'],
        })
        check_snapshot(plan['snapshot'])
        new_destination(target, source)
        # Claim exclusively even if another process creates this path during work.
        # Move only our prepared files; never replace an existing candidate.
        target.mkdir()
        claimed_target = True
        # Publish the review last so an incomplete copy is never mistaken for a
        # reviewed delivery merely because its MP4 arrived before its provenance.
        for name in ('sample.mp4', 'provenance.json', 'qa'):
            item = staging / name
            item.rename(target / item.name)
        return {'prepared': True, 'scene_id': SCENE, 'action': plan['action'],
                'video': validation.relative(target / 'sample.mp4'), 'video_sha256': digest,
                'frames': record['frames'], 'audio_streams': 0,
                'decoded_rgb_and_pts_identical_for_every_frame': True, 'h264_packet_bytes_identical': True,
                'installed': False, 'user_video_acceptance': 'pending'}
    except Exception:
        # Never remove or alter an existing output candidate. An interrupted
        # publication is intentionally retained for inspection, without reuse.
        if claimed_target:
            print(f'Incomplete new delivery retained for inspection: {target}')
        raise
    finally:
        resolved_staging = staging.resolve()
        require(resolved_staging == staging.absolute()
                and resolved_staging.is_relative_to(ROOT / 'output')
                and resolved_staging.parent == target.parent.resolve()
                and staging.name.startswith('.cartoon-package-'), 'Unexpected staging cleanup target')
        shutil.rmtree(staging)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--action', choices=ACTIONS, required=True)
    parser.add_argument('--source', type=Path, required=True, help='Reviewed original MP4 under project output')
    parser.add_argument('--output', type=Path, required=True, help='New independent delivery directory under project output')
    parser.add_argument('--prepare', action='store_true', help='Write the checked silent delivery; default is read-only')
    args = parser.parse_args()
    plan = make_plan(args.action, args.source, args.output)
    result = prepare(plan) if args.prepare else {
        'prepared': False, 'scene_id': SCENE, 'action': args.action,
        'source': validation.relative(plan['source']), 'source_video_sha256': plan['record']['sha256'],
        'output': validation.relative(plan['target']), 'from': plan['record']['from'], 'to': plan['record']['to'],
        'source_frames': plan['record']['frames'], 'source_audio_streams': plan['record']['audio_streams'],
        'will_copy_h264_without_encoding': True, 'delivery_equivalence_verified': False, 'installed': False,
    }
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == '__main__':
    main()
