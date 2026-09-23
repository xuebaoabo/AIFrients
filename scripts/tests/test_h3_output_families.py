"""Self-contained CPU contracts for isolated realistic/cartoon H3 output families."""
import contextlib
import copy
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import types
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('family_runner', ROOT / 'scripts/h3-staged-runner.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


def workflow_fixture():
    def node(kind, **inputs): return {'class_type': kind, 'inputs': inputs}
    return {
        '1': node('LoadImage', image='first-frame.png'),
        '2': node('UNETLoader', unet_name=runner.MODEL_NAMES['diffusion_models'], weight_dtype='default'),
        '3': node('CLIPLoader', clip_name=runner.MODEL_NAMES['text_encoders'], type='minimax', device='default'),
        '4': node('VAELoader', vae_name=runner.MODEL_NAMES['video_vae']),
        '5': node('VAELoader', vae_name=runner.MODEL_NAMES['audio_vae']),
        '6': node('MiniMaxH3ImageToVideo', clip=['3', 0], vae=['4', 0], prompt='CPU fixture',
                  width=1024, height=576, length=73, first_frame=['1', 0]),
        '7': node('BasicGuider', model=['16', 0], conditioning=['6', 0]),
        '8': node('KSamplerSelect', sampler_name='euler'),
        '9': node('BasicScheduler', model=['16', 0], scheduler='simple', steps=8, denoise=1.0),
        '10': node('RandomNoise', noise_seed=42),
        '11': node('SamplerCustomAdvanced', noise=['10', 0], guider=['7', 0], sampler=['8', 0],
                   sigmas=['9', 0], latent_image=['6', 1]),
        '12': node('VAEDecode', samples=['11', 0], vae=['4', 0]),
        '13': node('VAEDecodeAudio', samples=['11', 0], vae=['5', 0]),
        '14': node('CreateVideo', images=['12', 0], audio=['13', 0], fps=24.0, bit_depth=8),
        '15': node('SaveVideo', **{'video': ['14', 0], 'format': 'mp4', 'codec': 'h264',
                                 'codec.encoding.crf': 18.0}),
        '16': node('ModelAttentionBackend', model=['2', 0], attention='pytorch attention'),
    }


def recipe_fixture():
    graph = workflow_fixture()
    return {
        'source_image_sha256': 'image-fixture', 'workflow_sha256': 'workflow-fixture',
        'model_revision': 'revision-fixture', 'models': [], 'parameters': graph['6']['inputs'],
        'seed': 42, 'steps': 8, 'sampler': 'euler', 'scheduler': 'simple',
        'attention': 'pytorch attention', 'process_flags': runner.FLAGS.copy(),
        'native_source_fingerprints': [], 'workspace_root': 'workspace-fixture', 'stages': {},
    }


def legacy_digest(config):
    keys = ('source_image_sha256', 'workflow_sha256', 'model_revision', 'models', 'parameters',
            'seed', 'steps', 'sampler', 'scheduler', 'attention', 'process_flags',
            'native_source_fingerprints', 'workspace_root')
    value = {key: config[key] for key in keys}
    if config.get('sampling_lora') is not None: value['sampling_lora'] = config['sampling_lora']
    if 'last_image_sha256' in config:
        value.update(last_image_sha256=config['last_image_sha256'],
                     reference_binding_version=config['reference_binding_version'])
    return hashlib.sha256(json.dumps(value, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


class OutputFamilyTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='h3-family-cpu-')
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name).resolve()
        self.families = {family: self.root / family for family in ('realistic', 'cartoon')}
        self.patches = contextlib.ExitStack()
        self.addCleanup(self.patches.close)
        self.patches.enter_context(mock.patch.object(runner, 'ROOT', self.root))
        self.patches.enter_context(mock.patch.dict(runner.FAMILY_ROOTS, self.families, clear=True))

    def candidate(self, family, metadata=None):
        directory = self.families[family] / 'candidate_v1'
        directory.mkdir(parents=True, exist_ok=True)
        (directory / 'first-frame.png').write_bytes(b'fixture-image')
        runner.write(directory / 'workflow-reference.api.json', workflow_fixture())
        config = recipe_fixture()
        config.update(source_image_sha256=runner.sha(directory / 'first-frame.png'),
                      workflow_sha256=runner.sha(directory / 'workflow-reference.api.json'))
        if metadata: config.update(metadata)
        config['recipe_sha256'] = runner.recipe_hash(config)
        return directory, config

    def test_only_two_family_roots_are_supported(self):
        for family in self.families:
            self.assertEqual(runner.output_root(family), self.families[family])
        for value in ('', 'anime', '../cartoon', 'Realistic', None, [], 1):
            with self.subTest(value=value), self.assertRaises(ValueError): runner.output_root(value)

    def test_candidate_paths_are_resolved_and_confined_to_family_children(self):
        for family, base in self.families.items():
            self.assertEqual(runner.candidate_directory(base / 'nested' / '..' / 'run'), base / 'run')
            for rejected in (base, base / '..', base / '..' / 'other' / 'run'):
                with self.subTest(path=rejected), self.assertRaises(ValueError):
                    runner.candidate_directory(rejected)
        with self.assertRaises(ValueError): runner.candidate_directory(self.root / 'realistic_sibling' / 'run')

    def test_resolved_symlink_escape_is_rejected(self):
        base = self.families['cartoon']; base.mkdir()
        outside = self.root / 'outside'; outside.mkdir()
        try: (base / 'redirect').symlink_to(outside, target_is_directory=True)
        except OSError as error: self.skipTest('Directory symlinks unavailable: ' + str(error))
        with self.assertRaises(ValueError): runner.candidate_directory(base / 'redirect' / 'run')

    def test_legacy_first_and_endpoint_recipe_digests_are_unchanged(self):
        for endpoint in (False, True):
            value = recipe_fixture()
            if endpoint:
                value.update(last_image_sha256='last-fixture', reference_binding_version=1,
                             sampling_lora={'lora_name': 'fixture', 'strength_model': 1.0})
            self.assertEqual(runner.recipe_hash(value), legacy_digest(value))

    def test_family_and_scene_are_individually_bound_to_recipe_hash(self):
        value = recipe_fixture(); original = runner.recipe_hash(value)
        value.update(output_family='cartoon', scene_id='cartoon_xiaomian_sofa_v1')
        bound = runner.recipe_hash(value)
        self.assertNotEqual(original, bound)
        for key, change in (('output_family', 'realistic'), ('scene_id', 'another_scene')):
            changed = copy.deepcopy(value); changed[key] = change
            self.assertNotEqual(bound, runner.recipe_hash(changed))

    def test_legacy_realistic_config_still_verifies(self):
        directory, config = self.candidate('realistic')
        runner.verify_run(directory, config)

    def test_valid_cartoon_config_verifies_without_model_files(self):
        directory, config = self.candidate('cartoon', {
            'output_family': 'cartoon', 'scene_id': 'cartoon_xiaomian_sofa_v1'})
        runner.verify_run(directory, config)

    def test_old_realistic_config_cannot_be_copied_into_cartoon_family(self):
        directory, config = self.candidate('cartoon')
        with self.assertRaisesRegex(ValueError, 'recipe output family'): runner.verify_run(directory, config)

    def test_wrong_family_scene_and_partial_metadata_rejected_before_reading_inputs(self):
        bad_values = [
            ('cartoon', {'output_family': 'realistic', 'scene_id': 'realistic_xiaomian_sofa_v3'}),
            ('realistic', {'output_family': 'cartoon', 'scene_id': 'cartoon_xiaomian_sofa_v1'}),
            ('cartoon', {'output_family': 'cartoon', 'scene_id': 'realistic_xiaomian_sofa_v3'}),
            ('cartoon', {'output_family': 'cartoon', 'scene_id': None}),
            ('cartoon', {'output_family': 'cartoon'}),
            ('cartoon', {'scene_id': 'cartoon_xiaomian_sofa_v1'}),
            ('realistic', {'output_family': 'realistic', 'scene_id': None}),
            ('realistic', {'output_family': 'other', 'scene_id': 'other'}),
        ]
        with mock.patch.object(runner, 'read', side_effect=AssertionError('Input reads must not occur')):
            for family, config in bad_values:
                with self.subTest(config=config, family=family), self.assertRaises(ValueError):
                    runner.verify_run(self.families[family] / 'missing', config)

    def test_scene_mutation_cannot_reuse_a_prior_recipe(self):
        directory, config = self.candidate('realistic')
        config.update(output_family='realistic', scene_id='realistic_xiaomian_sofa_v3')
        with self.assertRaisesRegex(ValueError, 'recipe fingerprint'): runner.verify_run(directory, config)

    def prepare(self, family=None, scene=None):
        image = self.root / 'mother.png'; image.write_bytes(b'fixture-image')
        workflow = self.root / 'workflow.json'; runner.write(workflow, workflow_fixture())
        completion = self.root / 'docs/comfyui-desktop-life/reference-v2/model-download-completion.json'
        completion.parent.mkdir(parents=True, exist_ok=True)
        runner.write(completion, {'status': 'all_five_verified_and_discoverable', 'revision': 'fixture', 'files': []})
        args = types.SimpleNamespace(name='prepared_v1', workflow=workflow, image=image, last_image=None)
        if family is not None: args.output_family = family
        if scene is not None: args.scene_id = scene
        original_sha = runner.sha
        fake_comfy = self.root / 'unused-comfy'
        def sha_fixture(path):
            return 'unused-native-fixture' if Path(path).is_relative_to(fake_comfy) else original_sha(path)
        with mock.patch.object(runner, 'COMFY', fake_comfy), mock.patch.object(runner, 'sha', side_effect=sha_fixture), contextlib.redirect_stdout(io.StringIO()):
            runner.prepare(args)
        return runner.read(self.families[family or 'realistic'] / args.name / 'run.json')

    def test_old_prepare_namespace_preserves_recipe_without_new_fields(self):
        value = self.prepare()
        self.assertNotIn('output_family', value); self.assertNotIn('scene_id', value)
        self.assertEqual(value['recipe_sha256'], legacy_digest(value))

    def test_cartoon_prepare_writes_only_cartoon_and_binds_scene(self):
        value = self.prepare('cartoon', 'cartoon_xiaomian_sofa_v1')
        self.assertEqual(value['output_family'], 'cartoon')
        self.assertEqual(value['scene_id'], 'cartoon_xiaomian_sofa_v1')
        self.assertFalse((self.families['realistic'] / 'prepared_v1').exists())
        self.assertEqual(value['recipe_sha256'], runner.recipe_hash(value))

    def test_prepare_rejects_cartoon_missing_scene_before_creating_output(self):
        for scene in (None, '', 'realistic_xiaomian_sofa_v3', 'cartoon_xiaomian_sofa_v2'):
            with self.subTest(scene=scene), self.assertRaises(ValueError): self.prepare('cartoon', scene)
        self.assertFalse(self.families['cartoon'].exists())

    def test_both_family_workers_block_the_same_controller_lock(self):
        (self.root / 'build').mkdir()
        directory, config = self.candidate('cartoon', {
            'output_family': 'cartoon', 'scene_id': 'cartoon_xiaomian_sofa_v1'})
        config['run_id'] = 'fixture-run'; runner.write(directory / 'run.json', config)
        import psutil
        for family in self.families:
            command = ['python', 'worker', '--directory', str(self.families[family] / 'active'),
                       '--expected-runner-sha', 'fixture-sha']
            worker = types.SimpleNamespace(info={'cmdline': command})
            with mock.patch.object(psutil, 'process_iter', return_value=[worker]), mock.patch.object(runner, 'run_stages') as stages:
                with self.subTest(family=family), self.assertRaisesRegex(RuntimeError, 'orphaned stage'):
                    runner.run(types.SimpleNamespace(directory=directory))
                stages.assert_not_called()
        self.assertTrue((self.root / 'build/h3-staged-runner.lck').is_file())
        self.assertFalse((self.root / 'build/h3-staged-runner.lock.json').exists())

    def test_run_and_worker_reject_wrong_family_before_gpu_or_stage_output(self):
        directory, config = self.candidate('cartoon')
        runner.write(directory / 'run.json', config)
        with mock.patch.object(runner, 'bootstrap', side_effect=AssertionError('GPU must not start')):
            with self.assertRaises(ValueError): runner.run(types.SimpleNamespace(directory=directory))
            with self.assertRaises(ValueError): runner.worker(types.SimpleNamespace(directory=directory, stage='sampling'))
        self.assertFalse((directory / 'stages').exists())

    def test_prepare_cli_exposes_family_options_without_running_models(self):
        result = subprocess.run([sys.executable, '-B', str(ROOT / 'scripts/h3-staged-runner.py'),
                                 'prepare', '--help'], capture_output=True, text=True, check=True)
        self.assertIn('--output-family {realistic,cartoon}', result.stdout)
        self.assertIn('--scene-id', result.stdout)


if __name__ == '__main__':
    unittest.main()
