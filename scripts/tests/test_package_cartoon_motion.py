"""CPU codec/metadata fixtures only; these are NOT generated or accepted motions.

All temporary material stays under project output and is removed after the tests.
No installer write, model, application, asset or user setting is used.
"""
import copy
from fractions import Fraction
import importlib.util
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import patch

import av
import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'scripts' / file)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


package = load('cartoon_package', 'package-cartoon-motion.py')
joins = load('cartoon_join_checks', 'compare-h3-scene-joins.py')


def write_json(path, value):
    path.write_text(json.dumps(value), encoding='utf-8')


def codec_fixture(path):
    """One second of colored blocks and digital silence; no character/action."""
    with av.open(str(path), mode='w') as output:
        video = output.add_stream('libx264', rate=24)
        video.width, video.height = 1024, 576
        video.pix_fmt = 'yuv420p'
        video.options = {'preset': 'ultrafast', 'crf': '30', 'threads': '1'}
        audio = output.add_stream('aac', rate=32000)
        audio.layout = 'stereo'
        for index in range(24):
            rgb = np.full((576, 1024, 3), (96, 144, 192), dtype=np.uint8)
            rgb[80:160, index * 8:index * 8 + 80] = (220, 40, 90)
            frame = av.VideoFrame.from_ndarray(rgb, format='rgb24')
            frame.pts, frame.time_base = index, Fraction(1, 24)
            for packet in video.encode(frame):
                output.mux(packet)
        for packet in video.encode(None):
            output.mux(packet)
        for start in range(0, 32000, 1024):
            frame = av.AudioFrame.from_ndarray(np.zeros((2, min(1024, 32000 - start)), dtype=np.float32),
                                               format='fltp', layout='stereo')
            frame.sample_rate, frame.time_base, frame.pts = 32000, Fraction(1, 32000), start
            for packet in audio.encode(frame):
                output.mux(packet)
        for packet in audio.encode(None):
            output.mux(packet)


class CartoonPackageTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fixtures = tempfile.TemporaryDirectory(prefix='.cartoon-package-codec-tests-', dir=ROOT / 'output')
        cls.base = Path(cls.fixtures.name)
        cls.fixture = cls.base / 'colored-blocks-not-an-action.mp4'
        codec_fixture(cls.fixture)

    @classmethod
    def tearDownClass(cls):
        cls.fixtures.cleanup()

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='case-', dir=self.base)
        self.root = Path(self.temporary.name)
        self.source = self.root / 'output/original'
        (self.source / 'qa').mkdir(parents=True)
        self.video = self.source / 'sample.mp4'
        shutil.copyfile(self.fixture, self.video)
        self.image = self.root / 'output/input.png'
        Image.new('RGB', (1024, 576), '#777777').save(self.image)
        self.workflow = self.source / 'workflow-reference.api.json'
        write_json(self.workflow, {'fixture': 'codec packaging only; not an H3 action'})
        self.run = {'generator': 'synthetic codec test only; NOT a generated action',
                    'source_image': str(self.image), 'source_image_sha256': package.sha(self.image),
                    'source_last_image': str(self.image), 'last_image_sha256': package.sha(self.image),
                    'workflow_sha256': package.sha(self.workflow), 'video_sha256': package.sha(self.video)}
        write_json(self.source / 'run.json', self.run)
        self.review_path = self.source / 'qa/visual-review.json'
        self.review = {'scene_id': package.SCENE, 'action': 'greet', 'from': 'seated_cream', 'to': 'seated_cream',
                       'video_sha256': package.sha(self.video), 'decision': 'usable_native_av_preview',
                       'caption': '', 'frames': 24, 'test_fixture_only': True,
                       'observations': ['Synthetic codec fixture only. Never install as a character motion.']}
        write_json(self.review_path, self.review)
        self.target = self.root / 'output/delivery'
        self.patches = [patch.object(package, 'ROOT', self.root), patch.object(package.validation, 'ROOT', self.root),
                        patch.object(joins, 'ROOT', self.root), patch.object(joins.endpoints, 'ROOT', self.root)]
        for item in self.patches:
            item.start()

    def tearDown(self):
        for item in reversed(self.patches):
            item.stop()
        self.temporary.cleanup()

    def plan(self, action='greet'):
        return package.make_plan(action, self.video, self.target)

    def test_dry_run_validates_without_writing(self):
        before = {str(path.relative_to(self.root)): package.sha(path) for path in self.root.rglob('*') if path.is_file()}
        plan = self.plan()
        self.assertEqual(plan['record']['frames'], 24)
        self.assertEqual(plan['record']['audio_streams'], 1)
        self.assertFalse(self.target.exists())
        self.assertEqual(before, {str(path.relative_to(self.root)): package.sha(path)
                                  for path in self.root.rglob('*') if path.is_file()})

    def test_real_remux_preserves_frames_pts_packets_and_installer_contract(self):
        before = package.sha(self.video)
        result = package.prepare(self.plan())
        self.assertTrue(result['prepared'])
        self.assertFalse(result['installed'])
        self.assertEqual(before, package.sha(self.video))
        _, _, record, speech = package.validation.validate_clip('greet', self.target / 'sample.mp4')
        self.assertEqual(record['audio_streams'], 0)
        self.assertIsNone(speech)
        source, _, _ = package.inspect_video(self.video)
        delivery, first, last = package.inspect_video(self.target / 'sample.mp4')
        self.assertEqual(source['frames'], delivery['frames'])
        self.assertEqual(source['packets'], delivery['packets'])
        self.assertEqual(delivery['metadata']['audio_streams'], 0)
        for name, actual in [('first-frame.png', first), ('last-frame.png', last)]:
            with Image.open(self.target / 'qa' / name) as image:
                self.assertEqual(actual.tobytes(), image.convert('RGB').tobytes())
        provenance = json.loads((self.target / 'provenance.json').read_text())
        self.assertEqual(provenance['source_visual_review_snapshot'], self.review)
        self.assertEqual(provenance['input_image']['last_frame']['sha256'], package.sha(self.image))
        self.assertEqual(provenance['input_image']['run_sha256'], package.sha(self.source / 'run.json'))

    def test_pose_and_review_decision_are_preserved_for_stand_and_sit(self):
        for action, poses in [('stand_cream', ('seated_cream', 'standing_cream')),
                              ('sit_cream', ('standing_cream', 'seated_cream'))]:
            with self.subTest(action=action):
                self.review.update(action=action, **{'from': poses[0], 'to': poses[1]},
                                   decision='usable_sofa_transition_candidate')
                write_json(self.review_path, self.review)
                target = self.target.with_name(action)
                package.prepare(package.make_plan(action, self.video, target))
                _, _, record, _ = package.validation.validate_clip(action, target / 'sample.mp4')
                self.assertEqual((record['from'], record['to']), poses)

    def test_wrong_hash_scene_action_pose_decision_and_caption_are_refused(self):
        for field, wrong in [('video_sha256', '0' * 64), ('scene_id', 'realistic_xiaomian_sofa_v3'),
                             ('action', 'sit_cream'), ('from', 'away_cream'), ('to', 'standing_cream'),
                             ('decision', 'pending'), ('caption', 'unwanted spoken subtitle'), ('frames', 23)]:
            with self.subTest(field=field):
                modified = {**self.review, field: wrong}
                write_json(self.review_path, modified)
                with self.assertRaises(ValueError):
                    self.plan()
                self.assertFalse(self.target.exists())

    def test_unknown_action_is_refused(self):
        with self.assertRaises(ValueError):
            self.plan('leave_cream')

    def test_changed_input_image_workflow_last_reference_and_run_video_are_refused(self):
        for key in ['source_image_sha256', 'last_image_sha256', 'workflow_sha256', 'video_sha256']:
            with self.subTest(key=key):
                write_json(self.source / 'run.json', {**self.run, key: '0' * 64})
                with self.assertRaises(ValueError):
                    self.plan()
                self.assertFalse(self.target.exists())

    def test_existing_destination_is_never_overwritten(self):
        self.target.mkdir()
        sentinel = self.target / 'keep.txt'
        sentinel.write_text('preserve')
        with self.assertRaises(ValueError):
            self.plan()
        self.assertEqual(sentinel.read_text(), 'preserve')

    def test_existing_target_created_after_plan_is_refused(self):
        plan = self.plan()
        self.target.mkdir()
        with self.assertRaises(ValueError):
            package.prepare(plan)
        self.assertEqual(list(self.target.iterdir()), [])

    def test_source_or_review_change_after_plan_is_refused(self):
        plan = self.plan()
        write_json(self.review_path, {**self.review, 'new_note': 'changed after validation'})
        with self.assertRaises(ValueError):
            package.prepare(plan)
        self.assertFalse(self.target.exists())

    def test_path_escape_and_source_nesting_are_refused(self):
        for target in [self.root / 'outside', self.root / 'output/../outside', self.root / 'output',
                       self.source / 'nested-delivery']:
            with self.subTest(target=target), self.assertRaises(ValueError):
                package.make_plan('greet', self.video, target)
        outside = self.root / 'outside.mp4'
        shutil.copyfile(self.video, outside)
        with self.assertRaises(ValueError):
            package.make_plan('greet', outside, self.target)

    def test_mismatched_frames_pts_packets_or_audio_are_refused(self):
        before, _, _ = package.inspect_video(self.video)
        for change in ['pixels', 'pts', 'packets', 'audio', 'extra_stream', 'count']:
            with self.subTest(change=change):
                after = copy.deepcopy(before)
                after['metadata']['audio_streams'] = 0
                if change == 'pixels':
                    after['frames'][0]['rgb24_sha256'] = '0' * 64
                elif change == 'pts':
                    after['frames'][0]['pts_seconds'] = [1, 24]
                elif change == 'packets':
                    after['packets'][0] = '0' * 64
                elif change == 'audio':
                    after['metadata']['audio_streams'] = 1
                elif change == 'extra_stream':
                    after['metadata']['extra_streams'] = 1
                else:
                    after['frames'].pop()
                with self.assertRaises(ValueError):
                    package.verify_equivalence(before, after, 24)

    def test_failed_equivalence_does_not_publish_review_or_destination(self):
        with patch.object(package, 'verify_equivalence', side_effect=ValueError('injected codec mismatch')):
            with self.assertRaises(ValueError):
                package.prepare(self.plan())
        self.assertFalse(self.target.exists())
        self.assertEqual(list(self.target.parent.glob('.cartoon-package-*')), [])

    def test_join_scene_selection_separates_cartoon_and_default_realistic(self):
        entry = 'greet=' + str(self.video)
        with self.assertRaises(ValueError):
            joins.reviewed_clip(entry)  # Existing realistic default stays unchanged.
        record, _, _ = joins.reviewed_clip(entry, package.SCENE)
        self.assertEqual(record['action'], 'greet')
        self.review['scene_id'] = 'realistic_xiaomian_sofa_v3'
        write_json(self.review_path, self.review)
        record, _, _ = joins.reviewed_clip(entry)
        self.assertEqual(record['action'], 'greet')
        with self.assertRaises(ValueError):
            joins.reviewed_clip(entry, package.SCENE)
        with self.assertRaises(ValueError):
            joins.reviewed_clip(entry, 'arbitrary_scene')

    def test_join_scene_selection_still_checks_review_hash(self):
        self.review['video_sha256'] = '0' * 64
        write_json(self.review_path, self.review)
        with self.assertRaises(ValueError):
            joins.reviewed_clip('greet=' + str(self.video), package.SCENE)


if __name__ == '__main__':
    unittest.main()
