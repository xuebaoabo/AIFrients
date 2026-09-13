"""Slightly reduce horizontal stride in existing PNGs, independently of timing.

Only local horizontal displacement below y=1024 is allowed. Annotated footwear
is translated by integer pixels without scaling, rotation, or vertical motion.
Requires Pillow and NumPy; writes a separate, versioned resource directory.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from collections import deque
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageOps

ROOT = Path(__file__).resolve().parents[1]
DIRECTIONS = ('front', 'front_right', 'right', 'back_right', 'back')
MIRRORS = {'front_left': 'front_right', 'left': 'right', 'back_left': 'back_right'}
LOCK_Y = 1024
STRIDE_SCALE = .95


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def smoothstep(t):
    t = np.clip(t, 0, 1)
    return t*t*(3-2*t)


def ground_boxes(alpha, existing):
    """Find unannotated supporting footwear in the previously locked floor area."""
    mask = alpha[1300:] > 96
    seen = np.zeros(mask.shape, bool)
    found = []
    for y, x in zip(*np.nonzero(mask)):
        if seen[y, x]:
            continue
        pending = deque([(int(y), int(x))])
        seen[y, x] = True
        coords = []
        while pending:
            py, px = pending.popleft()
            coords.append((py + 1300, px))
            for ny, nx in ((py-1, px), (py+1, px), (py, px-1), (py, px+1)):
                if 0 <= ny < mask.shape[0] and 0 <= nx < 1024 and mask[ny, nx] and not seen[ny, nx]:
                    seen[ny, nx] = True
                    pending.append((ny, nx))
        if len(coords) < 250:
            continue
        pts = np.asarray(coords)
        occupied = np.zeros(len(pts), bool)
        for x0, y0, x1, y1 in existing:
            occupied |= ((pts[:, 1] >= x0) & (pts[:, 1] < x1)
                         & (pts[:, 0] >= y0) & (pts[:, 0] < y1))
        if occupied.mean() > .15:
            continue
        y0, x0 = pts.min(axis=0)
        y1, x1 = pts.max(axis=0) + 1
        if x1-x0 > 35:
            found.append([max(0, int(x0)-6), max(LOCK_Y, int(y0)-8),
                          min(1024, int(x1)+6), min(1536, int(y1)+6)])
    return found


def displacement(boxes, axis_x):
    """Smooth, invertible horizontal field with rigid plateaus on shoe boxes."""
    yy = np.arange(1536, dtype=float)
    offsets, regions = [], []
    for x0, y0, x1, y1 in boxes:
        dx = int(round((axis_x-(x0+x1)/2)*(1-STRIDE_SCALE)))
        vertical = smoothstep((yy-LOCK_Y)/max(1, y0-LOCK_Y))
        regions.append((x0, x1-1, dx*vertical))
        offsets.append(dx)
    knots = [0]
    values = [np.zeros(1536)]
    for x0, x1, shift in sorted(regions):
        knots.extend((x0, x1))
        values.extend((shift, shift))
    knots.append(1023)
    values.append(np.zeros(1536))
    values = np.asarray(values)
    # Interpolate between rigid plateaus instead of overwriting a continuous
    # field with hard masks. The displacement is continuous at shoe edges.
    field = np.stack([np.interp(np.arange(1024), knots, values[:, y]) for y in range(1536)])
    field[:LOCK_Y] = 0
    derivative = 1 + np.diff(field, axis=1)
    return field, offsets, float(derivative.min())


def merge_overlapping_columns(boxes):
    """Keep occluding front/rear feet rigid together, rather than tearing them."""
    merged = []
    for box in sorted(boxes):
        if merged and box[0] <= merged[-1][2]+2:
            prior = merged[-1]
            merged[-1] = [min(prior[0],box[0]),min(prior[1],box[1]),
                          max(prior[2],box[2]),max(prior[3],box[3])]
        else:
            merged.append(list(box))
    return merged


def transform(image, field, boxes, offsets):
    before = np.asarray(image)
    # Resample horizontally in premultiplied alpha. Identity y is exact, so
    # raised-foot heights, sole levels, frame order and cadence cannot change.
    premul = np.asarray(image.convert('RGBa')).astype(np.float32)
    xx = np.arange(1024, dtype=float)
    inverse = np.stack([np.interp(xx, xx+row, xx) for row in field])
    x0 = np.floor(inverse).astype(int)
    x1 = np.minimum(x0+1, 1023)
    blend = (inverse-x0)[..., None]
    yy = np.arange(1536)[:, None]
    sampled = np.rint(premul[yy, x0]*(1-blend)+premul[yy, x1]*blend).astype(np.uint8)
    after = np.asarray(Image.fromarray(sampled, 'RGBa').convert('RGBA')).copy()
    identity = inverse == xx[None, :]
    after[identity] = before[identity]
    after[:LOCK_Y] = before[:LOCK_Y]
    # Restore original foreground pixels inside rigid footwear zones. Integer
    # translations avoid resampling the laces, toe/heel contour or sole width.
    for (x0, y0, x1, y1), dx in zip(boxes, offsets):
        crop = before[y0:y1, x0:x1]
        dst = after[y0:y1, x0+dx:x1+dx]
        foreground = crop[..., 3] > 0
        dst[foreground] = crop[foreground]
    for (x0, y0, x1, y1), dx in zip(boxes, offsets):
        crop = before[y0:y1, x0:x1]
        shifted = after[y0:y1, x0+dx:x1+dx]
        fg = crop[..., 3] > 0
        if not np.array_equal(crop[fg], shifted[fg]):
            raise ValueError('Footwear foreground could not be rigidly preserved')
    if not np.array_equal(before[:LOCK_Y], after[:LOCK_Y]):
        raise ValueError('Locked upper body changed')
    # No row acquires/loses an occupied sole level: y coordinates are identity.
    if not np.array_equal((before[..., 3] > 0).any(axis=1), (after[..., 3] > 0).any(axis=1)):
        raise ValueError('Vertical occupancy changed')
    return Image.fromarray(after, 'RGBA')


def review(source, destination):
    folder = destination.parent/'review'
    folder.mkdir(exist_ok=True)
    font = ImageFont.truetype('C:/Windows/Fonts/arial.ttf', 20)
    for direction in DIRECTIONS:
        for index in (1, 3, 7):
            name = f'walk_{direction}_{index:02}.png'
            board = Image.new('RGB', (1024, 576), '#e3e7eb')
            d = ImageDraw.Draw(board)
            for column, path in enumerate((source/name, destination/name)):
                with Image.open(path) as im:
                    # The same canvas-to-display scale is used in both panes.
                    full = im.resize((341, 512), Image.Resampling.LANCZOS)
                    board.paste(full, (column*512+86, 50), full)
                d.text((column*512+12, 12), f'{direction} {index:02} '+('before' if column == 0 else 'after: stride -5%'), font=font, fill='#232830')
            board.save(folder/f'compare-{direction}-{index:02}.png')
        legs = Image.new('RGB', (1024, 1184), '#e3e7eb')
        d = ImageDraw.Draw(legs)
        for row, index in enumerate((1, 3, 7, 8)):
            for column, path in enumerate((source/f'walk_{direction}_{index:02}.png', destination/f'walk_{direction}_{index:02}.png')):
                with Image.open(path) as im:
                    crop = im.crop((0, 1024, 1024, 1536)).resize((512, 256), Image.Resampling.LANCZOS)
                    legs.paste(crop, (column*512, row*296+36), crop)
                d.text((column*512+12, row*296+8), f'{index:02} '+('before' if column == 0 else 'after: stride -5%'), font=font, fill='#232830')
        legs.save(folder/f'legs-{direction}.png')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('source', type=Path)
    p.add_argument('calibration', type=Path)
    p.add_argument('destination', type=Path)
    args = p.parse_args()
    source, destination = args.source.resolve(), args.destination.resolve()
    if source == destination or source in destination.parents or destination in source.parents:
        p.error('Use separate non-nested input/output directories')
    if list(destination.glob('*.png')):
        p.error('Output already contains PNGs; choose a fresh directory')
    prior = json.loads((source/'manifest.json').read_text(encoding='utf-8'))
    calibration = json.loads(args.calibration.read_text(encoding='utf-8'))
    old = {r['file']: r for r in prior['assets']}
    expected = {f'walk_{d}_{i:02}.png' for d in (*DIRECTIONS, *MIRRORS) for i in range(1, 9)}
    if set(old) != expected:
        raise ValueError('Source requires 64 distinct frame records')
    for name, record in old.items():
        if sha(source/name) != record['sha256']:
            raise ValueError(f'Source hash differs: {name}')
    destination.mkdir(parents=True, exist_ok=True)
    records = []
    for direction in DIRECTIONS:
        # The centreline is fixed for a complete direction, never fitted to
        # individual foot poses; this avoids introducing a new sideways sway.
        axis = calibration['directions'][direction]['head_center_x']
        for index in range(1, 9):
            name = f'walk_{direction}_{index:02}.png'
            with Image.open(source/name) as image:
                if image.mode != 'RGBA' or image.size != (1024, 1536):
                    raise ValueError(f'Unexpected image format: {name}')
                boxes = list(calibration['protected_shoes'][name])
                added = ground_boxes(np.asarray(image)[..., 3], boxes)
                boxes = merge_overlapping_columns(boxes+added)
                field, offsets, derivative = displacement(boxes, axis)
                if derivative <= 0:
                    raise ValueError(f'Horizontal mapping would fold: {name} ({derivative})')
                result = transform(image, field, boxes, offsets)
                result.save(destination/name)
            records.append(dict(file=name, direction=direction, frame_index=index,
                sha256=sha(destination/name), previous_frame_sha256=old[name]['sha256'],
                production='local_horizontal_stride_reduction', horizontal_stride_scale=STRIDE_SCALE,
                centreline_x=axis, footwear_translations=[dict(source_box=b, dx=dx, dy=0) for b,dx in zip(boxes,offsets)],
                additional_support_foot_boxes=added, locked_upper_body_rows=[0, LOCK_Y-1],
                vertical_mapping='identity', protected_footwear_foreground_exact=True,
                minimum_horizontal_mapping_derivative=derivative))
            print(f'{name}: dx={offsets}', flush=True)
    lookup = {r['file']: r for r in records}
    for direction, counterpart_direction in MIRRORS.items():
        for index in range(1, 9):
            name = f'walk_{direction}_{index:02}.png'
            counterpart = f'walk_{counterpart_direction}_{index:02}.png'
            with Image.open(destination/counterpart) as image:
                result = ImageOps.mirror(image)
            with Image.open(source/name) as image:
                if not np.array_equal(np.asarray(image)[:LOCK_Y], np.asarray(result)[:LOCK_Y]):
                    raise ValueError(f'Mirrored upper body differs: {name}')
            result.save(destination/name)
            r = lookup[counterpart]
            records.append(dict(file=name,direction=direction,frame_index=index,
                sha256=sha(destination/name),previous_frame_sha256=old[name]['sha256'],
                production='mirror_of_stride_corrected_complete_cycle',mirrored_from=counterpart,
                horizontal_stride_scale=STRIDE_SCALE, vertical_mapping='identity',
                locked_upper_body_rows=[0, LOCK_Y-1], protected_footwear_foreground_exact=True,
                footwear_translations=[dict(source_box=[1024-b['source_box'][2],b['source_box'][1],1024-b['source_box'][0],b['source_box'][3]],dx=-b['dx'],dy=0) for b in r['footwear_translations']]))
    manifest = {**prior,'pack_id':'cream_knit_walk_png_v4','status':'pending_review','installed_in_app':False,
        'source_manifest':(source/'manifest.json').relative_to(ROOT).as_posix(),
        'source_manifest_sha256':sha(source/'manifest.json'),
        'postprocessing':'User-authorized local horizontal stride reduction; upper body locked, footwear translated without scaling.',
        'horizontal_stride_scale':STRIDE_SCALE,
        'recommended_preview_durations_ms':[185,175,165,185,185,175,165,185],
        'alignment':'Canvas, vertical coordinates, raised-foot heights and sole levels retained; horizontal footwear offsets recorded per frame.',
        'processing_script':'scripts/reduce-walk-stride.py', 'assets':records,
        'limitations':['Five percent applies to horizontal foot placement relative to a fixed direction centreline, rounded to integer pixels; it is not global body/leg scaling.',
                      'Front/rear views have little horizontal stride and only change a few pixels. No depth or vertical gait correction is attempted.',
                      'Timing recommendations are separate metadata; this image process creates no new frames and changes no frame order.',
                      'Existing source artwork variations remain. Visual result requires review.']}
    (destination/'manifest.json').write_text(json.dumps(manifest,ensure_ascii=False,indent=2)+'\n',encoding='utf-8')
    validation = dict(frame_count=len(records), upper_body_exact_all_frames=True,
        footwear_foreground_rigid_translation_exact=True, vertical_mapping_identity=True,
        independent_corrected_frames=40,mirrored_frames=24, horizontal_stride_scale=STRIDE_SCALE)
    (destination.parent/'stride-validation.json').write_text(json.dumps(validation,indent=2)+'\n',encoding='utf-8')
    review(source, destination)
    print(json.dumps(validation))


if __name__ == '__main__':
    main()
