"""Self-contained CPU contracts for resumable H3 memory profiles.

These tests never read candidate files, model weights, or the Comfy installation.
"""
import argparse
import copy
import hashlib
import importlib.util
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('runner', ROOT / 'scripts/h3-staged-runner.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


def config_fixture():
    """Minimal in-memory recipe with the original first-frame-only contract."""
    config = {
        'source_image_sha256': 'image-fixture',
        'workflow_sha256': 'workflow-fixture',
        'model_revision': 'model-revision-fixture',
        'models': [{'target': 'unused-model-fixture', 'expected_sha256': 'model-fixture'}],
        'parameters': {'width': 1024, 'height': 576, 'length': 107, 'prompt': 'fixture'},
        'seed': 42,
        'steps': 8,
        'sampler': 'euler',
        'scheduler': 'simple',
        'attention': 'pytorch attention',
        'process_flags': runner.FLAGS.copy(),
        'native_source_fingerprints': [],
        'workspace_root': 'unused-workspace-fixture',
        'stages': {},
    }
    config['recipe_sha256'] = runner.recipe_hash(config)
    return config


def attempt_fixture(stage, value, status='failed'):
    option = '--' + stage + '-reserve-vram'
    return {
        'status': status,
        'attempt': 2,
        'command': ['unused-python', 'unused-runner.py', 'worker', '--stage', stage,
                    option, str(value)],
    }


def conditioning_receipt(flags, reserve):
    return {'conditioning_execution': {
        'initial_device': 'cpu' if reserve is not None else 'cuda',
        'load_device': 'cuda',
        'offload_device': 'cpu',
        'native_partial_loading': reserve is not None,
        'actual_process_flags': flags.copy(),
    }}


class SamplingMemoryProfileTests(unittest.TestCase):
    def test_override_is_sampling_only_and_keeps_saved_recipe(self):
        config = config_fixture()
        original = copy.deepcopy(config)
        for stage in runner.STAGES:
            flags = runner.stage_process_flags(config, stage, 36)
            self.assertEqual(flags[flags.index('--reserve-vram') + 1], '36' if stage == 'sampling' else '16')
            self.assertIn('--disable-pinned-memory', flags)
            self.assertIn('--disable-async-offload', flags)
        self.assertEqual(config, original)
        self.assertEqual(runner.recipe_hash(config), config['recipe_sha256'])

    def test_resume_profile_does_not_change_legacy_recipe_digest(self):
        config = config_fixture()
        legacy_keys = ('source_image_sha256', 'workflow_sha256', 'model_revision',
                       'models', 'parameters', 'seed', 'steps', 'sampler', 'scheduler',
                       'attention', 'process_flags', 'native_source_fingerprints',
                       'workspace_root')
        encoded = json.dumps({key: config[key] for key in legacy_keys},
                             sort_keys=True, separators=(',', ':')).encode()
        expected = hashlib.sha256(encoded).hexdigest()
        config['resume_memory_profile'] = {
            'sampling_reserve_vram': 36.0, 'conditioning_reserve_vram': 34.0,
        }
        self.assertEqual(runner.recipe_hash(config), expected)

    def test_default_retains_original_stage_flags(self):
        config = {'process_flags': runner.FLAGS.copy()}
        for stage in runner.STAGES:
            self.assertEqual(runner.stage_process_flags(config, stage), runner.FLAGS)

    def test_conditioning_profile_does_not_leak_into_other_stages(self):
        config = {'process_flags': runner.FLAGS.copy()}
        for stage in runner.STAGES:
            flags = runner.stage_process_flags(config, stage, 36, 34)
            expected = {'sampling': '36', 'conditioning': '34'}.get(stage, '16')
            self.assertEqual(flags[flags.index('--reserve-vram') + 1], expected)
        self.assertEqual(config['process_flags'], runner.FLAGS)

    def test_override_cannot_lower_reserve_or_use_invalid_bound(self):
        for value in (0, 15.999, 40.001, float('inf'), float('nan')):
            with self.subTest(value=value), self.assertRaises(argparse.ArgumentTypeError):
                runner.sampling_reserve(value)

    def test_incomplete_attempts_restore_their_respective_profiles(self):
        for status in ('running', 'failed', 'paused'):
            with self.subTest(status=status):
                config = config_fixture()
                config['stages'] = {
                    'conditioning': attempt_fixture('conditioning', 34, status),
                    'sampling': attempt_fixture('sampling', 36, status),
                }
                original = copy.deepcopy(config)
                self.assertEqual(runner.resolve_memory_profile(config), {
                    'sampling_reserve_vram': 36.0,
                    'conditioning_reserve_vram': 34.0,
                })
                self.assertEqual(config, original)

    def test_top_level_profile_survives_pause_after_only_keyframe(self):
        config = config_fixture()
        config['stages']['keyframe'] = {'status': 'complete'}
        config['resume_memory_profile'] = {
            'sampling_reserve_vram': 36.0, 'conditioning_reserve_vram': 34.0,
        }
        original = copy.deepcopy(config)
        self.assertEqual(runner.resolve_memory_profile(config), config['resume_memory_profile'])
        self.assertEqual(config, original)

    def test_explicit_cli_16_overrides_saved_and_legacy_36(self):
        config = config_fixture()
        config['resume_memory_profile'] = {
            'sampling_reserve_vram': 36.0, 'conditioning_reserve_vram': 36.0,
        }
        config['stages'] = {
            'conditioning': attempt_fixture('conditioning', 36),
            'sampling': attempt_fixture('sampling', 36),
        }
        self.assertEqual(runner.resolve_memory_profile(config, 16, 16), {
            'sampling_reserve_vram': 16.0, 'conditioning_reserve_vram': 16.0,
        })

    def test_cli_override_does_not_reset_other_stage(self):
        config = config_fixture()
        config['resume_memory_profile'] = {
            'sampling_reserve_vram': 36.0, 'conditioning_reserve_vram': 34.0,
        }
        self.assertEqual(runner.resolve_memory_profile(config, 32), {
            'sampling_reserve_vram': 32.0, 'conditioning_reserve_vram': 34.0,
        })

    def test_saved_profile_takes_precedence_over_old_attempt_command(self):
        config = config_fixture()
        config['resume_memory_profile'] = {
            'sampling_reserve_vram': 32.0, 'conditioning_reserve_vram': 30.0,
        }
        config['stages'] = {
            'conditioning': attempt_fixture('conditioning', 36),
            'sampling': attempt_fixture('sampling', 36),
        }
        self.assertEqual(runner.resolve_memory_profile(config), config['resume_memory_profile'])

    def test_saved_null_is_explicit_default_and_missing_key_uses_legacy(self):
        config = config_fixture()
        config['resume_memory_profile'] = {'sampling_reserve_vram': None}
        config['stages'] = {
            'conditioning': attempt_fixture('conditioning', 34),
            'sampling': attempt_fixture('sampling', 36),
        }
        self.assertEqual(runner.resolve_memory_profile(config), {
            'sampling_reserve_vram': None, 'conditioning_reserve_vram': 34.0,
        })

    def test_legacy_run_retains_none_and_default_16_flags(self):
        config = config_fixture()
        config['stages']['conditioning'] = {
            'status': 'complete', 'command': ['unused-python', 'worker', '--stage', 'conditioning'],
        }
        profile = runner.resolve_memory_profile(config)
        self.assertEqual(profile, {
            'sampling_reserve_vram': None, 'conditioning_reserve_vram': None,
        })
        for stage in runner.STAGES:
            self.assertEqual(runner.stage_process_flags(
                config, stage, profile['sampling_reserve_vram'],
                profile['conditioning_reserve_vram']), runner.FLAGS)

    def test_invalid_saved_profile_is_rejected(self):
        for key in ('sampling_reserve_vram', 'conditioning_reserve_vram'):
            for value in (0, 15.999, 40.001, float('inf'), float('nan'), 'not-a-number'):
                with self.subTest(key=key, value=value):
                    config = config_fixture()
                    config['resume_memory_profile'] = {key: value}
                    with self.assertRaises((argparse.ArgumentTypeError, ValueError)):
                        runner.resolve_memory_profile(config)

    def test_invalid_legacy_attempt_profile_is_rejected(self):
        for stage in ('sampling', 'conditioning'):
            for value in ('15', '41', 'nan', 'invalid'):
                with self.subTest(stage=stage, value=value):
                    config = config_fixture()
                    config['stages'][stage] = attempt_fixture(stage, value)
                    with self.assertRaises((argparse.ArgumentTypeError, ValueError)):
                        runner.resolve_memory_profile(config)

    def test_valid_conditioning_receipts_accept_default_and_opt_in(self):
        config = config_fixture()
        for reserve in (None, 16, 36):
            with self.subTest(reserve=reserve):
                flags = runner.stage_process_flags(config, 'conditioning', conditioning_reserve=reserve)
                runner.validate_conditioning_execution(conditioning_receipt(flags, reserve), flags, reserve)

    def test_identical_16_flags_cannot_confuse_cpu_and_cuda_construction(self):
        flags = runner.FLAGS.copy()
        for receipt_reserve, expected_reserve in ((None, 16), (16, None)):
            with self.subTest(receipt_reserve=receipt_reserve, expected_reserve=expected_reserve):
                with self.assertRaises(ValueError):
                    runner.validate_conditioning_execution(
                        conditioning_receipt(flags, receipt_reserve), flags, expected_reserve)

    def test_conditioning_receipt_rejects_each_execution_field_mismatch(self):
        flags = runner.stage_process_flags(config_fixture(), 'conditioning', conditioning_reserve=36)
        mutations = {
            'initial_device': 'cuda',
            'load_device': 'cpu',
            'offload_device': 'cuda',
            'native_partial_loading': False,
            'actual_process_flags': runner.FLAGS.copy(),
        }
        for key, value in mutations.items():
            with self.subTest(key=key):
                result = conditioning_receipt(flags, 36)
                result['conditioning_execution'][key] = value
                with self.assertRaises(ValueError):
                    runner.validate_conditioning_execution(result, flags, 36)

    def test_conditioning_receipt_rejects_missing_contract(self):
        for result in ({}, {'conditioning_execution': None}, {'conditioning_execution': {}}):
            with self.subTest(result=result), self.assertRaises(ValueError):
                runner.validate_conditioning_execution(result, runner.FLAGS.copy(), None)


if __name__ == '__main__':
    unittest.main()
