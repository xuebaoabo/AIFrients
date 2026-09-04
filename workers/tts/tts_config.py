"""Frozen Qwen3-TTS parity configuration for AIFriendsNext."""

from __future__ import annotations

import os
from pathlib import Path


INSTALL_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_MODEL_DIR = (
    INSTALL_ROOT / "runtime" / "tts" / "models" / "Qwen3-TTS-12Hz-1.7B-Base"
)
DEFAULT_BENCHMARK_DIR = INSTALL_ROOT / "runtime" / "tts" / "benchmark"
DEFAULT_VOICE_WAV = (
    INSTALL_ROOT / "runtime" / "tts" / "voices" / "xiaomian" / "clone_2.wav"
)

MODEL_DIR = Path(
    os.environ.get("AI_FRIENDS_TTS_MODEL_DIR", str(DEFAULT_MODEL_DIR))
).expanduser().resolve()
BENCHMARK_DIR = Path(
    os.environ.get(
        "AI_FRIENDS_TTS_BENCHMARK_DIR",
        os.environ.get("AIFRIENDS_TTS_BENCHMARK_DIR", str(DEFAULT_BENCHMARK_DIR)),
    )
).expanduser().resolve()
VOICE_WAV = Path(
    os.environ.get(
        "AI_FRIENDS_TTS_VOICE_WAV",
        os.environ.get("AIFRIENDS_TTS_REF_AUDIO", str(DEFAULT_VOICE_WAV)),
    )
).expanduser().resolve()

REF_TEXT = (
    "Okay. Yeah. I resent you. I love you. I respect you. "
    "But you know what? You blew it! And thanks to you."
)


def configure_runtime_paths(
    model_dir: str,
    benchmark_dir: str,
    voice_wav: str | None,
    reference_text: str | None,
) -> None:
    """Apply explicit native startup options before parity_runtime is imported."""
    global MODEL_DIR, BENCHMARK_DIR, VOICE_WAV, REF_TEXT
    MODEL_DIR = Path(model_dir).expanduser().resolve()
    BENCHMARK_DIR = Path(benchmark_dir).expanduser().resolve()
    VOICE_WAV = Path(voice_wav).expanduser().resolve() if voice_wav else None
    REF_TEXT = reference_text or ""


LANGUAGE = "Chinese"
DEVICE = "cuda:0"
SEED = 1234
SAMPLE_RATE = 24000
CHANNELS = 1
SAMPLE_FORMAT = "s16le"

GENERATION_ARGUMENTS = {
    "max_new_tokens": 2048,
    "do_sample": True,
    "top_k": 50,
    "top_p": 1.0,
    "temperature": 0.9,
    "repetition_penalty": 1.05,
    "subtalker_dosample": True,
    "subtalker_top_k": 50,
    "subtalker_top_p": 1.0,
    "subtalker_temperature": 0.9,
}
