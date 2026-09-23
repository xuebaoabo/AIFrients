"""Prepare an endpoint-bound cartoon Xiaomian greet, stand or sit; never starts GPU work."""
from __future__ import annotations

import argparse
import copy
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import re
import types

from PIL import Image, __version__ as PILLOW_VERSION

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('h3_cartoon_runner', ROOT / 'scripts/h3-staged-runner.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)
SCENE = 'cartoon_xiaomian_sofa_v1'
WIDTH, HEIGHT, FPS = 1024, 576, 24
REFERENCE = ROOT / 'output/character-resources/cartoon_xiaomian_sofa_v1/seated-draft-v1.png'
NORMALIZED = ROOT / 'output/character-resources/cartoon_xiaomian_sofa_v1/seated-ready-v1.png'
TEMPLATE = ROOT / 'output/character-resources/desktop_life_pilot_v1/realistic/sofaclose_h3_greet_1024_turbo8_v1/workflow-reference.api.json'
PROMPT = (
    'A single continuous gentle 2D hand-drawn anime animation of the exact fictional adult cartoon Xiaomian in the supplied first and last images. '
    'Strictly preserve her original 2D face, large warm brown anime eyes, small drawn nose and mouth, long brown wavy hair and bangs, '
    'thin clean illustration outlines, soft cel and watercolor-like shading, stylized body proportions and cream cable-knit home dress. '
    'The approved image is the character model sheet. Do not convert her into a real human, a realistic face, skin pores, live action, '
    'a 3D doll, a different anime character or a different drawing style. '
    'Keep the exact fixed camera, composition, gray fabric sofa, cushions, plants, wall pictures, floor lamp and warm indoor lighting unchanged. '
    'She remains seated in the same place on the right with both hands resting together on her lap throughout. '
    'She looks warmly at the viewer, gently blinks once and gives one very small friendly greeting nod with a soft closed-mouth smile. '
    'Only subtle breathing and a little natural hair settling accompany the gesture. She returns calmly to the exact final seated reference pose. '
    'No standing, waving arms, large torso movement, camera movement, zoom, cuts, dissolves, double face, duplicate limbs, moving furniture or outfit changes. '
    'No lip-synced words or speaking mouth motion. No text, subtitles, icons, interface or watermark. '
    'Audio: near silence, minimal quiet indoor room tone only; no speech, singing, music or other voices. The application supplies its own TTS separately.'
)
ACTION_IDS = {'greet': 'greet', 'stand': 'stand_cream', 'sit': 'sit_cream'}
STATES = {'greet': ('seated_cream', 'seated_cream'),
          'stand': ('seated_cream', 'standing_cream'),
          'sit': ('standing_cream', 'seated_cream')}
ACTION_COMMON = (
    'A single continuous gentle 2D hand-drawn anime animation of the exact fictional adult cartoon Xiaomian in the supplied first and last images. '
    'Strictly preserve her original 2D face, large warm brown anime eyes, small drawn nose and mouth, long brown wavy hair and bangs, '
    'thin clean illustration outlines, soft cel and watercolor-like shading, stylized body proportions and cream cable-knit home dress. '
    'Do not convert her into a real human, skin pores, live action, a 3D doll, a different anime character or a different drawing style. '
    'Keep the exact fixed camera, perspective, composition, gray fabric sofa, cushions, plants, wall pictures, floor lamp and warm indoor lighting unchanged. '
    'Her head may naturally extend above the fixed near camera frame while standing. Never zoom out or tilt the camera to keep her head visible. '
)
MOVEMENTS = {
    'stand': ('Starting from the exact seated first frame, she gently separates her hands, leans forward slightly for balance, '
              'shifts her weight onto her feet and stands up directly in front of her place on the right side of the sofa. '
              'Complete the rise during the first half of the clip, then settle fully upright in the exact final reference standing pose. '
              'Hold this standing pose throughout the entire second half, facing the viewer, arms resting by her sides. '
              'No steps, turning, walking, exit, lateral drift or sitting back down. '),
    'sit': ('Starting from the exact standing first frame, she gently bends her knees and hips and lowers herself onto the right side of the sofa. '
            'Her hands move naturally for balance, then rest together on her lap. Complete sitting during the first half, '
            'then hold the exact final reference seated pose, facing the viewer with a soft closed-mouth smile. '
            'No standing again, walking, turning, exit or lateral drift. '),
}
ACTION_END = ('No cuts, dissolves, double face, duplicate limbs, moving furniture, outfit changes or anatomy deformation. '
              'No lip-synced words or speaking mouth motion. No text, subtitles, icons, interface or watermark. '
              'Audio: near silence, minimal quiet indoor room tone only; no speech, singing, music or other voices. The application supplies its own TTS separately.')


def build_prompt(action):
    return PROMPT if action == 'greet' else ACTION_COMMON + MOVEMENTS[action] + ACTION_END


def validate_action_inputs(action, from_video, last_image, last_image_sha256):
    if action == 'greet':
        if from_video is not None or last_image is not None or last_image_sha256 is not None:
            raise ValueError('Greeting keeps its original approved same-image reference contract')
    elif from_video is None or last_image is None or not re.fullmatch(r'[0-9a-f]{64}', last_image_sha256 or ''):
        raise ValueError('Stand and sit require --from-video plus --last-image and its exact --last-image-sha256')


def validate_prior_review(review, digest, expected_state):
    action = next((key for key, value in ACTION_IDS.items() if value == review.get('action')), None)
    decision = 'usable_native_av_preview' if action == 'greet' else 'usable_sofa_transition_candidate'
    if (action is None or review.get('scene_id') != SCENE or review.get('video_sha256') != digest
            or review.get('decision') != decision or (review.get('from'), review.get('to')) != STATES.get(action)
            or review.get('to') != expected_state or review.get('caption') != ''):
        raise ValueError('Previous video requires a matching cartoon scene/action/state review bound to these exact bytes and an empty caption')


def inspect_prior_video(path, expected_state):
    import av
    path = runner.inside(path, ROOT / 'output')
    review_path = path.parent / 'qa/visual-review.json'
    review = runner.read(review_path)
    digest = runner.sha(path)
    validate_prior_review(review, digest, expected_state)
    count, last = 0, None
    with av.open(str(path)) as source:
        if len(source.streams.video) != 1:
            raise ValueError('Expected one prior video stream')
        for frame in source.decode(video=0):
            count += 1
            if count > FPS * 15:
                raise ValueError('Prior action exceeds the bounded 15-second scope')
            last = frame
    if last is None or (last.width, last.height) != (WIDTH, HEIGHT):
        raise ValueError('Prior action must decode actual 1024x576 frames')
    image = last.to_image().convert('RGB')
    buffer = io.BytesIO(); image.save(buffer, format='PNG')
    data = buffer.getvalue()
    return data, {'source_video': str(path), 'source_video_sha256': digest,
                  'source_review_sha256': runner.sha(review_path), 'source_scene_id': SCENE,
                  'source_action': review['action'], 'source_from': review['from'], 'source_to': review['to'],
                  'frame_index': count - 1, 'frame_pts': last.pts, 'time_base': str(last.time_base),
                  'time_seconds': float(last.time or 0), 'width': WIDTH, 'height': HEIGHT,
                  'decoded_rgb_sha256': hashlib.sha256(image.tobytes()).hexdigest(),
                  'extracted_png_sha256': hashlib.sha256(data).hexdigest()}


def normalization_geometry(size):
    width, height = size
    if width <= 0 or height <= 0:
        raise ValueError('Reference dimensions must be positive')
    scale = max(WIDTH / width, HEIGHT / height)
    crop_width, crop_height = WIDTH / scale, HEIGHT / scale
    left, top = (width - crop_width) / 2, (height - crop_height) / 2
    removed = max(1 - crop_width / width, 1 - crop_height / height)
    if removed > .02:
        raise ValueError('Reference aspect differs too much from 16:9; do not crop or stretch an approved composition')
    return {'source_size': [width, height], 'output_size': [WIDTH, HEIGHT],
            'crop_ltrb': [left, top, left + crop_width, top + crop_height],
            'uniform_scale_x': scale, 'uniform_scale_y': scale,
            'maximum_cropped_fraction': removed, 'method': 'One uniform Lanczos resize with a centered subpixel aspect crop; no stretching'}


def normalized_reference(source, destination=NORMALIZED):
    source = runner.inside(source, ROOT / 'output')
    with Image.open(source) as original:
        geometry = normalization_geometry(original.size)
        if 'A' in original.getbands() and original.getchannel('A').getextrema() != (255, 255):
            raise ValueError('The approved complete-room reference must be opaque')
        result = original.convert('RGB').resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS,
                                               box=tuple(geometry['crop_ltrb']))
    buffer = io.BytesIO()
    result.save(buffer, format='PNG')
    data = buffer.getvalue()
    record = {'source': str(source), 'source_sha256': runner.sha(source),
              'normalized': str(destination), 'normalized_sha256': hashlib.sha256(data).hexdigest(),
              'pillow_version': PILLOW_VERSION, **geometry,
              'scope': 'Technical canvas normalization only; no character, face, clothing, background or style regeneration.'}
    return data, record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--name', required=True)
    parser.add_argument('--action', choices=tuple(STATES), default='greet')
    source = parser.add_mutually_exclusive_group()
    source.add_argument('--image', type=Path)
    source.add_argument('--from-video', type=Path)
    parser.add_argument('--last-image', type=Path)
    parser.add_argument('--last-image-sha256')
    parser.add_argument('--seed', type=int, required=True)
    parser.add_argument('--frames', type=int, default=73)
    parser.add_argument('--prepare', action='store_true', help='Write one new candidate; does not execute a model')
    args = parser.parse_args()
    if not re.fullmatch(r'cartoon_[a-z0-9_]+', args.name):
        raise ValueError('Use a unique cartoon_ prefixed candidate name')
    if not 0 <= args.seed < 2**64:
        raise ValueError('Seed must be an unsigned 64-bit integer')
    validate_action_inputs(args.action, args.from_video, args.last_image, args.last_image_sha256)
    target = runner.output_root('cartoon') / args.name
    inputs = ROOT / 'output/character-resources/h3-action-inputs' / args.name
    source_receipt = None
    if args.action == 'greet':
        data, normalization = normalized_reference(args.image or REFERENCE)
        first = last = NORMALIZED
        last_data = data
    else:
        data, source_receipt = inspect_prior_video(args.from_video, STATES[args.action][0])
        first, last = inputs / 'prior-last-frame.png', inputs / 'normalized-tail.png'
        if runner.sha(args.last_image) != args.last_image_sha256:
            raise ValueError('Last-image SHA256 does not match the approved tail reference')
        last_data, normalization = normalized_reference(args.last_image, last)
    workflow = copy.deepcopy(runner.read(TEMPLATE))
    workflow['1']['inputs']['image'] = 'first-frame.png'
    workflow['18'] = {'class_type': 'LoadImage', 'inputs': {'image': 'last-frame.png'}}
    workflow['6']['inputs'].update(prompt=build_prompt(args.action), width=WIDTH, height=HEIGHT, length=args.frames,
                                   first_frame=['1', 0], last_frame=['18', 0])
    workflow['10']['inputs']['noise_seed'] = args.seed
    workflow['15']['inputs']['filename_prefix'] = args.name
    runner.validate_graph(workflow)
    plan = {'prepared': False, 'gpu_submitted': False, 'name': args.name, 'scene_id': SCENE,
            'output_family': 'cartoon', 'action': ACTION_IDS[args.action], 'command_action': args.action,
            'expected_start_state': STATES[args.action][0], 'expected_end_state': STATES[args.action][1],
            'expected_caption': '', 'gesture': 'one gentle blink and a small greeting nod; hands remain on lap' if args.action == 'greet' else MOVEMENTS[args.action],
            'style': 'approved 2D anime illustration; no photorealistic conversion',
            'first_image': str(first), 'last_image': str(last),
            'first_image_sha256': hashlib.sha256(data).hexdigest(),
            'last_image_sha256': normalization['normalized_sha256'],
            'normalization': normalization, 'frames': args.frames, 'fps': FPS,
            'duration_seconds': args.frames / FPS, 'seed': args.seed,
            'audio_intent': 'No fixed dialogue; near-silent room tone only. Preserve application TTS.',
            'next_steps': 'Generate and review only this first cartoon greeting, then stop all GPU/CPU work as requested. Do not start standing, sitting, leaving or outfit videos in this session.'}
    if source_receipt is not None:
        plan['source_video_endpoint'] = source_receipt
        plan['next_steps'] = 'Review every output frame before preparing the successor from its actual decoded endpoint. This session covers only stand and sit; no exit or outfit work. User video acceptance remains separate.'
    if args.prepare:
        if target.exists() or inputs.exists():
            raise ValueError('Candidate already exists; use a new version without overwriting')
        if args.action == 'greet' and NORMALIZED.exists() and NORMALIZED.read_bytes() != data:
            raise ValueError('A different normalized approved reference already exists; do not replace it')
        inputs.mkdir(parents=True)
        first.parent.mkdir(parents=True, exist_ok=True)
        if not first.exists():
            first.write_bytes(data)
        if last != first:
            last.write_bytes(last_data)
        runner.write(last.with_suffix('.normalization.json'), normalization)
        runner.write(inputs / 'workflow.api.json', workflow)
        runner.prepare(types.SimpleNamespace(name=args.name, workflow=inputs / 'workflow.api.json',
                                             image=first, last_image=last,
                                             output_family='cartoon', scene_id=SCENE))
        plan['prepared'] = True
        runner.write(target / 'action-plan.json', plan)
    print(json.dumps(plan, ensure_ascii=True, indent=2))


if __name__ == '__main__':
    main()
