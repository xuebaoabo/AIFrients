"""Prepare one local Qwen anchor image for the versioned Xiaomian sofa scene."""
import argparse
import importlib.util
from pathlib import Path
import shutil
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('desktop_life', ROOT / 'scripts/generate-desktop-life.py')
G = importlib.util.module_from_spec(spec)
spec.loader.exec_module(G)
DOCS = ROOT / 'docs/comfyui-desktop-life/xiaomian-sofa-v3'
COMMON = ('Edit this exact photograph. Keep the exact same fixed near camera, lens, crop, perspective, '
          'dark wall and black leather sofa, lighting and color. Do not zoom out or recenter. '
          'The left 42 percent remains empty wall and sofa. Exactly one clean 1024 by 576 photograph, '
          'no text, watermark, icons, subtitles, UI, new furniture or duplicated limbs. ')
PROMPTS = {
    'headroom': (
        'Outpaint ONLY the narrow gray TOP, LEFT and RIGHT padding of this photograph. '
        'The existing center image is already in its correct position and scale. Do not move or redraw it. '
        'Continue the same dark wall, black leather sofa and lighting seamlessly into the side strips. '
        'The top strip is dark wall with a small amount of the very top of the woman\'s hair naturally '
        'completed where it meets the current photo. Keep a small visible dark margin above all her hair. '
        'Preserve this exact adult woman, her realistic face, chestnut waves and forehead bangs, '
        'cream knitted dress, hands and seated pose. No new objects, no halo, seam, frame, gray border, '
        'duplicate hair, text or graphics.'
    ),
    'standing': COMMON + (
        'The SAME adult woman, about 27, has stood up directly in front of her previous seat on the RIGHT '
        'side of this sofa. This is the standing END POSE of the same shot. Her feet are on the floor '
        'outside the bottom of the close camera frame. She has a naturally upright adult body, same '
        'cream cable-knit round-neck long-sleeve knee-length dress, chestnut long waves and light fringe. '
        'Because the camera stays fixed at seated conversational height, her head and shoulders are '
        'naturally OUTSIDE ABOVE the top of the image. Do NOT shrink her whole body or zoom out to fit '
        'her face in. The upper edge crops through her upper torso; waist and skirt occupy the right '
        'half, her arms hang relaxed at her sides, and only the upper portions of her legs may be visible '
        'near the lower edge. Her width stays approximately the same as the seated adult\'s torso in '
        'the input. Keep the sofa backrest at exactly the same height and scale. There is no person '
        'remaining seated behind her. A natural physically plausible standing pose, not a giant body, '
        'tiny head, hovering person or full-body distant portrait.'
    ),
    'empty': COMMON + (
        'Remove the woman COMPLETELY, including all her hair, face, arms, hands, legs and cream clothes. '
        'The room is now empty because she has walked out through screen right. Reveal and naturally '
        'reconstruct only the black leather sofa seat/backrest that was hidden by her seated body. '
        'Match its existing leather folds and lighting. Preserve the rest of the photograph unchanged. '
        'There are ZERO people, zero body fragments, no cream-colored clothing, no ghost outline, '
        'no reflection, no cushion added in her place and no new furniture.'
    ),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kind', choices=tuple(PROMPTS), required=True)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--name', required=True)
    parser.add_argument('--pose-reference', type=Path)
    args = parser.parse_args()
    import re
    if not re.fullmatch(r'[a-z0-9_]+', args.name):
        raise ValueError('Use a versioned simple candidate name')
    source = G.inside(args.source, ROOT)
    workflow = DOCS / (args.name + '.api.json')
    if workflow.exists() or (G.OUTPUT / 'realistic' / args.name).exists():
        raise ValueError('Candidate exists; do not overwrite')
    target = G.RUNTIME / 'input/xiaomian_sofa_v3' / (args.name + '_source.png')
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.exists() and G.sha(target) != G.sha(source):
        raise ValueError('Different staged input exists')
    if not target.exists():
        shutil.copyfile(source, target)
    if args.kind == 'headroom':
        graph = G.read(ROOT / 'docs/comfyui-desktop-life/reference-v2/sofaclose_poster_v3.api.json')
        graph['2']['inputs'].update(width=992, height=558)
        del graph['17']
        graph['18']['inputs'].update(image=['2', 0], left=16, right=16, top=18, bottom=0, feathering=0)
    else:
        graph = G.read(ROOT / 'docs/comfyui-desktop-life/reference-v2/sofaclose_poster_v2.api.json')
    graph['1']['inputs']['image'] = target.relative_to(G.RUNTIME / 'input').as_posix()
    graph['9']['inputs']['prompt'] = PROMPTS[args.kind]
    if args.pose_reference:
        if args.kind != 'standing':
            raise ValueError('A pose-only reference is only supported for this standing anchor')
        reference = G.inside(args.pose_reference, ROOT)
        reference_target = target.with_name(args.name + '_pose_only.png')
        if reference_target.exists() and G.sha(reference_target) != G.sha(reference):
            raise ValueError('Different pose reference exists')
        if not reference_target.exists():
            shutil.copyfile(reference, reference_target)
        graph['17'] = {'class_type': 'LoadImage', 'inputs': {'image': reference_target.relative_to(G.RUNTIME / 'input').as_posix()}}
        graph['18'] = {'class_type': 'FluxKontextImageScale', 'inputs': {'image': ['17', 0]}}
        for entry in ('9', '10'):
            graph[entry]['inputs']['image2'] = ['18', 0]
        graph['9']['inputs']['prompt'] = (
            'Image 1 defines the adult woman, cream cable-knit dress, hair, ONE sofa and room. '
            'Image 2 is ONLY a guide to the close-camera standing crop: the woman\'s head is outside '
            'the top of the picture, and ONLY her torso, skirt and part of her legs are visible in front '
            'of the same sofa. Follow image 2\'s cropped standing framing while rendering the cream '
            'knit outfit and unchanged room from image 1. Do NOT copy the plaid skirt, stockings, '
            'other person, text, icons, desktop, logos or graphics in image 2. '
            + PROMPTS['standing'] +
            ' No head or face may be visible in this standing crop. No second sofa, floor, wide room, '
            'full-body portrait, split image or inset. It is one continuous close camera view.'
        )
    graph['14']['inputs'].update(seed=202609202240 + list(PROMPTS).index(args.kind), steps=4, cfg=1.0)
    DOCS.mkdir(parents=True, exist_ok=True)
    G.write(workflow, graph)
    G.write(DOCS / (args.name + '.prompt.json'), {
        'candidate': args.name, 'role': args.kind, 'source': source.relative_to(ROOT).as_posix(),
        'source_sha256': G.sha(source), 'positive': graph['9']['inputs']['prompt'], 'backend': 'local ComfyUI Qwen Image Edit',
        'pose_reference': {'source': reference.relative_to(ROOT).as_posix(), 'sha256': G.sha(reference)} if args.pose_reference else None,
        'scope': 'Anchor candidate for generated motion; not a generated video or installed runtime asset',
        'headroom_geometry': {'uniform_scale': '31/32', 'original_region': [16, 18, 1008, 576],
                             'original_scaled_pixels_restored': True} if args.kind == 'headroom' else None,
    })
    G.prepare(SimpleNamespace(workflow=workflow, style='realistic', name=args.name, kind='image', output_node='16'))


if __name__ == '__main__':
    main()
