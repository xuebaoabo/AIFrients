"""Warmup contracts exercised without loading Torch, a model, or an audio device."""

from __future__ import annotations

import contextlib
import importlib.util
import io
from pathlib import Path
import sys
import threading
from types import ModuleType, SimpleNamespace
import unittest
from unittest.mock import Mock, patch


WORKER_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(WORKER_DIR))

from streaming_types import CodecStreamMetrics
from tts_config import GENERATION_ARGUMENTS, SEED
from tts_protocol import Frame, MessageType
from worker_main import Worker


def load_runtime_module():
    codec = ModuleType("pcm_streaming_pipeline")
    codec.StreamingCodecPipeline = Mock()
    parity = ModuleType("standalone_parity")
    parity.BENCHMARK_STREAMING_CODEC_PATH = "unused"
    parity.FastCodePredictorPatch = Mock()
    parity.FastTalkerPatch = Mock()
    numpy = ModuleType("numpy")
    numpy.random = Mock()
    spec = importlib.util.spec_from_file_location(
        "warmup_runtime_under_test", WORKER_DIR / "parity_runtime.py"
    )
    module = importlib.util.module_from_spec(spec)
    with patch.dict(sys.modules, {
        "pcm_streaming_pipeline": codec,
        "standalone_parity": parity,
        "numpy": numpy,
    }):
        spec.loader.exec_module(module)
    return module


RUNTIME_MODULE = load_runtime_module()


class RuntimeWarmupTests(unittest.TestCase):
    def make_runtime(self, kind="base_voice_clone", speakers=None):
        runtime = RUNTIME_MODULE.ParityRuntime.__new__(RUNTIME_MODULE.ParityRuntime)
        runtime._model_kind = kind
        runtime._supported_speaker_by_casefold = speakers or {}
        runtime.begin_speak = Mock()
        runtime.generate = Mock()
        return runtime

    def warm_up(self, runtime):
        with contextlib.redirect_stderr(io.StringIO()):
            runtime.warm_up()
        return runtime.generate.call_args

    def test_warmup_is_bounded_and_discards_pcm(self):
        runtime = self.make_runtime()
        call = self.warm_up(runtime)
        runtime.begin_speak.assert_called_once_with(SEED)
        self.assertEqual(call.kwargs, {"max_new_tokens": 41})
        options = call.args[1]
        self.assertEqual(options.seed, SEED)
        self.assertEqual(options.seed_mode, "fixed")
        self.assertEqual(options.codec_chunk_frames, 8)
        self.assertEqual(options.speaker, "")
        self.assertFalse(call.args[2].is_set())
        self.assertIsNone(call.args[3](b"discarded warmup PCM"))

    def test_custom_voice_prefers_canonical_serena(self):
        runtime = self.make_runtime(
            "custom_voice", {"vivian": "Vivian", "serena": "Serena"}
        )
        self.assertEqual(self.warm_up(runtime).args[1].speaker, "Serena")

    def test_custom_voice_falls_back_to_supported_speaker(self):
        runtime = self.make_runtime("custom_voice", {"vivian": "Vivian"})
        self.assertEqual(self.warm_up(runtime).args[1].speaker, "Vivian")

    def test_internal_limit_does_not_change_real_request_default(self):
        runtime = self.make_runtime()
        options = self.warm_up(runtime).args[1]
        del runtime.generate
        runtime._model = Mock()
        runtime._model._merge_generate_kwargs.side_effect = lambda **kwargs: kwargs
        runtime._prepare_generation_inputs = Mock(return_value={})
        runtime._reference_codes = None
        runtime._torch = Mock()
        runtime._root = Mock()
        runtime._root.generate.return_value = (
            [SimpleNamespace(ndim=2, shape=(1, 16))], None
        )
        runtime._talker_patch = Mock()
        runtime._talker_patch.capture_stream.side_effect = (
            lambda *args, **kwargs: contextlib.nullcontext()
        )
        pipeline = Mock()
        pipeline.finish.return_value = CodecStreamMetrics(0.1, 0.2, 0.08, 1, 1)
        stages = []
        args = ("synthetic input", options, threading.Event(), Mock(), stages.append)
        with patch.object(RUNTIME_MODULE, "StreamingCodecPipeline", return_value=pipeline):
            runtime.generate(*args, max_new_tokens=41)
            self.assertEqual(runtime._root.generate.call_args.kwargs["max_new_tokens"], 41)
            runtime.generate(*args)
        self.assertEqual(runtime._root.generate.call_args.kwargs["max_new_tokens"], 2048)
        self.assertEqual(GENERATION_ARGUMENTS["max_new_tokens"], 2048)
        self.assertTrue(any("segment metrics" in stage for stage in stages))

    def test_ready_is_sent_only_after_silent_warmup(self):
        events = []
        runtime = SimpleNamespace(
            stream_format=(24000, 1, "s16le"),
            warm_up=lambda: events.append("warmup"),
        )
        pipe = Mock()
        pipe.read_frame.return_value = Frame(MessageType.HELLO)
        pipe.send.side_effect = lambda frame: events.append(frame.message_type)
        module = SimpleNamespace(ParityRuntime=lambda: runtime)
        with patch.dict(sys.modules, {"parity_runtime": module}), contextlib.redirect_stderr(io.StringIO()):
            Worker(pipe).initialize()
        self.assertEqual(events, ["warmup", MessageType.READY])

    def test_failed_warmup_does_not_advertise_ready(self):
        runtime = SimpleNamespace(
            stream_format=(24000, 1, "s16le"),
            warm_up=Mock(side_effect=RuntimeError("synthetic warmup failure")),
        )
        pipe = Mock()
        pipe.read_frame.return_value = Frame(MessageType.HELLO)
        module = SimpleNamespace(ParityRuntime=lambda: runtime)
        with patch.dict(sys.modules, {"parity_runtime": module}), contextlib.redirect_stderr(io.StringIO()):
            with self.assertRaisesRegex(RuntimeError, "synthetic warmup failure"):
                Worker(pipe).initialize()
        pipe.send.assert_not_called()


if __name__ == "__main__":
    unittest.main()
