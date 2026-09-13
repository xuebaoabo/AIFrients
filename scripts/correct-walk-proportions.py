"""Apply reviewed body calibration to existing PNGs; no new poses or frames.

Requires Pillow and NumPy. Each direction shares one smooth monotone mapping.
Annotated shoes and the bottom of the canvas remain byte-for-byte unchanged.
Run into a separate versioned directory; never edit input or runtime assets here.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

import numpy as np
from PIL import Image, ImageOps

ROOT = Path(__file__).resolve().parents[1]
DIRECTIONS = ('front', 'front_right', 'right', 'back_right', 'back')
MIRRORS = {'front_left': 'front_right', 'left': 'right', 'back_left': 'back_right'}


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def smoothstep(t):
    t = np.clip(t, 0, 1)
    return t * t * (3 - 2 * t)


def monotone_curve(x, y, query):
    """Shape-preserving cubic Hermite interpolation, including monotone ends."""
    x, y = np.asarray(x, float), np.asarray(y, float)
    h, delta = np.diff(x), np.diff(y) / np.diff(x)
    if np.any(h <= 0) or np.any(delta <= 0):
        raise ValueError('Calibration landmarks must be strictly increasing')
    slopes = np.zeros_like(x)
    slopes[0], slopes[-1] = delta[0], delta[-1]
    for i in range(1, len(x) - 1):
        w1, w2 = 2 * h[i] + h[i-1], h[i] + 2 * h[i-1]
        slopes[i] = (w1 + w2) / (w1 / delta[i-1] + w2 / delta[i])
    ix = np.clip(np.searchsorted(x, query, side='right') - 1, 0, len(x)-2)
    t = (query - x[ix]) / h[ix]
    return ((2*t**3 - 3*t**2 + 1) * y[ix]
            + (t**3 - 2*t**2 + t) * h[ix] * slopes[ix]
            + (-2*t**3 + 3*t**2) * y[ix+1]
            + (t**3 - t**2) * h[ix] * slopes[ix+1])


def make_mesh(profile, boxes, settings):
    ys = np.arange(1537, dtype=float)
    lock_y = settings['unchanged_from_y']
    displacement = monotone_curve(profile['source_y'], profile['target_y'], ys) - ys
    displacement[ys >= lock_y] = 0
    step = settings['mesh_step_px']
    xs = np.arange(0, 1025, step, dtype=float)
    out_ys = np.arange(0, 1537, step, dtype=float)
    # Check every source column, not only the rendering mesh vertices.
    all_x = np.arange(1025, dtype=float)
    flow = np.broadcast_to(displacement[:, None], (1537, 1025)).copy()
    protection = np.zeros_like(flow)
    fx, fy = settings['shoe_feather_x'], settings['shoe_feather_y']
    for x0, y0, x1, y1 in boxes:
        horizontal = (smoothstep((all_x - (x0 - fx)) / fx)
                      * smoothstep(((x1 + fx) - all_x) / fx))
        vertical = (smoothstep((ys - (y0 - fy)) / fy)
                    * smoothstep(((y1 + fy) - ys) / fy))
        protection = np.maximum(protection, vertical[:, None] * horizontal[None, :])
    forward_y = ys[:, None] + flow * (1 - protection)
    derivative = np.diff(forward_y, axis=0)
    min_derivative = float(derivative.min())
    if min_derivative <= .12:
        raise ValueError(f'Calibration would fold/compress image excessively: {min_derivative}')
    inverse_y = np.stack([np.interp(out_ys, forward_y[:, int(x)], ys) for x in xs], axis=1)
    head_scale = 1 + (profile['head_width_scale'] - 1) * (
        1 - smoothstep((inverse_y - profile['head_width_full_to_y'])
                      / (profile['head_width_zero_at_y'] - profile['head_width_full_to_y'])))
    inverse_x = profile['head_center_x'] + (xs[None, :] - profile['head_center_x']) / head_scale
    mesh = []
    for iy in range(len(out_ys) - 1):
        for ix in range(len(xs) - 1):
            corners = ((iy, ix), (iy+1, ix), (iy+1, ix+1), (iy, ix+1))
            quad = tuple(float(v) for y, x in corners for v in (inverse_x[y, x], inverse_y[y, x]))
            mesh.append(((int(xs[ix]), int(out_ys[iy]), int(xs[ix+1]), int(out_ys[iy+1])), quad))
    return mesh, min_derivative


def correct(image, mesh, boxes, lock_y):
    # Premultiplied interpolation avoids dark outlines around transparent hair.
    result = image.convert('RGBa').transform(image.size, Image.Transform.MESH, mesh,
                                          resample=Image.Resampling.BICUBIC).convert('RGBA')
    for box in boxes:
        result.paste(image.crop(box), (box[0], box[1]))
    result.paste(image.crop((0, lock_y, 1024, 1536)), (0, lock_y))
    before, after = np.asarray(image), np.asarray(result)
    if not np.array_equal(before[lock_y:], after[lock_y:]):
        raise ValueError('Ground/feet region changed')
    for x0, y0, x1, y1 in boxes:
        if not np.array_equal(before[y0:y1, x0:x1], after[y0:y1, x0:x1]):
            raise ValueError('Protected shoe pixels changed')
    alpha = after[..., 3]
    if alpha.min() != 0 or alpha.max() != 255 or alpha[:3].max() or alpha[:, :3].max() or alpha[:, -3:].max():
        raise ValueError('Invalid alpha or cropped figure')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('calibration', type=Path)
    parser.add_argument('destination', type=Path)
    args = parser.parse_args()
    source, destination = args.source.resolve(), args.destination.resolve()
    if source == destination or source in destination.parents or destination in source.parents:
        parser.error('Source and destination must be separate non-nested directories')
    if list(destination.glob('*.png')):
        parser.error('Destination contains PNGs; choose a fresh versioned output')
    calibration = json.loads(args.calibration.read_text(encoding='utf-8'))
    old_manifest = json.loads((source/'manifest.json').read_text(encoding='utf-8'))
    expected = {f'walk_{d}_{i:02}.png' for d in (*DIRECTIONS, *MIRRORS) for i in range(1, 9)}
    old_records = {r['file']: r for r in old_manifest['assets']}
    if set(old_records) != expected:
        raise ValueError('Expected a complete 64-frame source manifest')
    for name, record in old_records.items():
        if sha(source/name) != record['sha256']:
            raise ValueError(f'Source changed: {name}')
    destination.mkdir(parents=True, exist_ok=True)
    records = []
    meshes = {}
    for direction in DIRECTIONS:
        profile = calibration['directions'][direction]
        for index in range(1, 9):
            name = f'walk_{direction}_{index:02}.png'
            boxes = calibration['protected_shoes'][name]
            mesh, min_derivative = make_mesh(profile, boxes, calibration['settings'])
            meshes[name] = (mesh, min_derivative)
    # All geometry and source hashes are checked before producing images.
    for direction in DIRECTIONS:
        for index in range(1, 9):
            name = f'walk_{direction}_{index:02}.png'
            boxes = calibration['protected_shoes'][name]
            with Image.open(source/name) as image:
                if image.mode != 'RGBA' or image.size != (1024, 1536):
                    raise ValueError(f'Invalid input: {name}')
                mesh, min_derivative = meshes[name]
                result = correct(image, mesh, boxes, calibration['settings']['unchanged_from_y'])
            result.save(destination/name)
            records.append(dict(file=name, direction=direction, frame_index=index,
                sha256=sha(destination/name), previous_frame_sha256=old_records[name]['sha256'],
                production='local_body_proportion_calibration', calibration_direction=direction,
                protected_shoes=boxes, minimum_vertical_mapping_derivative=min_derivative))
            print(f'Corrected {name}', flush=True)
    for direction, original_direction in MIRRORS.items():
        for index in range(1, 9):
            name = f'walk_{direction}_{index:02}.png'
            counterpart = f'walk_{original_direction}_{index:02}.png'
            with Image.open(destination/counterpart) as image:
                ImageOps.mirror(image).save(destination/name)
            boxes = [[1024-x1, y0, 1024-x0, y1]
                     for x0,y0,x1,y1 in calibration['protected_shoes'][counterpart]]
            with Image.open(source/name) as before, Image.open(destination/name) as after:
                a,b = np.asarray(before),np.asarray(after)
                if not np.array_equal(a[calibration['settings']['unchanged_from_y']:],
                                      b[calibration['settings']['unchanged_from_y']:]):
                    raise ValueError(f'Mirrored foot baseline differs from original: {name}')
                for x0,y0,x1,y1 in boxes:
                    if not np.array_equal(a[y0:y1,x0:x1], b[y0:y1,x0:x1]):
                        raise ValueError(f'Mirrored protected foot changed: {name}')
            records.append(dict(file=name,direction=direction,frame_index=index,sha256=sha(destination/name),
                previous_frame_sha256=old_records[name]['sha256'],
                production='mirror_of_corrected_complete_cycle', mirrored_from=counterpart, protected_shoes=boxes))
    manifest = {**old_manifest, 'pack_id':'cream_knit_walk_png_v3',
        'status':'body_proportions_corrected_pending_user_review', 'installed_in_app':False,
        'source_manifest':(source/'manifest.json').relative_to(ROOT).as_posix(),
        'source_manifest_sha256':sha(source/'manifest.json'),
        'calibration_file':args.calibration.resolve().relative_to(ROOT).as_posix(),
        'calibration_sha256':sha(args.calibration), 'assets':records,
        'postprocessing':'User-authorized local Pillow/NumPy body calibration; no image generation or pose synthesis.',
        'alignment':'Existing 1024x1536 canvas. Original pixels at y>=1300 and annotated shoes preserved exactly.',
        'limitations':['Body and hair above protected feet have been smoothly reshaped; original pose order and feet are retained.',
                       'Calibration uses visual estimates, not anatomical measurements or a 3D camera model.',
                       'Source hair/face shading variations remain; local geometry does not redraw identity.',
                       'Visual result still requires user review.']}
    (destination/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'output':str(destination),'corrected_frames':len(records),'protected_feet_exact':True}))


if __name__ == '__main__':
    main()
