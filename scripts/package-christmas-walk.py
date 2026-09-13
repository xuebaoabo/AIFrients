"""Assemble the christmas walking delivery from forty original, cut-out frames.

Only local alignment, bounded color correction, and complete-cycle mirrors are
performed. Originals and accepted cream assets are never modified. A fresh
destination makes every exported version reviewable before runtime installation.
"""
from __future__ import annotations

import argparse
import importlib.util
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[1]
SOURCE_DIRECTIONS = ('front', 'front_right', 'right', 'back_right', 'back')
MIRRORS = {'front_left': 'front_right', 'left': 'right', 'back_left': 'back_right'}
DURATIONS = [185, 175, 165, 185, 185, 175, 165, 185]
spec = importlib.util.spec_from_file_location('walk_colors', ROOT/'scripts/match-walk-colors.py')
color = importlib.util.module_from_spec(spec)
spec.loader.exec_module(color)


def material_samples(rgba):
    lab = color.to_lab(rgba[..., :3])
    light, a, b = np.moveaxis(lab, -1, 0)
    y, x = np.arange(1536)[:, None], np.arange(1024)[None, :]
    opaque = rgba[..., 3] >= 250
    masks = {
        'crown': opaque & (x > 440) & (x < 580) & (y > 75) & (y < 160) & (a < 24),
        'hair': opaque & (y < 850) & (light > 20) & (light < 65) & (a < 24),
        'red': opaque & (y > 420) & (light > 25) & (light < 70) & (a > 30),
        'ivory': opaque & (y > 500) & (y < 980) & (light > 82) & (a < 12) & (b < 18),
        'skin': opaque & (y > 1000) & (y < 1280) & (light > 72) & (a > 9) & (a < 25) & (b > 5) & (b < 25),
    }
    result = {k: lab[m][::7] for k, m in masks.items()}
    if any(len(v) < 50 for v in result.values()):
        raise ValueError('Insufficient Christmas material samples; inspect this frame')
    return result


def calibration(reference, sampled):
    target = {k: np.median(v, axis=0) for k, v in reference.items()}
    source = {k: np.median(v, axis=0) for k, v in sampled.items()}
    knots = np.arange(10, 81, 10, dtype=np.float32)
    light = float(np.clip((target['hair'][0]-source['hair'][0])*.4, -3, 3))
    chroma = np.clip(color.curve(reference['hair'], knots+light)
        - color.curve(sampled['hair'], knots), [-7, -5], [7, 5])*.8
    return {
        'crown_delta': (np.clip(target['crown']-source['crown'], [-4,-5,-4], [4,5,4])*.8).tolist(),
        'hair_light_delta': light, 'hair_knots': knots.tolist(), 'hair_chroma_delta': chroma.tolist(),
        'red_delta': (np.clip(target['red']-source['red'], [-3,-4,-3], [3,4,3])*.8).tolist(),
        'ivory_delta': (np.clip(target['ivory']-source['ivory'], [-3,-2,-2], [3,2,2])*.8).tolist(),
        'skin_delta': (np.clip(target['skin']-source['skin'], [-2,-2,-2], [2,2,2])*.7).tolist(),
        'reference_medians': {k: v.tolist() for k, v in target.items()},
        'cycle_medians_before': {k: v.tolist() for k, v in source.items()},
        'shared_by_all_eight_frames': True,
    }


