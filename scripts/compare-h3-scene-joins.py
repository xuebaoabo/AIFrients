"""Inspect every installed-pose-compatible join of explicitly reviewed H3 clips.

Produces measurements and side-by-side endpoint images only. It never approves,
installs, modifies or re-encodes a source video.
"""
from __future__ import annotations

import argparse
import importlib.util
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('h3_endpoints', ROOT / 'scripts/compare-h3-endpoints.py')
endpoints = importlib.util.module_from_spec(spec)
spec.loader.exec_module(endpoints)
SCENE = 'realistic_xiaomian_sofa_v3'
SCENES = (SCENE, 'cartoon_xiaomian_sofa_v1')


def reviewed_clip(entry, scene=SCENE):
    if scene not in SCENES:
        raise ValueError('Unsupported sofa scene')
    action, separator, value = entry.partition('=')
    if not separator or not action or not value:
        raise ValueError('Use --clip ACTION=OUTPUT_VIDEO')
    path = Path(value).resolve()
    if not path.is_relative_to(ROOT / 'output') or not path.is_file():
        raise ValueError('Clip must be an existing project output video')
    review_path = path.parent / 'qa/visual-review.json'
    review = json.loads(review_path.read_text(encoding='utf-8'))
    digest = endpoints.sha(path)
    expected = 'usable_native_av_preview' if action in ('greet','greet_blue') else 'usable_sofa_transition_candidate'
    if (review.get('scene_id') != scene or review.get('action') != action
            or review.get('video_sha256') != digest or review.get('decision') != expected):
        raise ValueError('Clip lacks a matching accepted action review: ' + action)
    first, last, count = endpoints.clip_ends(path)
    return {'action': action, 'video': str(path), 'video_sha256': digest,
            'review_sha256': endpoints.sha(review_path), 'from': review['from'], 'to': review['to'],
            'frame_count': count}, first, last


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--scene', choices=SCENES, default=SCENE,
                        help='Exact reviewed scene; existing realistic scene remains the default')
    parser.add_argument('--clip', action='append', required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if not output.is_relative_to(ROOT / 'output'):
        raise ValueError('Write the join report under project output')
    checked = [reviewed_clip(value, args.scene) for value in args.clip]
    if len({record['action'] for record, _, _ in checked}) != len(checked):
        raise ValueError('Each action may appear only once')
    output.mkdir(parents=True, exist_ok=True)
    joins = []
    for before, _, last in checked:
        for after, first, _ in checked:
            if before['to'] != after['from']:
                continue
            name = before['action'] + '_to_' + after['action']
            # The names came from matching action reviews, but keep output
            # filenames confined even if a local review was edited manually.
            import re
            if not re.fullmatch(r'[a-z0-9_]+', name):
                raise ValueError('Action name cannot be used as a local filename')
            sheet = endpoints.sheet(output, name, last, first,
                                    before['action'] + ' actual last', after['action'] + ' actual first')
            joins.append({'before': before['action'], 'after': after['action'],
                          'shared_pose': before['to'], 'metrics': endpoints.metrics(last, first),
                          'contact_sheet': sheet, 'visual_review': 'pending'})
    report = {'schema_version': 1, 'scene_id': args.scene, 'clips': [record for record, _, _ in checked],
              'joins': joins, 'status': 'measurements_only_manual_boundary_review_required',
              'limits': ['Pose compatibility is necessary but does not prove physical or visual continuity.',
                         'The complete clips still need their own visual/audio review.',
                         'A small RGB difference is not a pixel-perfect seamlessness claim.']}
    (output / 'joins.json').write_text(json.dumps(report, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({'report': str(output / 'joins.json'), 'actions': len(checked), 'join_count': len(joins),
                      'whole_frame_mae': {row['before'] + ' -> ' + row['after']:
                                          row['metrics']['whole_frame']['mean_abs_rgb_255'] for row in joins}}))


if __name__ == '__main__':
    main()
