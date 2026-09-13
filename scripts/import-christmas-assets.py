"""Validate and install christmas expressions and walking PNGs without replacing other outfits.

New directories only: an existing file must already match the delivery exactly.
Reruns are safe, while manually changed runtime files are never overwritten.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
from pathlib import Path

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
DIRECTIONS = ('front','front_right','right','back_right','back','back_left','left','front_left')
EXPRESSIONS = ('idle','smile','happy','shy','thinking','surprised','sad','sleepy','wink','starry','question')
DURATIONS = [185,175,165,185,185,175,165,185]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def image(path, *, source_expression=False):
    with Image.open(path) as im:
        if im.mode != 'RGBA' or im.size != (1024,1536):
            raise ValueError(f'Expected transparent RGBA 1024x1536: {path}')
        low, high = im.getchannel('A').getextrema()
        # The supplied christmas idle peaks at alpha 254. Expressions preserve it
        # exactly; newly keyed walking sprites require fully opaque foreground.
        if low != 0 or (high < 250 if source_expression else high != 255):
            raise ValueError(f'Unexpected transparent sprite alpha: {path}')
        return np.asarray(im).copy()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--walk', type=Path, required=True)
    parser.add_argument('--expressions', type=Path, default=ROOT/'output/character-resources/christmas_expressions_v1')
    parser.add_argument('--runtime-root', type=Path, help='Also sync to this project build directory')
    args = parser.parse_args()
    walk, expressions = args.walk.resolve(), args.expressions.resolve()
    roots = [ROOT]
    if args.runtime_root:
        runtime = args.runtime_root.resolve()
        if not runtime.is_relative_to(ROOT/'build') or runtime == ROOT/'build':
            parser.error('Runtime root must be a build subdirectory inside this project')
        roots.append(runtime)
    original_idle = ROOT/'assets/characters/xiaomian/character_pack_v03/christmas_v1/idle.png'
    idle = image(original_idle, source_expression=True)
    mask = np.asarray(Image.open(expressions/'audit/feature-mask.png').convert('L'))
    if mask.shape != idle.shape[:2]:
        raise ValueError('Unexpected expression feature-mask dimensions')
    em = json.loads((expressions/'manifest.json').read_text(encoding='utf-8'))
    if em['appearance_id'] != 'christmas_v1' or em['reference_sha256'] != sha(original_idle):
        raise ValueError('Christmas expression reference changed')
    erecords = em['assets']
    expected_expressions = {f'{e}.png' for e in EXPRESSIONS}
    if len(erecords) != 11 or {r['file'] for r in erecords} != expected_expressions:
        raise ValueError('Expected original idle plus ten christmas expressions')
    for record in erecords:
        path = expressions/'sprites'/record['file']
        pixels = image(path, source_expression=True)
        if sha(path) != record['sha256'] or not np.array_equal(pixels[...,3],idle[...,3]):
            raise ValueError(f'Expression hash or alpha mismatch: {path.name}')
        if not np.array_equal(pixels[mask == 0], idle[mask == 0]):
            raise ValueError(f'Expression changed outside the feature mask: {path.name}')
    if sha(expressions/'sprites/idle.png') != sha(original_idle):
        raise ValueError('Original idle must remain byte-identical')
    wm = json.loads((walk/'manifest.json').read_text(encoding='utf-8'))
    expected_walk = {f'walk_{d}_{i:02}.png':(d,i) for d in DIRECTIONS for i in range(1,9)}
    if (wm['pack_id'] != 'christmas_walk_png_v1' or wm['appearance_id'] != 'christmas_v1'
            or wm['canvas'] != [1024,1536] or wm['anchor'] != [512,1510]
            or wm['recommended_preview_durations_ms'] != DURATIONS
            or wm['identity_reference_sha256'] != sha(original_idle)
            or len(wm['assets']) != 64 or {r['file'] for r in wm['assets']} != set(expected_walk)
            or {p.name for p in walk.glob('*.png')} != set(expected_walk)):
        raise ValueError('Unexpected christmas walking inventory or metadata')
    for record in wm['assets']:
        name = record['file']
        if (record['direction'],record['frame_index']) != expected_walk[name] or sha(walk/name) != record['sha256']:
            raise ValueError(f'Walking hash or direction mismatch: {name}')
        image(walk/name)
    runtime_expression = dict(em, status='imported_for_user_evaluation', installed_in_app=True,
        source_manifest=(expressions/'manifest.json').relative_to(ROOT).as_posix(),
        source_manifest_sha256=sha(expressions/'manifest.json'), visual_review='eleven expressions reviewed; features-only change verified')
    runtime_walk = dict(wm, status='imported_for_user_evaluation', installed_in_app=True,
        source_manifest=(walk/'manifest.json').relative_to(ROOT).as_posix(), source_manifest_sha256=sha(walk/'manifest.json'),
        runtime_preview_cycle_ms=sum(DURATIONS), runtime_preview_durations_ms=DURATIONS,
        roaming_timing='Authored frame durations; uncalibrated stride; existing movement speed preferences retained')
    batches = []
    for root in roots:
        batches.extend([
            (expressions/'sprites',root/'assets/characters/xiaomian/christmas_comfyui_v1',erecords,runtime_expression),
            (walk,root/'assets/characters/xiaomian/character_pack_v03/christmas_v1/walk_8dir_v1',wm['assets'],runtime_walk)])
    # Preflight every destination before writing either theme directory.
    for source,target,records,manifest in batches:
        expected = {r['file'] for r in records}
        if {p.name for p in target.glob('*.png')} - expected:
            raise ValueError(f'Unexpected existing PNGs: {target}')
        for record in records:
            path = target/record['file']
            if path.exists() and sha(path) != record['sha256']:
                raise ValueError(f'Refusing to replace an existing changed image: {path}')
        if (target/'manifest.json').exists():
            previous=json.loads((target/'manifest.json').read_text(encoding='utf-8'))
            if previous != manifest:
                raise ValueError(f'Refusing to replace a different recorded pack: {target}')
    copied = 0
    for source,target,records,manifest in batches:
        target.mkdir(parents=True,exist_ok=True)
        for record in records:
            dst = target/record['file']
            if not dst.exists():
                shutil.copy2(source/record['file'],dst)
                copied += 1
            if sha(dst) != record['sha256']:
                raise ValueError(f'Copy verification failed: {dst}')
        if not (target/'manifest.json').exists():
            (target/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'appearance':'christmas_v1','verified_expressions':11,'verified_walking_frames':64,
        'newly_copied_files':copied,'roots':[str(p) for p in roots],'original_idle_unchanged':True}))


if __name__ == '__main__':
    main()
