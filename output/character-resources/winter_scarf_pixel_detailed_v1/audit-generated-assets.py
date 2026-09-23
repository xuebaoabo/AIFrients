"""Read selected original PNGs and write only JSON measurements (never pixels)."""
from pathlib import Path
import argparse
import hashlib
import json
from PIL import Image

parser = argparse.ArgumentParser()
parser.add_argument('pack', choices=['winter_scarf_pixel_detailed_v1', 'winter_scarf_pixel_simple_v1',
                                  'future_starlight_pixel_detailed_v1', 'future_starlight_pixel_simple_v1'])
args = parser.parse_args()
base = Path(__file__).resolve().parent.parent / args.pack
selection = json.loads((base / 'selection.json').read_text(encoding='utf-8-sig'))
records = []
problems = []
for kind in ('expressions', 'walks'):
    for name, entry in selection[kind].items():
        path = base / entry['source']
        with Image.open(path) as image:
            image.load()
            record = {'kind': kind, 'id': name, 'source': entry['source'], 'size': list(image.size),
                      'mode': image.mode, 'sha256': hashlib.sha256(path.read_bytes()).hexdigest()}
            if image.mode != 'RGBA':
                problems.append(f'{kind}/{name}: not RGBA')
                records.append(record)
                continue
            alpha = image.getchannel('A')
            solid = alpha.point(lambda value: 255 if value >= 32 else 0)
            record['alpha_extrema'] = list(alpha.getextrema())
            record['visible_bounds'] = solid.getbbox()
            if alpha.getextrema()[0] != 0:
                problems.append(f'{kind}/{name}: no transparent alpha')
            if kind == 'expressions':
                if image.size != (1024, 1536):
                    problems.append(f'{kind}/{name}: expression is not 1024x1536')
            else:
                width, height = image.size
                regions = entry.get('frame_regions')
                if regions is None:
                    if width % 4 or height % 2:
                        problems.append(f'{kind}/{name}: requires explicit frame_regions')
                        regions = []
                    else:
                        cw, ch = width // 4, height // 2
                        regions = [[i % 4 * cw, i // 4 * ch, cw, ch] for i in range(8)]
                frames = []
                for index, (x, y, w, h) in enumerate(regions):
                    bounds = solid.crop((x, y, x + w, y + h)).getbbox()
                    frames.append({'index': index, 'region': [x, y, w, h], 'visible_bounds': bounds})
                    if not bounds:
                        problems.append(f'{kind}/{name}/{index}: empty frame')
                    elif bounds[0] < 2 or bounds[1] < 2 or bounds[2] > w - 2 or bounds[3] > h - 2:
                        problems.append(f'{kind}/{name}/{index}: visible pixels touch frame edge')
                record['frames'] = frames
                if len(frames) != 8:
                    problems.append(f'{kind}/{name}: not eight regions')
            records.append(record)
report = {'pack': args.pack, 'expressions': len(selection['expressions']), 'directions': len(selection['walks']),
          'original_image_bytes_modified': False, 'problems': problems, 'assets': records}
(base / 'asset-audit.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
print(json.dumps({'pack': args.pack, 'expressions': report['expressions'], 'directions': report['directions'],
                  'problems': problems, 'report': str(base / 'asset-audit.json')}))
