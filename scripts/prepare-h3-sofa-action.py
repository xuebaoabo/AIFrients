"""Prepare one endpoint-aware H3 sofa action; never submit or run GPU work."""
from __future__ import annotations
import argparse
import copy
import hashlib
import importlib.util
import json
from pathlib import Path
import types

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('h3_staged_runner', ROOT / 'scripts/h3-staged-runner.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)
TEMPLATE = ROOT / 'output/character-resources/desktop_life_pilot_v1/realistic/sofaclose_h3_greet_1024_turbo8_v1/workflow-reference.api.json'
SCENE = 'realistic_xiaomian_sofa_v3'
ACTION_IDS = {'greet':'greet','stand':'stand_cream','leave':'leave_cream','return':'return_cream','sit':'sit_cream',
              'change_blue':'change_blue','sit_blue':'sit_blue','stand_blue':'stand_blue',
              'leave_blue':'leave_blue','return_blue':'return_blue','change_cream':'change_cream','greet_blue':'greet_blue'}
STATES = {
    'greet': ('seated_cream', 'seated_cream'),
    'stand': ('seated_cream', 'standing_cream'),
    'leave': ('standing_cream', 'away_cream'),
    'return': ('away_cream', 'standing_cream'),
    'sit': ('standing_cream', 'seated_cream'),
    'change_blue': ('away_cream', 'standing_blue'),
    'sit_blue': ('standing_blue', 'seated_blue'),
    'stand_blue': ('seated_blue', 'standing_blue'),
    'leave_blue': ('standing_blue', 'away_blue'),
    'return_blue': ('away_blue', 'standing_blue'),
    'change_cream': ('away_blue', 'standing_cream'),
    'greet_blue': ('seated_blue', 'seated_blue'),
}
OUTFIT_ACTIONS = frozenset(('change_blue','sit_blue','stand_blue','leave_blue','return_blue','change_cream'))
BLUE_SOURCE_ACTIONS = OUTFIT_ACTIONS | {'greet_blue'}
SPOKEN_ACTIONS = frozenset(('greet','greet_blue'))
OUTFITS = {'cream':'cream knitted everyday dress',
           'blue':'light-blue cable-knit home dress'}
COMMON = ('A single continuous photorealistic shot in the exact same dark-wall living room and black leather sofa. '
          'Preserve the fictional adult woman, age 27, and her identity, hairstyle, outfit and body proportions from the provided reference images. '
          'Keep the exact camera, lens, perspective, lighting, furniture and left-side empty space fixed. '
          'She has the same long brown softly wavy hair, light wispy bangs and {outfit} as the provided Xiaomian reference; do not invent a different person or outfit. '
          'Natural physical movement with weight shifts, articulated knees and hands, and continuous contact with the floor/sofa. '
          'No camera movement, zoom, cuts, dissolves, teleporting, duplicate person, outfit morphing, floating limbs or background redesign. '
          'No text, subtitles, icons, UI, captions or watermark. ')
PROMPTS = {
    'greet': ('She remains seated on the right, looks toward the viewer and gently says in Mandarin Chinese, "你回来了，今天想一起做什么？" '
              'Use a soft natural adult female voice, with her own mouth movements accompanying the line. '
              'A small warm smile, natural breathing and one blink; keep torso and hands nearly still. '
              'She finishes the line and returns calmly to the final reference seated pose, mouth at rest. No standing or large forward lean. '
              'Quiet room tone; no music or other voices.'),
    'stand': ('Starting from the exact seated first frame, she calmly places her hands naturally for balance, shifts her weight onto her feet and stands up in front of the right side of the sofa. '
              'Her head may naturally extend above the fixed near camera frame as she stands; do not zoom out to keep her head visible. '
              'Complete the rise during the first half of the clip, then remain fully upright in exactly the same place, facing straight toward the camera, arms resting by her sides. '
              'Hold this settled standing posture for the entire second half and the final frame. No steps, no turning, no walking, no exit and no lateral drift. '
              'Audio: quiet room tone and subtle natural clothing/sofa movement only, no speech, music or other voices.'),
    'leave': ('Starting from the exact standing first frame, she naturally turns slightly and walks completely out of frame through screen right. '
              'Maintain her anatomy and clothing throughout the exit. End with the unchanged empty black sofa and dark wall; stay empty and still for the final moment. '
              'Do not return or change clothing within this clip. Audio: quiet room tone and gentle footsteps only, no speech, music or other voices.'),
    'return': ('Starting from the empty room in the first frame, the exact adult woman shown in the last reference walks in naturally from screen right. '
               'She approaches her position in front of the right side of the sofa, turns toward the viewer, and finishes standing still in the last reference pose and outfit. '
               'The camera remains fixed; her head may be outside its top edge while standing. No sitting yet, no clothing transformation. '
               'Audio: quiet room tone and gentle footsteps only, no speech, music or other voices.'),
    'sit': ('Starting from the exact standing first frame, she naturally bends her knees and hips, lowers her body, and sits on the right side of the sofa. '
            'Her hands move naturally for balance, then rest on her lap. She finishes in the final reference seated pose, facing the viewer, with a calm small smile and still mouth. '
            'No camera movement or clothing transformation. Audio: quiet room tone and subtle clothing/sofa sounds only, no speech, music or other voices.'),
}
for _new_action,_movement in (('sit_blue','sit'),('stand_blue','stand'),('leave_blue','leave'),('return_blue','return')):
    PROMPTS[_new_action] = PROMPTS[_movement]
PROMPTS['greet_blue'] = PROMPTS['greet']
PROMPTS['change_blue'] = ('The first frame is the empty room after she has left. She has already changed clothing completely outside the camera view. '
    'Wearing the exact light-blue cable-knit home dress in the last reference, she walks in naturally from screen right, '
    'approaches the right side of the sofa, faces the viewer and comes to a complete stop in the final standing pose. '
    'Keep her identity, brown wavy hair, bangs and body proportions unchanged. Her head may naturally be above the fixed near camera. '
    'The clothing change itself is never shown: no dressing, undressing, fabric morphing, cream outfit appearing in frame, fades or teleporting. '
    'Remain standing; no sitting or second exit. Audio: quiet room tone and gentle footsteps only, no speech, music or other voices.')
PROMPTS['change_cream'] = ('The first frame is the empty room after she has left in her blue outfit. She has already changed clothing completely outside the camera view. '
    'Wearing the exact cream cable-knit dress in the last reference, she walks in naturally from screen right, '
    'approaches the right side of the sofa, faces the viewer and comes to a complete stop in the final standing pose. '
    'Keep her identity, brown wavy hair, bangs and body proportions unchanged. Her head may naturally be above the fixed near camera. '
    'The clothing change itself is never shown: no dressing, undressing, fabric morphing, blue outfit appearing in frame, fades or teleporting. '
    'Remain standing; no sitting or second exit. Audio: quiet room tone and gentle footsteps only, no speech, music or other voices.')


def build_prompt(action):
    outfit = STATES[action][1].rsplit('_',1)[1]
    return COMMON.format(outfit=OUTFITS[outfit]) + PROMPTS[action]


def expected_caption(action):
    return '你回来了，今天想一起做什么？' if action in SPOKEN_ACTIONS else ''


def default_frames(action):
    return 107 if action in SPOKEN_ACTIONS else 73


def validate_action_inputs(action,from_video,last_image):
    if action in BLUE_SOURCE_ACTIONS and from_video is None:
        raise ValueError('Outfit actions require a reviewed --from-video endpoint, not an arbitrary first image')
    if action=='greet_blue' and last_image is not None:
        raise ValueError('greet_blue uses the same actual previous-video endpoint as both first and last images; omit --last-image')
    if action in ('return','sit') or action in OUTFIT_ACTIONS:
        if last_image is None:
            raise ValueError('This action requires a reviewed last image for its final pose/outfit')


def validate_prior_review(review, digest, expected_state=None):
    action = next((key for key,value in ACTION_IDS.items() if value == review.get('action')), None)
    if action is None: raise ValueError('Previous review has no known Xiaomian sofa action')
    decision = 'usable_native_av_preview' if action in SPOKEN_ACTIONS else 'usable_sofa_transition_candidate'
    if (review.get('scene_id') != SCENE or review.get('video_sha256') != digest or review.get('decision') != decision
            or (review.get('from'),review.get('to')) != STATES[action]):
        raise ValueError('Previous clip must have a matching scene/action/state visual review bound to these exact bytes')
    if expected_state is not None and review['to'] != expected_state:
        raise ValueError('Previous clip does not end in the required state for this action')
    caption = review.get('caption','')
    if not isinstance(caption,str): raise ValueError('Reviewed caption must be text')
    if action not in SPOKEN_ACTIONS and caption.strip():
        raise ValueError('Quiet physical actions cannot inherit a spoken greeting caption')


def inspect_prior_video(path, expected_state=None):
    import av
    path = runner.inside(path, ROOT / 'output')
    review = runner.read(path.parent / 'qa/visual-review.json')
    digest = runner.sha(path)
    validate_prior_review(review, digest, expected_state)
    frame_count = 0
    last = None
    with av.open(str(path)) as source:
        if len(source.streams.video) != 1: raise ValueError('Expected one video stream')
        for frame in source.decode(video=0):
            frame_count += 1
            if frame_count > 24 * 15: raise ValueError('Prior action exceeds the bounded 15-second scope')
            last = frame
    if last is None: raise ValueError('Prior action has no decoded video frames')
    image = last.to_image().convert('RGB')
    return image, {'source_video': str(path), 'source_video_sha256': digest,
                   'source_review_sha256': runner.sha(path.parent / 'qa/visual-review.json'),
                   'source_scene_id':review['scene_id'],'source_action':review['action'],
                   'source_from':review['from'],'source_to':review['to'],
                   'frame_index': frame_count - 1, 'frame_pts': last.pts, 'time_base': str(last.time_base),
                   'time_seconds': float(last.time or 0), 'width': image.width, 'height': image.height,
                   'decoded_rgb_sha256': hashlib.sha256(image.tobytes()).hexdigest()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--name', required=True)
    parser.add_argument('--action', choices=tuple(STATES), required=True)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--image', type=Path)
    source.add_argument('--from-video', type=Path)
    parser.add_argument('--last-image', type=Path)
    parser.add_argument('--seed', type=int, required=True)
    parser.add_argument('--frames', type=int, help='Default: 107 for spoken greet, 73 for the first quiet-action trial')
    parser.add_argument('--prepare', action='store_true', help='Write a new candidate and its input receipts; still does not run GPU work')
    args = parser.parse_args()
    if args.frames is None: args.frames = default_frames(args.action)
    import re
    if not re.fullmatch(r'[a-z0-9_]+', args.name): raise ValueError('Use a simple versioned candidate name')
    if args.seed < 0 or args.seed >= 2**64: raise ValueError('Seed must be an unsigned 64-bit integer')
    validate_action_inputs(args.action,args.from_video,args.last_image)
    target = runner.OUT / args.name
    inputs = ROOT / 'output/character-resources/h3-action-inputs' / args.name
    extracted, source_receipt = (inspect_prior_video(args.from_video, STATES[args.action][0]) if args.from_video else (None, None))
    first = inputs / 'prior-last-frame.png' if extracted is not None else runner.inside(args.image, ROOT)
    last = runner.inside(args.last_image, ROOT) if args.last_image else (first if args.action in SPOKEN_ACTIONS else None)
    for path in (first, last):
        if path is not None and path != inputs / 'prior-last-frame.png' and not path.is_file():
            raise ValueError('Missing reference image: ' + str(path))
    endpoint_metadata = None
    if args.action in BLUE_SOURCE_ACTIONS:
        from PIL import Image
        if extracted.size != (1024,576):
            raise ValueError('Outfit source video must have the established 1024x576 canvas')
        if args.action=='greet_blue':
            import io
            encoded=io.BytesIO();extracted.save(encoded,format='PNG')
            tail_digest=hashlib.sha256(encoded.getvalue()).hexdigest()
        else:
            with Image.open(last) as image:
                if image.size != (1024,576):
                    raise ValueError('Outfit tail image must preserve the established 1024x576 canvas')
                image.verify()
            tail_digest=runner.sha(last)
        endpoint_metadata = {'expected_pose':STATES[args.action][1],
                             'expected_outfit':STATES[args.action][1].rsplit('_',1)[1],
                             'sha256':tail_digest,'canvas':[1024,576],
                             'review_requirement':'Root must visually approve this exact final-pose/outfit reference; canvas/hash checks alone do not approve its content.'}
        if args.action=='greet_blue':endpoint_metadata['source']='same reviewed actual video endpoint as the first image'
    workflow = copy.deepcopy(runner.read(TEMPLATE))
    workflow['1']['inputs']['image'] = 'first-frame.png'
    workflow['6']['inputs'].update(prompt=build_prompt(args.action), width=1024, height=576, length=args.frames)
    workflow['10']['inputs']['noise_seed'] = args.seed
    workflow['15']['inputs']['filename_prefix'] = args.name
    if last is not None:
        workflow['18'] = {'class_type': 'LoadImage', 'inputs': {'image': 'last-frame.png'}}
        workflow['6']['inputs']['last_frame'] = ['18', 0]
    runner.validate_graph(workflow)
    plan = {'prepared': False, 'gpu_submitted': False, 'name': args.name, 'scene_id': SCENE,
            'action': ACTION_IDS[args.action], 'command_action': args.action,
            'expected_start_state': STATES[args.action][0], 'expected_end_state': STATES[args.action][1],
            'expected_caption': expected_caption(args.action),
            'first_image': str(first), 'last_image': str(last) if last else None,
            'source_video_endpoint': source_receipt, 'frames': args.frames, 'fps': 24,
            'duration_seconds': args.frames / 24, 'seed': args.seed,
            'next_steps': 'Review the complete output, then extract its actual decoded last frame for the successor. Endpoint conditioning reduces drift; it does not guarantee pixel-identical endpoints or seamless transitions.'}
    if endpoint_metadata is not None:plan['outfit_endpoint']=endpoint_metadata
    if args.prepare:
        if target.exists() or inputs.exists(): raise ValueError('Version already exists; use a new candidate name, never overwrite')
        inputs.mkdir(parents=True)
        if extracted is not None:
            extracted.save(first)
            source_receipt['extracted_png_sha256'] = runner.sha(first)
        runner.write(inputs / 'workflow.api.json', workflow)
        runner.prepare(types.SimpleNamespace(name=args.name, workflow=inputs / 'workflow.api.json', image=first, last_image=last))
        plan.update(prepared=True, first_image_sha256=runner.sha(first), last_image_sha256=runner.sha(last) if last else None)
        runner.write(target / 'action-plan.json', plan)
    print(json.dumps(plan, ensure_ascii=True, indent=2))


if __name__ == '__main__':
    main()
