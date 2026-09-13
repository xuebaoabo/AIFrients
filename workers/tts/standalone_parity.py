"""Load the verified external Qwen3-TTS algorithms without copying them."""

from __future__ import annotations

import importlib.util
import sys
from types import ModuleType

from production_fast_predictor import UnpaddedFastCodePredictorPatch
from production_fast_talker import RuntimeSamplingFastTalkerPatch
from tts_config import BENCHMARK_DIR


def _load_module(name: str, filename: str) -> ModuleType:
    path = BENCHMARK_DIR / filename
    if not path.is_file():
        raise FileNotFoundError(f"TTS parity module does not exist: {path}")
    spec = importlib.util.spec_from_file_location(name, path)
    if spec is None or spec.loader is None:
        raise ImportError(f"Cannot load TTS parity module: {path}")
    module = importlib.util.module_from_spec(spec)
    sys.modules[name] = module
    spec.loader.exec_module(module)
    return module


_fast_code_predictor = _load_module(
    "aifriends_next_fast_code_predictor", "fast_code_predictor.py"
)
_fast_talker = _load_module("aifriends_next_fast_talker", "fast_talker.py")
_streaming_codec = _load_module(
    "aifriends_next_streaming_codec", "streaming_codec.py"
)

class FastCodePredictorPatch(UnpaddedFastCodePredictorPatch):
    """Production adapter around the externally verified Fast Predictor."""

    def __init__(self, predictor: object, num_code_groups: int) -> None:
        super().__init__(
            predictor,
            num_code_groups=num_code_groups,
            verified_patch_type=_fast_code_predictor.FastCodePredictorPatch,
        )


class FastTalkerPatch(RuntimeSamplingFastTalkerPatch):
    """Production adapter around the externally verified Fast Talker."""

    def __init__(self, talker: object) -> None:
        super().__init__(talker, _fast_talker.FastTalkerPatch)


CodecPlaybackPipeline = _streaming_codec.CodecPlaybackPipeline
BENCHMARK_STREAMING_CODEC_PATH = _streaming_codec.__file__

__all__ = [
    "FastCodePredictorPatch",
    "FastTalkerPatch",
    "CodecPlaybackPipeline",
    "BENCHMARK_STREAMING_CODEC_PATH",
]
