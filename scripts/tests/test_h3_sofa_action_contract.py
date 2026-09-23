"""Pure CPU checks that generation plans use the installer's exact scene graph."""
import ast
import copy
import importlib.util
import hashlib
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('sofa_action', ROOT / 'scripts/prepare-h3-sofa-action.py')
action = importlib.util.module_from_spec(spec)
spec.loader.exec_module(action)


def review(command):
    return {'scene_id': action.SCENE, 'action': action.ACTION_IDS[command],
            'from': action.STATES[command][0], 'to': action.STATES[command][1],
            'decision': 'usable_native_av_preview' if command in ('greet','greet_blue') else 'usable_sofa_transition_candidate',
            'video_sha256': 'f' * 64, 'caption': 'greeting' if command in ('greet','greet_blue') else ''}


class SofaActionContractTests(unittest.TestCase):
    def test_scene_and_states_match_installer_source(self):
        constants = {}
        tree = ast.parse((ROOT / 'scripts/install-xiaomian-sofa-life.py').read_text(encoding='utf-8'))
        for node in tree.body:
            if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name):
                if node.targets[0].id in ('SCENE', 'ACTIONS'):
                    constants[node.targets[0].id] = ast.literal_eval(node.value)
        self.assertEqual(action.SCENE, constants['SCENE'])
        for command, action_id in action.ACTION_IDS.items():
            self.assertEqual(action.STATES[command], constants['ACTIONS'][action_id][:2])

    def test_valid_greet_and_transition_decisions(self):
        for command in action.STATES:
            with self.subTest(command=command):
                value = review(command)
                action.validate_prior_review(value, 'f' * 64, action.STATES[command][1])

    def test_old_scene_or_mismatched_bytes_or_state_is_rejected(self):
        original = review('stand')
        for field, value in [('scene_id', 'realistic_sofa_v1'), ('action', 'stand'),
                             ('video_sha256', 'a' * 64), ('from', 'standing_cream'),
                             ('to', 'away_cream'), ('decision', 'usable_action_preview')]:
            with self.subTest(field=field):
                changed = copy.deepcopy(original)
                changed[field] = value
                with self.assertRaises(ValueError): action.validate_prior_review(changed, 'f' * 64)

    def test_wrong_successor_state_is_rejected(self):
        with self.assertRaisesRegex(ValueError, 'required state'):
            action.validate_prior_review(review('leave'), 'f' * 64, 'seated_cream')

    def test_quiet_physical_action_does_not_inherit_greeting(self):
        changed = review('return')
        changed['caption'] = '你回来了，今天想一起做什么？'
        with self.assertRaisesRegex(ValueError, 'cannot inherit'):
            action.validate_prior_review(changed, 'f' * 64)

    def test_cream_prompt_bytes_remain_compatible(self):
        # Recorded before outfit routing was introduced, not derived from the
        # refactored implementation during this test.
        expected = {
            'greet': 'e0e26a95f435ebd85ef9b3259798a1076f7cdaa5270751e9e4694c11ddcab20f',
            'stand': 'cb2129b013b13dc88f391199a6ffd3c947bc35a0d1ad65c8e35396741d22ebad',
            'leave': '3b03be5bcce3008ab5538856261ac1da836cd6d5672f3ec93d691d020892392a',
            'return': '21e009a3e21d3be7d337dddf905c3944b4e87391df4a32d65d8df67c0a53f21d',
            'sit': '61fdbed7e782adc5b14717536d8305834c965f15411f4abef8badadc4e705754',
        }
        for command, digest in expected.items():
            with self.subTest(command=command):
                self.assertEqual(hashlib.sha256(action.build_prompt(command).encode()).hexdigest(), digest)

    def test_new_outfit_actions_require_real_previous_video_and_tail(self):
        for command in action.OUTFIT_ACTIONS:
            with self.subTest(command=command):
                with self.assertRaisesRegex(ValueError, 'from-video'):
                    action.validate_action_inputs(command, None, Path('tail.png'))
                with self.assertRaisesRegex(ValueError, 'last image'):
                    action.validate_action_inputs(command, Path('actual.mp4'), None)
                action.validate_action_inputs(command, Path('actual.mp4'), Path('tail.png'))

    def test_legacy_source_options_are_preserved(self):
        for command in ('greet', 'stand', 'leave'):
            action.validate_action_inputs(command, None, None)
        for command in ('sit', 'return'):
            with self.assertRaises(ValueError):
                action.validate_action_inputs(command, None, None)
            action.validate_action_inputs(command, None, Path('tail.png'))

    def test_blue_routing_preserves_outfit_except_explicit_change(self):
        for command in ('sit_blue', 'stand_blue', 'leave_blue', 'return_blue'):
            start, end = action.STATES[command]
            self.assertTrue(start.endswith('_blue') and end.endswith('_blue'))
            prompt = action.build_prompt(command)
            self.assertIn('light-blue cable-knit home dress', prompt)
            self.assertNotIn('cream', prompt)
            self.assertIn('no speech', prompt)
        self.assertNotIn('cream', action.COMMON)
        self.assertEqual(action.STATES['change_blue'], ('away_cream', 'standing_blue'))
        self.assertEqual(action.STATES['change_cream'], ('away_blue', 'standing_cream'))
        for command in ('change_blue', 'change_cream'):
            self.assertIn('changed clothing completely outside the camera view', action.build_prompt(command))
            self.assertIn('no dressing, undressing, fabric morphing', action.build_prompt(command))
            self.assertIn('no speech', action.build_prompt(command))

    def test_blue_source_rejects_cream_pose_and_wrong_caption(self):
        with self.assertRaisesRegex(ValueError, 'required state'):
            action.validate_prior_review(review('stand'), 'f' * 64, action.STATES['sit_blue'][0])
        changed = review('change_blue')
        changed['caption'] = '你回来了，今天想一起做什么？'
        with self.assertRaisesRegex(ValueError, 'cannot inherit'):
            action.validate_prior_review(changed, 'f' * 64)

    def test_all_quiet_actions_retain_empty_expected_caption(self):
        for command in action.STATES:
            if command not in ('greet','greet_blue'):
                self.assertEqual(action.expected_caption(command), '')
                self.assertEqual(action.default_frames(command), 73)

    def test_blue_greeting_requires_one_real_seated_endpoint_for_both_images(self):
        self.assertEqual(action.STATES['greet_blue'], ('seated_blue','seated_blue'))
        self.assertEqual(action.default_frames('greet_blue'), 107)
        self.assertEqual(action.expected_caption('greet_blue'), '你回来了，今天想一起做什么？')
        action.validate_action_inputs('greet_blue', Path('reviewed-blue-sit.mp4'), None)
        with self.assertRaisesRegex(ValueError, 'from-video'):
            action.validate_action_inputs('greet_blue', None, None)
        with self.assertRaisesRegex(ValueError, 'same actual'):
            action.validate_action_inputs('greet_blue', Path('reviewed-blue-sit.mp4'), Path('another.png'))
        action.validate_prior_review(review('sit_blue'), 'f' * 64, 'seated_blue')
        with self.assertRaisesRegex(ValueError, 'required state'):
            action.validate_prior_review(review('sit'), 'f' * 64, 'seated_blue')
        prompt = action.build_prompt('greet_blue')
        self.assertIn('light-blue cable-knit home dress', prompt)
        self.assertIn('says in Mandarin Chinese', prompt)
        self.assertNotIn('cream', prompt)


if __name__ == '__main__':
    unittest.main()