def correct_colors(rgba, profile):
    lab = color.to_lab(rgba[..., :3])
    light, a, b = np.moveaxis(lab, -1, 0)
    y = np.arange(1536)[:, None]
    visible = rgba[..., 3] > 0
    smooth = color.smooth
    # Soft tone/height masks distinguish brown hair, red fabric and ivory trim.
    # Preserve shading within each frame; share bounded corrections for a cycle.
    hair = smooth((light-8)/12)*(1-smooth((light-57)/17))
    hair *= (1-smooth((a-19)/9))*(1-smooth((y-850)/110))*visible
    crown = 1-smooth((y-200)/240)
    red = smooth((a-23)/12)*(1-smooth((light-70)/14))*visible
    ivory = smooth((light-76)/13)*(1-smooth((a-10)/8))*smooth((y-380)/100)*visible
    skin = smooth((light-70)/15)*smooth((a-7)/5)*(1-smooth((a-21)/9))
    skin *= smooth((y-960)/100)*(1-smooth((y-1280)/80))*visible
    delta = (hair*crown)[..., None]*np.asarray(profile['crown_delta'])
    delta[..., 0] += hair*(1-crown)*profile['hair_light_delta']
    ab = np.asarray(profile['hair_chroma_delta'])
    for channel in (1, 2):
        delta[..., channel] += hair*(1-crown)*np.interp(light,profile['hair_knots'],ab[:,channel-1])
    delta += red[...,None]*np.asarray(profile['red_delta'])
    delta += ivory[...,None]*np.asarray(profile['ivory_delta'])
    delta += skin[...,None]*np.asarray(profile['skin_delta'])
    result = rgba.copy()
    result[..., :3] = color.from_lab(lab+delta)
    unchanged = (~visible) | (np.max(np.abs(delta),axis=-1) < 1e-7)
    result[unchanged] = rgba[unchanged]
    if not np.array_equal(result[...,3],rgba[...,3]):
        raise ValueError('Color adjustment changed alpha')
    return result


def landmarks(image):
    mask = np.asarray(image.getchannel('A')) >= 128
    y, x = np.where(mask)
    top, bottom = int(y.min()), int(y.max()+1)
    crown_y, crown_x = np.where(mask & (np.arange(1536)[:,None] < top+160))
    return top, bottom, float((crown_x.min()+crown_x.max())/2)


