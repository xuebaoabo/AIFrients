"""CPU-only checks for preserving the approved cartoon reference composition."""
import importlib.util
import copy
import hashlib
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('cartoon_preparer', ROOT / 'scripts/prepare-h3-cartoon-action.py')
cartoon = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cartoon)


class CartoonPreparationTests(unittest.TestCase):
    def test_old_greeting_prompt_is_byte_identical(self):
        self.assertEqual(cartoon.build_prompt('greet'), cartoon.PROMPT)
        self.assertEqual(hashlib.sha256(cartoon.PROMPT.encode()).hexdigest(),
                         '514774178405593b41d6aac48480c7e6d50379100b167a5836586ae05bf16fe5')

    def test_movement_requires_reviewed_source_and_hash_bound_tail(self):
        for action in ('stand', 'sit'):
            cartoon.validate_action_inputs(action, Path('prior.mp4'), Path('tail.png'), 'a' * 64)
            for source, tail, digest in ((None, Path('tail.png'), 'a'*64),
                                         (Path('prior.mp4'), None, 'a'*64),
                                         (Path('prior.mp4'), Path('tail.png'), None)):
                with self.subTest(action=action, source=source, tail=tail), self.assertRaises(ValueError):
                    cartoon.validate_action_inputs(action, source, tail, digest)

    def test_greeting_does_not_accept_movement_contract(self):
        cartoon.validate_action_inputs('greet', None, None, None)
        with self.assertRaises(ValueError):
            cartoon.validate_action_inputs('greet', Path('prior.mp4'), None, None)

    def test_prior_scene_action_states_digest_and_empty_caption_are_bound(self):
        review = dict(scene_id=cartoon.SCENE, action='greet', **{'from':'seated_cream', 'to':'seated_cream'},
                      video_sha256='a'*64, decision='usable_native_av_preview', caption='')
        cartoon.validate_prior_review(review, 'a'*64, 'seated_cream')
        for key, wrong in (('scene_id', 'realistic_xiaomian_sofa_v3'), ('action', 'unknown'),
                           ('from', 'standing_cream'), ('to', 'standing_cream'), ('video_sha256', 'b'*64),
                           ('decision', 'usable_sofa_transition_candidate'), ('caption', 'hello')):
            altered = copy.deepcopy(review); altered[key] = wrong
            with self.subTest(key=key), self.assertRaises(ValueError):
                cartoon.validate_prior_review(altered, 'a'*64, 'seated_cream')
        with self.assertRaises(ValueError):
            cartoon.validate_prior_review(review, 'a'*64, 'standing_cream')

    def test_sit_requires_reviewed_standing_endpoint(self):
        review = dict(scene_id=cartoon.SCENE, action='stand_cream', **{'from':'seated_cream', 'to':'standing_cream'},
                      video_sha256='a'*64, decision='usable_sofa_transition_candidate', caption='')
        cartoon.validate_prior_review(review, 'a'*64, 'standing_cream')

    def test_action_scope_preserves_fixed_2d_scene_and_stops_after_movement(self):
        self.assertEqual(set(cartoon.ACTION_IDS), {'greet', 'stand', 'sit'})
        for action in ('stand', 'sit'):
            prompt = cartoon.build_prompt(action)
            for expected in ('2D hand-drawn anime', 'Do not convert her into a real human',
                             'gray fabric sofa', 'cream cable-knit home dress', 'Never zoom out', 'first half', 'no speech, singing, music'):
                self.assertIn(expected, prompt)
        self.assertIn('entire second half', cartoon.build_prompt('stand'))

    def test_approved_canvas_uses_subpixel_crop_and_uniform_scale(self):
        result = cartoon.normalization_geometry((1672, 941))
        self.assertEqual(result['output_size'], [1024, 576])
        for actual, expected in zip(result['crop_ltrb'], [0, .25, 1672, 940.75]):
            self.assertAlmostEqual(actual, expected)
        self.assertAlmostEqual(result['uniform_scale_x'], 1024 / 1672)
        self.assertEqual(result['uniform_scale_x'], result['uniform_scale_y'])
        self.assertLess(result['maximum_cropped_fraction'], .001)

    def test_exact_canvas_needs_no_crop_or_stretch(self):
        result = cartoon.normalization_geometry((1024, 576))
        self.assertEqual(result['crop_ltrb'], [0, 0, 1024, 576])
        self.assertEqual(result['uniform_scale_x'], 1)
        self.assertEqual(result['maximum_cropped_fraction'], 0)

    def test_large_composition_changes_are_refused(self):
        for size in ((768, 1024), (1024, 1024), (0, 576), (1024, -1)):
            with self.subTest(size=size), self.assertRaises(ValueError):
                cartoon.normalization_geometry(size)

    def test_greeting_preserves_cartoon_style_and_has_no_fixed_line(self):
        self.assertEqual(cartoon.SCENE, 'cartoon_xiaomian_sofa_v1')
        self.assertIn('2D hand-drawn anime', cartoon.PROMPT)
        self.assertIn('Do not convert her into a real human', cartoon.PROMPT)
        self.assertIn('gray fabric sofa', cartoon.PROMPT)
        self.assertIn('both hands resting together on her lap', cartoon.PROMPT)
        self.assertIn('no speech, singing, music', cartoon.PROMPT)
        self.assertNotIn('Mandarin', cartoon.PROMPT)
        self.assertNotIn('black leather sofa', cartoon.PROMPT)


if __name__ == '__main__':
    unittest.main()
