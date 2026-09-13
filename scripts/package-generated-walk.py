"""Package five drawn PNG cycles and three explicitly recorded mirrored cycles."""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

from PIL import Image, ImageOps

SOURCE_DIRECTIONS = ('front', 'front_right', 'right', 'back_right', 'back')
MIRRORS = {'front_left': 'front_right', 'left': 'right', 'back_left': 'back_right'}


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('frames', type=Path)
    parser.add_argument('destination', type=Path)
    parser.add_argument('--overwrite', action='store_true')
    args = parser.parse_args()
    source, destination = args.frames.resolve(), args.destination.resolve()
    if source == destination or source in destination.parents or destination in source.parents:
        parser.error('Source and destination must be separate non-nested directories')
    originals = {direction: [source / direction / f'walk_{direction}_{i:02}.png' for i in range(1, 9)]
                 for direction in SOURCE_DIRECTIONS}
    missing = [str(p) for paths in originals.values() for p in paths if not p.exists()]
    if missing:
        parser.error('Missing drawn frames: ' + ', '.join(missing))
    if list(destination.glob('walk_*.png')) and not args.overwrite:
        parser.error('Output already exists; use explicit --overwrite for derived resources')
    # Read and validate every source before writing the completed package.
    prepared = {}
    for direction, paths in originals.items():
        for i, path in enumerate(paths, 1):
            with Image.open(path) as image:
                if image.size != (1024, 1536) or image.mode != 'RGBA':
                    parser.error(f'Unexpected dimensions/mode: {path}')
                rgba = image.copy()
            alpha = rgba.getchannel('A')
            if alpha.getextrema() != (0, 255):
                parser.error(f'Expected true transparent/opaque pixels: {path}')
            bbox = alpha.getbbox()
            # Only front/side views have a visually checked lowest planted shoe.
            # Rear view projection is retained: a low visible sole can be airborne.
            dy = 1510 - bbox[3] if direction in ('front', 'front_right', 'right') else 0
            if bbox[1] + dy < 0 or bbox[3] + dy > 1536:
                parser.error(f'Alignment would crop the character: {path}')
            if dy:
                moved = Image.new('RGBA', rgba.size)
                moved.paste(rgba, (0, dy))
                rgba = moved
            prepared[(direction, i)] = (rgba, path, dy)
    destination.mkdir(parents=True, exist_ok=True)
    assets = []
    for direction in (*SOURCE_DIRECTIONS, *MIRRORS):
        source_direction = MIRRORS.get(direction, direction)
        mirrored = direction in MIRRORS
        for i in range(1, 9):
            rgba, path, dy = prepared[(source_direction, i)]
            final = ImageOps.mirror(rgba) if mirrored else rgba
            filename = f'walk_{direction}_{i:02}.png'
            target = destination / filename
            final.save(target, format='PNG')
            assets.append({
                'file': filename, 'direction': direction, 'frame_index': i,
                'sha256': sha(target),
                'source_frame': f'{source_direction}/walk_{source_direction}_{i:02}.png',
                'source_sha256': sha(path),
                'production': 'horizontal_mirror_of_complete_cycle' if mirrored else 'imagegen_then_chroma_key',
                'translation_px_before_mirroring': [0, dy],
                'rescaled': False,
            })
    manifest = {
        'schema_version': 1, 'pack_id': 'cream_knit_walk_png_v2',
        'status': 'candidate_artwork_not_runtime_accepted', 'installed_in_app': False,
        'canvas': [1024, 1536], 'anchor': [512, 1510], 'pixel_format': 'RGBA',
        'direction_count': 8, 'frames_per_direction': 8, 'total_frames': 64,
        'independently_drawn_selected_frames': 40, 'mirrored_derived_frames': 24,
        'drawing_tool': 'built-in image_gen', 'postprocessing': 'local Python, Pillow, NumPy; user authorized',
        'recommended_preview_durations_ms': [167, 166, 167, 167, 166, 167, 166, 167],
        'source_pose': 'Quaternius UAL1_Standard Walk_Loop; pose reference only, not character rendering',
        'identity_reference': 'assets/characters/xiaomian/character_pack_v03/cream_knit_v1/idle.png',
        'alignment': 'Front/side sprites translated vertically to lowest shoe alpha bottom 1510; rear projections retained. No per-frame scaling or body deformation.',
        'limitations': [
            'Appearance and gait are generated approximations, not a pixel-identical or perfectly registered animation.',
            'Hair contours, shading and some transitions still vary across frames.',
            'Rear diagonal torso angle and foot trajectory especially require visual review.',
            'Technical alpha/completeness validation is not motion-quality acceptance.',
            'Mirrored directions also reflect asymmetric hair details and reverse anatomical phase sides.',
        ],
        'assets': assets,
    }
    (destination / 'manifest.json').write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({'total_frames': len(assets), 'drawn': 40, 'mirrored': 24,
                      'destination': str(destination)}, ensure_ascii=False))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