def align_to_pose(image, pose):
    top, bottom, center = landmarks(image)
    target_top, target_bottom, target_center = landmarks(pose)
    # Christmas and the accepted cream pose share ground anchor 1510.
    scale = (target_bottom-target_top)/(bottom-top)
    dx, dy = target_center-scale*center, target_top-scale*top
    if not .97 <= scale <= 1.03 or abs(target_center-center) > 30:
        raise ValueError(f'Alignment needs separate review: scale={scale}, head shift={target_center-center}')
    transformed = image.convert('RGBa').transform((1024,1536), Image.Transform.AFFINE,
        (1/scale, 0, -dx/scale, 0, 1/scale, -dy/scale), Image.Resampling.BICUBIC).convert('RGBA')
    box = transformed.getchannel('A').getbbox()
    if box is None or box[0] == 0 or box[1] == 0 or box[2] == 1024 or box[3] == 1536:
        raise ValueError('Alignment touches canvas edge')
    return transformed, {'uniform_scale':scale, 'translation_px':[dx,dy],
        'source_landmarks':[top,bottom,center], 'target_landmarks':[target_top,target_bottom,target_center],
        'method':'single similarity transform; no independent head, limb, or shoe deformation'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, default=ROOT/'output/character-resources/christmas_walk_png_v1/cutouts')
    parser.add_argument('--destination', type=Path, required=True)
    args = parser.parse_args()
    source, destination = args.source.resolve(), args.destination.resolve()
    if (not destination.is_relative_to(ROOT) or destination == ROOT or destination.exists()
            or source.is_relative_to(destination) or destination.is_relative_to(source)):
        parser.error('Use a fresh, separate output directory inside the project')
    pose_root = ROOT/'assets/characters/xiaomian/character_pack_v03/cream_knit_v1/walk_8dir_v1'
    reference = ROOT/'assets/characters/xiaomian/character_pack_v03/christmas_v1/idle.png'
    paths = [source/f'walk_{d}_{i:02}.png' for d in SOURCE_DIRECTIONS for i in range(1,9)]
    processing = json.loads((source/'processing.json').read_text(encoding='utf-8'))
    source_records = {r['file']:r for r in processing['frames']}
    if processing['errors'] or set(source_records) != {p.name for p in paths}:
        raise ValueError('Expected forty successfully keyed original frames')
    for path in paths:
        with Image.open(path) as im:
            if im.size != (1024,1536) or im.mode != 'RGBA' or im.getchannel('A').getextrema() != (0,255):
                raise ValueError(f'Invalid transparent frame: {path.name}')
        if color.sha(path) != source_records[path.name]['sha256']:
            raise ValueError(f'Source changed after cutout: {path.name}')
    idle = Image.open(reference).convert('RGBA')
    reference_samples = material_samples(np.asarray(idle))
    destination.mkdir(parents=True)
    profiles, records = {}, []
    for direction in SOURCE_DIRECTIONS:
        paths = [source/f'walk_{direction}_{i:02}.png' for i in range(1,9)]
        sampled = [material_samples(np.asarray(Image.open(p).convert('RGBA'))) for p in paths]
        pool = {k:np.concatenate([s[k] for s in sampled]) for k in sampled[0]}
        profile = calibration(reference_samples, pool)
        profiles[direction] = profile
        for index,path in enumerate(paths,1):
            before = np.asarray(Image.open(path).convert('RGBA'))
            adjusted = correct_colors(before, profile)
            aligned, transform = align_to_pose(Image.fromarray(adjusted), Image.open(pose_root/path.name).convert('RGBA'))
            aligned.save(destination/path.name)
            records.append({'file':path.name,'direction':direction,'frame_index':index,
                'sha256':color.sha(destination/path.name),'source_cutout':path.relative_to(ROOT).as_posix(),
                'source_sha256':color.sha(path),'original_green_sha256':source_records[path.name]['source_sha256'],
                'pose_reference_sha256':color.sha(pose_root/path.name),'alignment':transform,
                'color_alpha_exact':bool(np.array_equal(before[...,3],adjusted[...,3])),
                'production':'imagegen wardrobe edit, green key, bounded color match, similarity alignment'})
    for direction,original in MIRRORS.items():
        for index in range(1,9):
            source_name=f'walk_{original}_{index:02}.png'
            name=f'walk_{direction}_{index:02}.png'
            ImageOps.mirror(Image.open(destination/source_name)).save(destination/name)
            records.append({'file':name,'direction':direction,'frame_index':index,
                'sha256':color.sha(destination/name),'mirrored_from':source_name,
                'source_sha256':color.sha(destination/source_name),'production':'horizontal mirror of complete original cycle'})
    manifest={'schema_version':1,'pack_id':'christmas_walk_png_v1','appearance_id':'christmas_v1',
        'status':'prepared_for_visual_review','installed_in_app':False,'canvas':[1024,1536],
        'anchor':[512,1510],'pixel_format':'RGBA','direction_count':8,'frames_per_direction':8,
        'total_frames':64,'independently_drawn_selected_frames':40,'mirrored_derived_frames':24,
        'recommended_preview_durations_ms':DURATIONS,'identity_reference':reference.relative_to(ROOT).as_posix(),
        'identity_reference_sha256':color.sha(reference),'pose_reference_pack':'cream_knit_walk_png_v5',
        'limitations':['Small generated hair and cloth variations remain across frames.',
            'Three left-facing directions mirror the corresponding entire right-facing cycles, including hair ornament asymmetry.',
            'No additional in-between frames or calibrated root-motion stride are claimed.',
            'Technical checks do not establish user acceptance of the artwork.'], 'assets':records}
    (destination/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    (destination/'color-profiles.json').write_text(json.dumps(profiles,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'frames':len(records),'destination':str(destination),
        'scales':[min(r['alignment']['uniform_scale'] for r in records if 'alignment' in r),
                  max(r['alignment']['uniform_scale'] for r in records if 'alignment' in r)]}))


if __name__ == '__main__':
    main()
