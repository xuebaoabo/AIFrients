"""Import the reviewed 3D mannequin PNGs as a separate experimental appearance.

All images are verified against the Godot render manifest before copying.
Existing files with different content are never overwritten.
"""
from __future__ import annotations

import hashlib
import json
import shutil
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'output/character-resources/walk_3d_trial_v1'
TARGET = ROOT / 'assets/characters/xiaomian/walk_3d_trial_v1'
DIRECTIONS = ('front', 'front_right', 'right', 'back_right',
              'back', 'back_left', 'left', 'front_left')


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> None:
    walk = json.loads((SOURCE / 'frames_8_1024/render_manifest.json').read_text())
    idle = json.loads((SOURCE / 'idle_1024/render_manifest.json').read_text())
    assert walk['animation'] == 'Walk_Loop' and idle['animation'] == 'Idle_Loop'
    assert walk['model_sha256'] == idle['model_sha256']
    assert walk['frames_per_direction'] == 8 and len(walk['image_frames']) == 64
    for key in ('uniform_scale', 'ortho_size', 'camera_position', 'source_floor_y'):
        assert walk['calibration'][key] == idle['calibration'][key], key

    records = {item['filename']: item for item in walk['image_frames']}
    plan = [(SOURCE / 'idle_1024' / idle['image_frames'][0]['filename'],
             Path('idle.png'), idle['image_frames'][0])]
    for direction in DIRECTIONS:
        for index in range(1, 9):
            filename = f'walk_{direction}_{index:02d}.png'
            plan.append((SOURCE / 'frames_8_1024' / filename,
                         Path('walk') / filename, records[filename]))

    manifest_assets = []
    for source, relative, record in plan:
        actual_hash = digest(source)
        if actual_hash != record['png_sha256']:
            raise ValueError(f'Render manifest hash mismatch: {source}')
        with Image.open(source) as image:
            if image.mode != 'RGBA' or image.size != (1024, 1536):
                raise ValueError(f'Expected RGBA 1024x1536: {source}')
            alpha = image.getchannel('A')
            if alpha.getextrema() != (0, 255) or alpha.getbbox() is None:
                raise ValueError(f'Invalid transparent sprite: {source}')
            x0, y0, x1, y1 = alpha.getbbox()
            if x0 <= 0 or y0 <= 0 or x1 >= 1024 or y1 >= 1536:
                raise ValueError(f'Figure touches canvas edge: {source}')
        destination = TARGET / relative
        if destination.exists() and digest(destination) != actual_hash:
            raise ValueError(f'Refusing to overwrite changed runtime asset: {destination}')
        manifest_assets.append({'file': relative.as_posix(), 'sha256': actual_hash,
                                'source': source.relative_to(ROOT).as_posix(),
                                'sample_time_seconds': record['time_seconds']})

    # Validate the complete batch before writing any runtime image.
    for source, relative, _ in plan:
        destination = TARGET / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        if not destination.exists():
            shutil.copy2(source, destination)
        assert digest(destination) == digest(source)
    license_source = SOURCE / 'source/License.txt'
    shutil.copy2(license_source, TARGET / 'License.txt')
    manifest = {
        'schema_version': 1, 'appearance_id': 'walk_3d_trial_v1',
        'status': 'experimental_mannequin_not_cream_knit_model',
        'source_author': 'Quaternius', 'license': 'CC0-1.0',
        'source_url': 'https://quaternius.itch.io/universal-animation-library',
        'source_model_sha256': walk['model_sha256'],
        'render_engine': walk['engine']['string'],
        'canvas': [1024, 1536], 'anchor': [512, 1510],
        'walk_animation': 'Walk_Loop', 'source_cycle_seconds': walk['clip_length_seconds'],
        'runtime_frame_durations_ms': [167, 166, 167, 167, 166, 167, 166, 167],
        'runtime_cycle_ms': 1333,
        'source_stride_pixels': 1.3 * walk['calibration']['pixels_per_source_meter'],
        'projection_note': 'Horizontal orthographic camera. Sideways motion is stride-calibrated; other headings are screen-direction experiments.',
        'expressions': 'All expression states use this mannequin idle; no cream-knit images.',
        'assets': manifest_assets,
    }
    (TARGET / 'manifest.json').write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({'directory': str(TARGET), 'verified_pngs': len(plan),
                      'directions': len(DIRECTIONS), 'cycle_ms': 1333}))


if __name__ == '__main__':
    main()
