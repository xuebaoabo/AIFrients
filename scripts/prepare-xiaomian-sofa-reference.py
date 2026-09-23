"""Prepare a versioned local Qwen edit using Xiaomian's accepted design reference."""
from __future__ import annotations
import importlib.util
import argparse
from pathlib import Path
import shutil
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('desktop_life', ROOT / 'scripts/generate-desktop-life.py')
G = importlib.util.module_from_spec(spec)
spec.loader.exec_module(G)
NAME = 'xiaomian_sofa_v3_seated_v1'
DOCS = ROOT / 'docs/comfyui-desktop-life/xiaomian-sofa-v3'
PROMPT = (
    'Edit image 1 into a photorealistic ADULT human interpretation of the fictional character Xiaomian '
    'whose design is shown in image 2. Image 1 is the scene and composition target. Image 2 is ONLY '
    'the character design reference for hairstyle, warm brown color palette, gentle personality and '
    'cream knitted clothing. The output must remain a live-action photograph of one adult East Asian '
    'woman about 27 years old, with natural adult proportions and realistic skin, never anime or a doll. '
    'Keep the exact fixed frontal camera, crop, black leather sofa, dark charcoal wall, sofa folds and '
    'lighting of image 1. Keep the woman seated in the same position at about 68 percent of image width, '
    'her whole head inside the image with a small strip of wall above her hair, hands gently together '
    'on her lap. The LEFT 42 percent remains empty dark wall and empty black sofa. Do not zoom out. '
    'Make her look recognizably closer to Xiaomian: long chestnut-brown hair with soft loose waves '
    'falling over both shoulders and down her back, light airy forehead bangs with a gentle central '
    'part like image 2, warm brown eyes of NORMAL realistic adult size, a softly rounded oval face, '
    'gentle cheeks, natural small nose, subtle pink cheeks and a small calm CLOSED-MOUTH smile. '
    'Keep her an adult with a warm, approachable, sweet expression and direct natural eye contact. '
    'Replace the striped top and black trousers with Xiaomian\'s CREAM cable-knit sweater dress: '
    'long sleeves to the wrists, modest closed round neckline, softly fitted waist, relaxed knee-length '
    'skirt fabric over her seated lap, fine realistic knitted texture. Only her head, torso, arms and '
    'lap are visible in this close camera view. No striped fabric remains. Five natural fingers per '
    'hand, relaxed and lightly clasped, no elaborate gesture. No added necklace, props or furniture. '
    'Preserve photographic lighting, natural skin texture, adult facial anatomy and realistic hair '
    'strands; do NOT transfer anime linework, oversized eyes, oversized head, tiny body or plastic '
    'skin from image 2. Exactly one person and one clean edge-to-edge 16:9 photograph, 1024 by 576. '
    'No text, subtitles, watermark, logos, desktop icons, taskbar, interface, decorative graphics, '
    'duplicate person, ghosted old hair or extra limbs.'
)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--variant', choices=('base', 'fringe'), default='base')
    args = parser.parse_args()
    name = NAME if args.variant == 'base' else 'xiaomian_sofa_v3_seated_v2'
    prompt = PROMPT if args.variant == 'base' else (
        'Edit ONLY the hairstyle of the adult woman in image 1 to make it closer to Xiaomian in image 2. '
        'Keep the exact same adult woman\'s face, facial geometry, realistic brown eyes, smile, skin, body, '
        'seated pose, hands, cream cable-knit dress, camera, framing, light, black leather sofa and dark wall '
        'from image 1 unchanged. She remains a realistic adult woman about 27 years old. '
        'Replace her mostly exposed forehead hairstyle with a clearly visible light airy CURTAIN FRINGE: '
        'soft chestnut-brown bangs sweep down across the forehead to just above the eyebrows, with a '
        'small gentle gap near the center. Match the flowing curved fringe and long soft waves in the '
        'character reference, translated into realistic individual hair strands. The bangs must be '
        'clearly present across the forehead, not only two tiny wisps on an otherwise bare forehead. '
        'Lengthen the soft chestnut waves over both shoulders to her waist/lap, keeping the same hair '
        'color and realistic thickness. Keep her face and eyes unobscured and the entire hair inside '
        'the image. Maintain the exact subject position and image size. Image 2 is hairstyle reference '
        'only: do not import cartoon proportions, oversized eyes, outlines or childlike anatomy. '
        'No other changes, no new accessories, text, logos, watermark, graphic overlay or extra person.'
    )
    DOCS.mkdir(parents=True, exist_ok=True)
    workflow = DOCS / (name + '.api.json')
    if workflow.exists() or (G.OUTPUT / 'realistic' / name).exists():
        raise ValueError('Candidate already exists; choose a new version instead of overwriting it')
    sources = [
        (ROOT / 'assets/scenes/realistic_sofa_close_v2/poster.png' if args.variant == 'base'
         else G.OUTPUT / 'realistic' / NAME / 'poster.png', 'scene_target'),
        (ROOT / 'build/comfyui-validation/input/desktop_life_pilot_v1/xiaomian_reference.png', 'accepted_design'),
    ]
    records = []
    for source, role in sources:
        target = G.RUNTIME / 'input/xiaomian_sofa_v3' / (name + '_' + role + '.png')
        target.parent.mkdir(parents=True, exist_ok=True)
        if target.exists() and G.sha(target) != G.sha(source):
            raise ValueError('A different reference is already present')
        if not target.exists():
            shutil.copyfile(source, target)
        records.append({'role': role, 'source': source.relative_to(ROOT).as_posix(), 'sha256': G.sha(source)})
    graph = G.read(ROOT / 'docs/comfyui-desktop-life/reference-v2/sofaclose_poster_v2.api.json')
    graph['1']['inputs']['image'] = f'xiaomian_sofa_v3/{name}_scene_target.png'
    graph['17'] = {'class_type': 'LoadImage', 'inputs': {'image': f'xiaomian_sofa_v3/{name}_accepted_design.png'}}
    graph['18'] = {'class_type': 'FluxKontextImageScale', 'inputs': {'image': ['17', 0]}}
    for node in ('9', '10'):
        graph[node]['inputs']['image2'] = ['18', 0]
    graph['9']['inputs']['prompt'] = prompt
    graph['14']['inputs'].update(seed=202609202230 if args.variant == 'base' else 202609202231, steps=4, cfg=1.0)
    G.write(workflow, graph)
    G.write(DOCS / (name + '.prompt.json'), {
        'use_case': 'identity-preserve', 'backend': 'local ComfyUI Qwen Image Edit 2511',
        'candidate': name, 'input_roles': records, 'positive': prompt,
        'invariants': ['adult photorealism', 'black sofa and camera', 'right-side composition', 'accepted source sprites unchanged'],
        'requested_changes': ['Xiaomian chestnut waves and light bangs', 'gentle adult face', 'cream cable-knit dress'],
        'scope': 'New versioned mother image; do not replace accepted v2 or character sprites',
    })
    G.prepare(SimpleNamespace(workflow=workflow, style='realistic', name=name, kind='image', output_node='16'))


if __name__ == '__main__':
    main()
