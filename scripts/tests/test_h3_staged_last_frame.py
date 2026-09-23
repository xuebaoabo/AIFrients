"""CPU-only checks for optional endpoint references; never import Comfy or torch."""
import copy
import importlib.util
import json
from pathlib import Path
import tempfile
import types
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('h3_staged_runner', ROOT / 'scripts/h3-staged-runner.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)
GOLDEN = ROOT / 'output/character-resources/desktop_life_pilot_v1/realistic/sofaclose_h3_greet_1024_turbo8_v1'


def graph(endpoint=False):
    result = runner.read(GOLDEN / 'workflow-reference.api.json')
    if endpoint:
        result['18'] = {'class_type': 'LoadImage', 'inputs': {'image': 'last-frame.png'}}
        result['6']['inputs']['last_frame'] = ['18', 0]
    return result


def config(endpoint=False):
    result = runner.read(GOLDEN / 'run.json')
    result['parameters'] = graph(endpoint)['6']['inputs']
    result['stages'] = {}
    if endpoint:
        result.update(source_last_image='reference.png', last_image_sha256='e' * 64, reference_binding_version=1)
    result['recipe_sha256'] = runner.recipe_hash(result)
    return result


class OptionalLastFrameTests(unittest.TestCase):
    def test_completed_first_only_recipe_is_unchanged(self):
        saved = runner.read(GOLDEN / 'run.json')
        self.assertEqual(saved['recipe_sha256'], runner.recipe_hash(saved))
        self.assertIsNone(runner.reference_binding(saved))
        for stage in saved['stages'].values():
            runner.verify_stage_binding(saved, stage)

    def test_first_only_and_endpoint_graphs_are_valid(self):
        runner.validate_graph(graph())
        runner.validate_graph(graph(True))

    def test_endpoint_requires_exact_wiring(self):
        for change in ('orphan_node', 'missing_node', 'wrong_link', 'wrong_output', 'extra_node', 'extra_input'):
            with self.subTest(change=change):
                value = graph(True)
                if change == 'orphan_node': del value['6']['inputs']['last_frame']
                if change == 'missing_node': del value['18']
                if change == 'wrong_link': value['6']['inputs']['last_frame'] = ['1', 0]
                if change == 'wrong_output': value['6']['inputs']['last_frame'] = ['18', 1]
                if change == 'extra_node': value['19'] = copy.deepcopy(value['18'])
                if change == 'extra_input': value['18']['inputs']['unknown'] = True
                with self.assertRaises(ValueError): runner.validate_graph(value)

    def test_endpoint_hash_and_contract_change_recipe(self):
        first = config()
        endpoint = config(True)
        self.assertNotEqual(runner.recipe_hash(first), runner.recipe_hash(endpoint))
        changed = copy.deepcopy(endpoint)
        changed['last_image_sha256'] = 'f' * 64
        self.assertNotEqual(runner.recipe_hash(endpoint), runner.recipe_hash(changed))
        changed = copy.deepcopy(endpoint)
        changed['reference_binding_version'] = 2
        self.assertNotEqual(runner.recipe_hash(endpoint), runner.recipe_hash(changed))
        with self.assertRaises(ValueError): runner.reference_binding(changed)

    def test_native_first_then_last_indices_and_resize(self):
        binding = runner.reference_binding(config(True))
        self.assertEqual(binding['canvas'], [1024, 576])
        self.assertEqual(binding['frame_count'], 107)
        self.assertEqual([x['resolved_frame_index'] for x in binding['images']], [0, 106])
        self.assertEqual([x['resize'] for x in binding['images']], ['disabled', 'center'])
        self.assertEqual([x['file'] for x in binding['images']], ['first-frame.png', 'last-frame.png'])

    def test_same_image_can_anchor_both_ends(self):
        value = config(True)
        value['last_image_sha256'] = value['source_image_sha256']
        binding = runner.reference_binding(value)
        self.assertEqual(binding['images'][0]['sha256'], binding['images'][1]['sha256'])
        self.assertNotEqual(binding['images'][0]['resolved_frame_index'], binding['images'][1]['resolved_frame_index'])

    def test_cache_manifest_rejects_missing_stale_or_swapped_binding(self):
        value = config(True)
        binding = runner.reference_binding(value)
        runner.verify_stage_binding(value, {'reference_binding': binding})
        for bad in (None, {}, {**binding, 'frame_count': 124}, {**binding, 'images': list(reversed(binding['images']))}):
            with self.subTest(binding=bad):
                with self.assertRaises(ValueError): runner.verify_stage_binding(value, {'reference_binding': bad})

    def test_old_clip_cache_is_not_accepted_for_endpoint_recipe(self):
        condition = [['fake_hidden_states', {'minimax_token_tags': 'fake_tags'}]]
        self.assertIs(runner.conditioning_payload(config(), condition), condition)
        endpoint = config(True)
        with self.assertRaises(ValueError): runner.conditioning_payload(endpoint, condition)
        wrapped = {'conditioning': condition, 'reference_binding': runner.reference_binding(endpoint)}
        self.assertIs(runner.conditioning_payload(endpoint, wrapped), condition)
        with self.assertRaises(ValueError): runner.conditioning_payload(config(), wrapped)
        wrapped['reference_binding']['images'][1]['sha256'] = 'a' * 64
        with self.assertRaises(ValueError): runner.conditioning_payload(endpoint, wrapped)

    def test_vae_latents_have_exact_shapes_and_order(self):
        first = types.SimpleNamespace(shape=(1, 24, 1, 36, 64))
        last = types.SimpleNamespace(shape=(1, 24, 1, 36, 64))
        value = config(True)
        payload = {'keyframe': first, 'last_keyframe': last, 'frame_count': 107,
                   'reference_binding': runner.reference_binding(value)}
        conditions = runner.keyframe_conditions(value, payload)
        self.assertEqual([v['resolved_frame_index'] for v in conditions], [0, 106])
        self.assertIs(conditions[0]['latent'], first)
        self.assertIs(conditions[1]['latent'], last)
        with self.assertRaises(ValueError): runner.keyframe_conditions(config(), payload)
        for change in ('missing_last', 'missing_binding', 'bad_count', 'bad_shape'):
            with self.subTest(change=change):
                bad = copy.deepcopy(payload)
                if change == 'missing_last': del bad['last_keyframe']
                if change == 'missing_binding': del bad['reference_binding']
                if change == 'bad_count': bad['frame_count'] = 124
                if change == 'bad_shape': bad['last_keyframe'].shape = (1, 24, 2, 36, 64)
                with self.assertRaises(ValueError): runner.keyframe_conditions(value, bad)
        self.assertEqual(len(runner.keyframe_conditions(config(), {'keyframe': first, 'frame_count': 107})), 1)

    def test_manifest_verifies_endpoint_bytes_before_model_work(self):
        with tempfile.TemporaryDirectory(prefix='h3-last-frame-contract-', dir=ROOT / 'build') as name:
            directory = Path(name).resolve()
            self.assertTrue(directory.is_relative_to(ROOT))
            (directory / 'first-frame.png').write_bytes(b'first-image-test-bytes')
            (directory / 'last-frame.png').write_bytes(b'last-image-test-bytes')
            workflow = graph(True)
            runner.write(directory / 'workflow-reference.api.json', workflow)
            value = config(True)
            value.update(source_image_sha256=runner.sha(directory / 'first-frame.png'),
                         last_image_sha256=runner.sha(directory / 'last-frame.png'),
                         workflow_sha256=runner.sha(directory / 'workflow-reference.api.json'),
                         models=[], native_source_fingerprints=[])
            value['recipe_sha256'] = runner.recipe_hash(value)
            with mock.patch.dict(runner.FAMILY_ROOTS, {'realistic': directory.parent}):
                runner.verify_run(directory, value)
                bad = copy.deepcopy(value)
                del bad['last_image_sha256']
                with self.assertRaises(ValueError): runner.verify_run(directory, bad)
                (directory / 'last-frame.png').write_bytes(b'replaced-last-image')
                with self.assertRaisesRegex(ValueError, 'Last-frame input bytes changed'):
                    runner.verify_run(directory, value)

    def test_prepare_copies_and_binds_same_image_without_gpu(self):
        with tempfile.TemporaryDirectory(prefix='h3-last-frame-prepare-', dir=ROOT / 'build') as name:
            directory = Path(name).resolve()
            self.assertTrue(directory.is_relative_to(ROOT))
            image = directory / 'mother.png'
            image.write_bytes(b'same-source-image-test-bytes')
            workflow = directory / 'workflow.json'
            runner.write(workflow, graph(True))
            args = types.SimpleNamespace(name='same_endpoint', workflow=workflow, image=image, last_image=image)
            with mock.patch.dict(runner.FAMILY_ROOTS, {'realistic': directory}):
                runner.prepare(args)
            prepared = directory / 'same_endpoint'
            value = runner.read(prepared / 'run.json')
            self.assertEqual(value['source_image_sha256'], value['last_image_sha256'])
            self.assertEqual((prepared / 'first-frame.png').read_bytes(), image.read_bytes())
            self.assertEqual((prepared / 'last-frame.png').read_bytes(), image.read_bytes())
            self.assertEqual(runner.recipe_hash(value), value['recipe_sha256'])
            with mock.patch.dict(runner.FAMILY_ROOTS, {'realistic': directory}):
                runner.verify_run(prepared, value)
            # Reuse must fail without touching a prepared candidate.
            with mock.patch.dict(runner.FAMILY_ROOTS, {'realistic': directory}):
                with self.assertRaisesRegex(ValueError, 'Run already exists'):
                    runner.prepare(args)

    def test_prepare_rejects_missing_endpoint_argument_before_creating_candidate(self):
        with tempfile.TemporaryDirectory(prefix='h3-last-frame-missing-', dir=ROOT / 'build') as name:
            directory = Path(name).resolve()
            self.assertTrue(directory.is_relative_to(ROOT))
            image = directory / 'mother.png'
            image.write_bytes(b'image-test-bytes')
            workflow = directory / 'workflow.json'
            runner.write(workflow, graph(True))
            args = types.SimpleNamespace(name='missing_endpoint', workflow=workflow, image=image, last_image=None)
            with mock.patch.dict(runner.FAMILY_ROOTS, {'realistic': directory}):
                with self.assertRaisesRegex(ValueError, 'supplied together'):
                    runner.prepare(args)
            self.assertFalse((directory / 'missing_endpoint').exists())

    def test_stage_data_rejects_old_cache_before_tensor_load(self):
        value = config(True)
        value['stages']['conditioning'] = {'status': 'complete', 'recipe_sha256': value['recipe_sha256']}
        with mock.patch.object(runner, 'load_tree', side_effect=AssertionError('Tensor load should not occur')):
            with self.assertRaisesRegex(ValueError, 'Stage reference images'):
                runner.stage_data(GOLDEN, value, 'conditioning', None)

    def test_no_torch_or_comfy_imported(self):
        import sys
        self.assertNotIn('torch', sys.modules)
        self.assertNotIn('comfy', sys.modules)

    def test_contract_matches_installed_native_execute_without_importing_gpu(self):
        # Execute only the installed node's small Python conditioning function
        # with tiny fake CLIP/VAE objects; no native library or model is loaded.
        import ast
        source = ast.parse((runner.COMFY / 'comfy_extras/nodes_minimax_h3.py').read_text(encoding='utf-8'))
        cls = next(node for node in source.body if isinstance(node, ast.ClassDef) and node.name == 'MiniMaxH3ImageToVideo')
        execute = copy.deepcopy(next(node for node in cls.body if isinstance(node, ast.FunctionDef) and node.name == 'execute'))
        execute.decorator_list = []
        execute.returns = None
        recorded = {}
        def tokenize(prompt, images):
            recorded['images'] = images
            return prompt
        def set_values(cond, values):
            recorded['values'] = values
            return cond
        fake_clip = types.SimpleNamespace(tokenize=tokenize, encode_from_tokens_scheduled=lambda tokens: [[tokens, {}]])
        fake_vae = types.SimpleNamespace(encode=lambda image: types.SimpleNamespace(shape=(1, 24, 1, 36, 64), image=image))
        namespace = {'_empty_av_latent': lambda w, h, n: ({'samples': 'unused'}, n),
                     '_resize': lambda image, w, h, crop: (image[0], w, h, crop),
                     'node_helpers': types.SimpleNamespace(conditioning_set_values=set_values),
                     'io': types.SimpleNamespace(NodeOutput=lambda *args: args)}
        exec(compile(ast.fix_missing_locations(ast.Module(body=[execute], type_ignores=[])), '<installed-native-execute-cpu-contract>', 'exec'), namespace)
        namespace['execute'](None, fake_clip, fake_vae, 'prompt', 1024, 576, 107, ['first'], ['last'])
        self.assertEqual(recorded['images'], [('first', 1024, 576, 'disabled'), ('last', 1024, 576, 'center')])
        native = recorded['values']['minimax_keyframes']
        value = config(True)
        payload = {'keyframe': native[0]['latent'], 'last_keyframe': native[1]['latent'], 'frame_count': 107,
                   'reference_binding': runner.reference_binding(value)}
        staged = runner.keyframe_conditions(value, payload)
        self.assertEqual(staged, native)
        self.assertEqual(recorded['values']['minimax_frame_count'], 107)


if __name__ == '__main__':
    unittest.main()
