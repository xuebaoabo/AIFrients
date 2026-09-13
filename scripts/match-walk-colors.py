"""Match existing walking PNG colors to the accepted idle; never change geometry.

Uses Pillow and NumPy. Learns one bounded CIELAB correction per original
direction from its complete eight-frame cycle. The same correction is used
for all eight frames; mirrored directions are derived from corrected originals.
Alpha, canvas, poses, timing and the input files remain unchanged.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageOps

ROOT = Path(__file__).resolve().parents[1]
DIRECTIONS = ('front', 'front_right', 'right', 'back_right', 'back')
MIRRORS = {'front_left': 'front_right', 'left': 'right', 'back_left': 'back_right'}
RGB_TO_XYZ = np.array([[.4124564, .3575761, .1804375],
                       [.2126729, .7151522, .0721750],
                       [.0193339, .1191920, .9503041]], dtype=np.float32)
XYZ_TO_RGB = np.linalg.inv(RGB_TO_XYZ)
WHITE = np.array([.95047, 1, 1.08883], dtype=np.float32)
KNIT_BOUNDS_Y = (380, 970)
LABELS = {'front': '正面', 'front_right': '右前方', 'right': '右侧面',
          'back_right': '右后方', 'back': '背面'}


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def smooth(t):
    t = np.clip(t, 0, 1)
    return t*t*(3-2*t)


def to_lab(rgb):
    s = rgb.astype(np.float32)/255
    linear = np.where(s <= .04045, s/12.92, ((s+.055)/1.055)**2.4)
    xyz = (linear @ RGB_TO_XYZ.T)/WHITE
    f = np.where(xyz > (6/29)**3, np.cbrt(xyz), xyz/(3*(6/29)**2)+4/29)
    return np.stack((116*f[..., 1]-16, 500*(f[..., 0]-f[..., 1]),
                     200*(f[..., 1]-f[..., 2])), axis=-1)


def from_lab(lab):
    fy = (lab[..., 0]+16)/116
    f = np.stack((fy+lab[..., 1]/500, fy, fy-lab[..., 2]/200), axis=-1)
    xyz = np.where(f > 6/29, f**3, 3*(6/29)**2*(f-4/29))*WHITE
    linear = xyz @ XYZ_TO_RGB.T
    s = np.where(linear <= .0031308, 12.92*linear,
                 1.055*np.maximum(linear, 0)**(1/2.4)-.055)
    return np.rint(np.clip(s, 0, 1)*255).astype(np.uint8)


def material_samples(rgba):
    lab = to_lab(rgba[..., :3])
    light, a, b = np.moveaxis(lab, -1, 0)
    chroma = np.hypot(a, b)
    y = np.arange(rgba.shape[0])[:, None]
    opaque = rgba[..., 3] >= 250
    masks = {
        'hair': opaque & (light > 16) & (light < 73) & (y < 1030) & (a > 2) & (b > 2),
        'cloth': opaque & (light > 78) & (chroma < 10) & (y > KNIT_BOUNDS_Y[0]) & (y < KNIT_BOUNDS_Y[1]),
        'skin': opaque & (light > 78) & (light < 98) & (chroma > 12) & (a > 3) & (y > 980) & (y < 1270),
    }
    # All accepted v4 head crowns occupy this common canvas patch. Separating
    # it from the long hair prevents darker reference lengths from over-darkening
    # the crown when a direction shows a different amount of flowing hair.
    x = np.arange(rgba.shape[1])[None, :]
    masks['hair_crown'] = masks['hair'] & (x >= 435) & (x < 585) & (y >= 70) & (y < 160)
    return {key: lab[mask][::7] for key, mask in masks.items()}


def curve(samples, knots):
    """Broad overlapping luminance bands avoid noisy per-color adjustments."""
    rows = []
    for knot in knots:
        band = samples[np.abs(samples[:, 0]-knot) < 8]
        if len(band) < 60:
            closest = np.argsort(np.abs(samples[:, 0]-knot))[:min(500, len(samples))]
            band = samples[closest]
        rows.append(np.median(band[:, 1:], axis=0))
    return np.asarray(rows)


def profile(reference, original, strength):
    med = {k: np.median(v, axis=0) for k, v in original.items()}
    target = {k: np.median(v, axis=0) for k, v in reference.items()}
    knots = np.arange(10, 81, 10, dtype=np.float32)
    hair_light = float(np.clip((target['hair'][0]-med['hair'][0])*.50, -3, 3)*strength)
    hair_delta = curve(reference['hair'], knots+hair_light)-curve(original['hair'], knots)
    hair_delta = np.clip(hair_delta, [-10, -6], [10, 6])*.80*strength
    crown_delta = np.clip(target['hair_crown']-med['hair_crown'], [-4, -8, -5], [4, 8, 5])*.90*strength
    cloth_delta = np.clip(target['cloth']-med['cloth'], [-1.2, -1.8, -1.5], [1.2, 1.8, 1.5])*.85*strength
    # Skin statistics come from the legs. Apply less correction to the face,
    # whose existing coloration already closely matches the original idle.
    skin_delta = np.clip(target['skin']-med['skin'], [-1.2, -2.5, -1.5], [1.2, 2.5, 1.5])*.75*strength
    return {
        'hair_luminance_knots': knots.tolist(), 'hair_L_delta': hair_light,
        'hair_crown_Lab_delta': crown_delta.tolist(),
        'hair_ab_delta': hair_delta.tolist(), 'cloth_Lab_delta': cloth_delta.tolist(),
        'skin_Lab_delta': skin_delta.tolist(),
        'source_material_medians': {k: v.tolist() for k, v in med.items()},
        'reference_material_medians': {k: v.tolist() for k, v in target.items()},
        'shared_by_all_eight_frames': True,
    }


def correct(rgba, calibration):
    rgb = rgba[..., :3]
    lab = to_lab(rgb)
    light, a, b = np.moveaxis(lab, -1, 0)
    chroma = np.hypot(a, b)
    y = np.arange(rgba.shape[0], dtype=np.float32)[:, None]
    visible = rgba[..., 3] > 0
    # Soft material masks introduce no drawn boundaries or geometric edits.
    hair = ((1-smooth((rgb[..., 0].astype(float)-190)/45))
            * smooth((light-7)/12) * (1-smooth((y-980)/160))
            * smooth((a+1)/5) * smooth((b+1)/5) * visible)
    cloth = ((1-smooth((chroma-7)/8)) * smooth((light-65)/15)
             * smooth((y-345)/70) * (1-hair) * visible)
    skin = (smooth((chroma-7)/8) * smooth((light-64)/16)
            * smooth((a-1)/4) * (1-hair) * (1-cloth) * visible)
    skin *= .25+.75*smooth((y-750)/280)
    delta = np.zeros_like(lab)
    crown = 1-smooth((y-200)/240)
    delta += (hair*crown)[..., None]*np.asarray(calibration['hair_crown_Lab_delta'])
    delta[..., 0] += hair*(1-crown)*calibration['hair_L_delta']
    knots = np.asarray(calibration['hair_luminance_knots'])
    hair_ab = np.asarray(calibration['hair_ab_delta'])
    for channel in (1, 2):
        delta[..., channel] += hair*(1-crown)*np.interp(light, knots, hair_ab[:, channel-1])
    delta += cloth[..., None]*np.asarray(calibration['cloth_Lab_delta'])
    delta += skin[..., None]*np.asarray(calibration['skin_Lab_delta'])
    after = rgba.copy()
    after[..., :3] = from_lab(lab+delta)
    unchanged = (np.max(np.abs(delta), axis=-1) < 1e-7) | ~visible
    after[unchanged] = rgba[unchanged]
    if not np.array_equal(after[..., 3], rgba[..., 3]):
        raise ValueError('Alpha changed during color correction')
    return after


def stats(samples):
    return {k: np.round(np.median(v, axis=0), 4).tolist() for k, v in samples.items()}


def composite(image, color, size):
    background = Image.new('RGBA', image.size, color)
    background.alpha_composite(image)
    return background.convert('RGB').resize(size, Image.Resampling.LANCZOS)


def review(source, destination, idle, output):
    output.mkdir(parents=True, exist_ok=True)
    font = ImageFont.truetype('C:/Windows/Fonts/msyh.ttc', 23)
    small_font = ImageFont.truetype('C:/Windows/Fonts/msyh.ttc', 19)
    for color, token in (('#808080', 'gray'), ('#ffffff', 'white'), ('#242932', 'dark')):
        board = Image.new('RGB', (1536, 1030), '#eeeeee')
        draw = ImageDraw.Draw(board)
        draw.text((16, 10), '原待机作为色彩基准；步行上排为调色前，下排为调色后', font=font, fill='#222222')
        for row, folder in enumerate((source, destination)):
            for column in range(6):
                if column == 0:
                    im = idle
                    label = '原待机（基准）'
                else:
                    direction = DIRECTIONS[column-1]
                    im = Image.open(folder/f'walk_{direction}_01.png').convert('RGBA')
                    label = LABELS[direction]+(' · 调色前' if row == 0 else ' · 调色后')
                x, y = column*256, row*492+54
                draw.text((x+8, y), label, font=small_font, fill='#222222')
                board.paste(composite(im, color, (244, 366)), (x+6, y+34))
                head_bg = Image.new('RGBA', im.size, color); head_bg.alpha_composite(im)
                head = head_bg.crop((250, 45, 735, 205)).convert('RGB').resize((244, 81), Image.Resampling.LANCZOS)
                board.paste(head, (x+6, y+407))
        board.save(output/f'color-comparison-{token}.png')
    # Independent first/fifth-phase checks make within-direction variation visible.
    for direction in DIRECTIONS:
        board = Image.new('RGB', (1200, 940), '#eeeeee')
        draw = ImageDraw.Draw(board)
        for row, frame in enumerate((1, 5)):
            for column, (im, label) in enumerate((
                (idle, '原待机'),
                (Image.open(source/f'walk_{direction}_{frame:02}.png').convert('RGBA'), '调色前'),
                (Image.open(destination/f'walk_{direction}_{frame:02}.png').convert('RGBA'), '调色后'),
            )):
                x, y = column*400, row*470
                draw.text((x+12,y+10), f'{LABELS[direction]} {frame:02} · {label}', font=font, fill='#222222')
                bg=Image.new('RGBA', im.size, '#808080'); bg.alpha_composite(im)
                board.paste(bg.crop((180,0,850,700)).convert('RGB').resize((380,397),Image.Resampling.LANCZOS),(x+10,y+48))
        board.save(output/f'head-{direction}.png')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source', type=Path, required=True)
    parser.add_argument('--reference', type=Path, required=True)
    parser.add_argument('--destination', type=Path, required=True)
    parser.add_argument('--strength', type=float, default=1.0)
    args = parser.parse_args()
    source, reference, destination = args.source.resolve(), args.reference.resolve(), args.destination.resolve()
    if source == destination or source in destination.parents or destination in source.parents:
        parser.error('Use separate, non-nested input/output directories')
    if not destination.is_relative_to(ROOT) or list(destination.glob('*.png')):
        parser.error('Use a fresh output directory inside the project')
    if not 0 < args.strength <= 1:
        parser.error('Strength must be positive and at most one')
    original = json.loads((source/'manifest.json').read_text(encoding='utf-8'))
    records_by_name = {r['file']: r for r in original['assets']}
    expected = {f'walk_{d}_{i:02}.png' for d in (*DIRECTIONS, *MIRRORS) for i in range(1, 9)}
    if set(records_by_name) != expected or original['pack_id'] != 'cream_knit_walk_png_v4':
        raise ValueError('Expected the complete accepted v4 walking pack')
    for name, rec in records_by_name.items():
        if sha(source/name) != rec['sha256']:
            raise ValueError(f'Source hash mismatch: {name}')
    idle = Image.open(reference).convert('RGBA')
    reference_samples = material_samples(np.asarray(idle))
    destination.mkdir(parents=True, exist_ok=True)
    profiles, records, checks = {}, [], []
    for direction in DIRECTIONS:
        names = [f'walk_{direction}_{i:02}.png' for i in range(1, 9)]
        sampled = [material_samples(np.asarray(Image.open(source/name).convert('RGBA'))) for name in names]
        pool = {key: np.concatenate([s[key] for s in sampled]) for key in sampled[0]}
        calibration = profile(reference_samples, pool, args.strength)
        profiles[direction] = calibration
        for index, name in enumerate(names, 1):
            before = np.asarray(Image.open(source/name).convert('RGBA'))
            after = correct(before, calibration)
            Image.fromarray(after, 'RGBA').save(destination/name)
            change = np.abs(after[..., :3].astype(int)-before[..., :3].astype(int))
            checks.append({'file': name, 'alpha_exact': np.array_equal(before[..., 3], after[..., 3]),
                           'transparent_pixels_exact': np.array_equal(before[before[..., 3] == 0], after[before[..., 3] == 0]),
                           'max_RGB_channel_delta': int(change.max()),
                           'mean_visible_RGB_delta': float(change[before[..., 3] > 0].mean()),
                           'material_medians_before': stats(sampled[index-1]),
                           'material_medians_after': stats(material_samples(after))})
            records.append({'file': name, 'direction': direction, 'frame_index': index,
                            'sha256': sha(destination/name),
                            'previous_frame_sha256': records_by_name[name]['sha256'],
                            'production': 'color_matched_from_v4', 'color_profile': direction,
                            'geometry_and_alpha_unchanged_from_v4': True})
        print(f'Color matched {direction}: 8 frames with one shared profile', flush=True)
    for direction, source_direction in MIRRORS.items():
        for index in range(1, 9):
            name = f'walk_{direction}_{index:02}.png'
            counterpart = f'walk_{source_direction}_{index:02}.png'
            before = np.asarray(Image.open(source/name).convert('RGBA'))
            counterpart_before = np.asarray(Image.open(source/counterpart).convert('RGBA'))[:, ::-1]
            if not np.array_equal(before, counterpart_before):
                raise ValueError(f'Input mirror differs: {name}')
            after_image = ImageOps.mirror(Image.open(destination/counterpart).convert('RGBA'))
            after = np.asarray(after_image)
            if not np.array_equal(before[..., 3], after[..., 3]):
                raise ValueError(f'Mirrored alpha changed: {name}')
            after_image.save(destination/name)
            checks.append({'file': name, 'alpha_exact': True, 'exact_mirror_of': counterpart,
                           'transparent_pixels_exact': np.array_equal(before[before[..., 3] == 0], after[before[..., 3] == 0])})
            records.append({'file': name, 'direction': direction, 'frame_index': index,
                            'sha256': sha(destination/name),
                            'previous_frame_sha256': records_by_name[name]['sha256'],
                            'production': 'mirror_of_color_matched_cycle', 'mirrored_from': counterpart,
                            'color_profile': source_direction, 'geometry_and_alpha_unchanged_from_v4': True})
    color_profile = {'reference': reference.relative_to(ROOT).as_posix(), 'reference_sha256': sha(reference),
                     'strength': args.strength, 'color_space': 'CIELAB D65 via standard sRGB',
                     'profiles': profiles, 'frame_count': 64,
                     'reference_material_medians': stats(reference_samples)}
    profile_path = destination.parent/'color-calibration.json'
    profile_path.write_text(json.dumps(color_profile, ensure_ascii=False, indent=2)+'\n', encoding='utf-8')
    manifest = {**original, 'pack_id': 'cream_knit_walk_png_v5',
                'status': 'pending_review', 'installed_in_app': False,
                'source_manifest': (source/'manifest.json').relative_to(ROOT).as_posix(),
                'source_manifest_sha256': sha(source/'manifest.json'),
                'alignment': 'Identity geometry from v4; alpha and every pixel coordinate unchanged. Historical stride translations are recorded in the v4 source manifest.',
                'postprocessing': 'User-authorized local color matching to original idle; v4 geometry, alpha and timing retained.',
                'processing_script': 'scripts/match-walk-colors.py',
                'color_calibration': profile_path.relative_to(ROOT).as_posix(),
                'color_calibration_sha256': sha(profile_path),
                'assets': records,
                'limitations': ['Material statistics are approximate; directional lighting details are retained.',
                                'One bounded color profile is shared by each complete eight-frame direction; no per-frame exposure matching.',
                                'V4 alpha is retained exactly, including its small opacity difference from the original idle.',
                                'Geometry, frame order, 1420ms timing and horizontal stride are unchanged.']}
    (destination/'manifest.json').write_text(json.dumps(manifest, ensure_ascii=False, indent=2)+'\n', encoding='utf-8')
    validation = {'frame_count': len(checks), 'all_alpha_exact': all(c['alpha_exact'] for c in checks),
                  'all_transparent_pixels_exact': all(c['transparent_pixels_exact'] for c in checks),
                  'geometry_mapping': 'identity', 'frame_order_and_durations_unchanged': True,
                  'source_files_unchanged': all(sha(source/n) == r['sha256'] for n,r in records_by_name.items()),
                  'reference_unchanged': sha(reference) == color_profile['reference_sha256'], 'frames': checks}
    (destination.parent/'color-validation.json').write_text(json.dumps(validation, ensure_ascii=False, indent=2)+'\n', encoding='utf-8')
    review(source, destination, idle, destination.parent/'review')
    print(json.dumps({k:v for k,v in validation.items() if k != 'frames'}))


if __name__ == '__main__':
    main()
