"""Minimal production wrapper around the verified external parity algorithms."""

from __future__ import annotations

import random
import json
import sys
import threading
import time
from typing import Callable

import numpy as np
import pcm_streaming_pipeline
from pcm_streaming_pipeline import StreamingCodecPipeline
from standalone_parity import (
    BENCHMARK_STREAMING_CODEC_PATH,
    FastCodePredictorPatch,
    FastTalkerPatch,
)
from streaming_types import GenerationCancelled
from tts_protocol import GenerationOptions
from tts_config import (
    CHANNELS,
    DEVICE,
    GENERATION_ARGUMENTS,
    MODEL_DIR,
    REF_TEXT,
    SAMPLE_FORMAT,
    SAMPLE_RATE,
    SEED,
    VOICE_WAV,
)


class ParityRuntime:
    """One resident model and one sequential Speak generation at a time."""

    def __init__(self) -> None:
        print(
            "Production streaming wrapper loaded from: "
            f"{pcm_streaming_pipeline.__file__}",
            file=sys.stderr,
            flush=True,
        )
        print(
            "Benchmark streaming codec loaded from: "
            f"{BENCHMARK_STREAMING_CODEC_PATH}",
            file=sys.stderr,
            flush=True,
        )
        if not MODEL_DIR.is_dir():
            raise FileNotFoundError(f"TTS model directory does not exist: {MODEL_DIR}")
        # Frozen qwen_tts has nested processor/feature-extractor calls that do
        # not forward trust_remote_code. Reject dynamic-code maps before any
        # loader sees them, including JSON-escaped keys. Never import this folder.
        for relative_path in (
            "config.json", "tokenizer_config.json", "preprocessor_config.json",
            "processor_config.json", "speech_tokenizer/config.json",
            "speech_tokenizer/preprocessor_config.json",
            "speech_tokenizer/processor_config.json",
            "speech_tokenizer/tokenizer_config.json",
        ):
            metadata_path = MODEL_DIR / relative_path
            if not metadata_path.is_file():
                continue
            if metadata_path.stat().st_size > 4 * 1024 * 1024:
                raise ValueError(f"Model loader metadata is too large: {metadata_path}")
            with metadata_path.open("r", encoding="utf-8") as metadata_file:
                metadata = json.load(metadata_file)
            pending = [metadata]
            while pending:
                value = pending.pop()
                if isinstance(value, dict):
                    if "auto_map" in value:
                        raise ValueError(f"Remote/custom model code is not allowed: {metadata_path}")
                    pending.extend(value.values())
                elif isinstance(value, list):
                    pending.extend(value)
        import torch
        from qwen_tts import Qwen3TTSModel

        self._torch = torch
        self._model = Qwen3TTSModel.from_pretrained(
            str(MODEL_DIR),
            device_map=DEVICE,
            dtype=torch.bfloat16,
            attn_implementation="sdpa",
            local_files_only=True,
            trust_remote_code=False,
            use_safetensors=True,
        )
        self._model.model.eval()
        self._root = self._model.model
        self._voice_prompt = None
        self._ref_ids = None
        self._reference_codes = None
        self._supported_speaker_by_casefold: dict[str, str] = {}
        if self._root.tts_model_type == "base":
            self._model_kind = "base_voice_clone"
            if VOICE_WAV is None or not VOICE_WAV.is_file():
                raise FileNotFoundError(
                    f"TTS voice prompt does not exist: {VOICE_WAV}"
                )
            prompt_items = self._model.create_voice_clone_prompt(
                ref_audio=str(VOICE_WAV),
                ref_text=REF_TEXT,
                x_vector_only_mode=False,
            )
            if len(prompt_items) != 1 or prompt_items[0].ref_code is None:
                raise RuntimeError(
                    "The voice prompt did not provide one reference-code item."
                )
            self._voice_prompt = self._model._prompt_items_to_voice_clone_prompt(
                prompt_items
            )
            self._ref_ids = [
                self._model._tokenize_texts(
                    [self._model._build_ref_text(REF_TEXT)]
                )[0]
            ]
            self._reference_codes = prompt_items[0].ref_code
        elif self._root.tts_model_type == "custom_voice":
            self._model_kind = "custom_voice"
            supported_speakers = self._root.get_supported_speakers()
            if supported_speakers is None:
                raise RuntimeError(
                    "The CustomVoice model does not expose supported speakers."
                )
            self._supported_speaker_by_casefold = {
                str(speaker).casefold(): str(speaker)
                for speaker in supported_speakers
            }
            if not self._supported_speaker_by_casefold:
                raise RuntimeError(
                    "The CustomVoice model exposes an empty supported-speaker list."
                )
        else:
            raise RuntimeError(
                f"Unsupported Qwen3-TTS model type: {self._root.tts_model_type}"
            )

        self._predictor_patch = FastCodePredictorPatch(
            self._root.talker.code_predictor,
            num_code_groups=self._root.talker.config.num_code_groups,
        )
        self._predictor_patch.enable()
        self._talker_patch = FastTalkerPatch(self._root.talker)
        self._talker_patch.enable()

        actual_sample_rate = int(self._root.speech_tokenizer.get_output_sample_rate())
        if actual_sample_rate != SAMPLE_RATE:
            raise RuntimeError(
                f"Unexpected codec sample rate {actual_sample_rate}; expected {SAMPLE_RATE}."
            )
        output_layer = self._root.speech_tokenizer.model.decoder.decoder[-1]
        actual_channels = int(output_layer.conv.out_channels)
        if actual_channels != CHANNELS:
            raise RuntimeError(
                f"Unexpected codec channel count {actual_channels}; expected {CHANNELS}."
            )

    @property
    def stream_format(self) -> tuple[int, int, str]:
        return SAMPLE_RATE, CHANNELS, SAMPLE_FORMAT

    @property
    def model_kind(self) -> str:
        return self._model_kind

    @property
    def model_dir(self) -> str:
        return str(MODEL_DIR)

    def generation_log_detail(self, generation_options: GenerationOptions) -> str:
        common = f"model_kind={self._model_kind} model_dir={MODEL_DIR}"
        if self._model_kind == "base_voice_clone":
            return f"{common} voice_profile=xiaomian"
        self._canonicalize_custom_voice_speaker(generation_options.speaker)
        return (
            f"{common} speaker={generation_options.speaker} "
            f"instruct_present={'true' if generation_options.instruct else 'false'}"
        )

    def _canonicalize_custom_voice_speaker(self, speaker: str) -> str:
        canonical_speaker = self._supported_speaker_by_casefold.get(
            speaker.casefold()
        )
        if canonical_speaker is not None:
            return canonical_speaker
        supported = ", ".join(
            sorted(self._supported_speaker_by_casefold.values())
        )
        requested = speaker or "<empty>"
        raise ValueError(
            f"Unsupported CustomVoice speaker: {requested}. "
            f"Supported speakers: {supported}"
        )

    def _prepare_generation_inputs(
        self,
        input_ids: list[object],
        generation_options: GenerationOptions,
    ) -> dict[str, object]:
        if self._model_kind == "base_voice_clone":
            return {
                "input_ids": input_ids,
                "ref_ids": self._ref_ids,
                "voice_clone_prompt": self._voice_prompt,
                "languages": [generation_options.language],
            }

        canonical_speaker = self._canonicalize_custom_voice_speaker(
            generation_options.speaker
        )
        instruct_id = None
        if generation_options.instruct:
            instruct_id = self._model._tokenize_texts(
                [self._model._build_instruct_text(generation_options.instruct)]
            )[0]
        return {
            "input_ids": input_ids,
            "instruct_ids": [instruct_id],
            "languages": [generation_options.language],
            "speakers": [canonical_speaker],
        }

    def begin_speak(self, seed: int) -> None:
        """Initialize RNG state once; subsequent segments share its progression."""
        random.seed(seed)
        np.random.seed(seed % (2**32))
        self._torch.manual_seed(seed)
        self._torch.cuda.manual_seed_all(seed)

    def warm_up(self) -> None:
        """Prime generation and codec kernels before advertising readiness."""
        started_at = time.perf_counter()
        print("TTS warmup begin", file=sys.stderr, flush=True)
        speaker = ""
        if self._model_kind == "custom_voice":
            speaker = self._supported_speaker_by_casefold.get("serena") or next(
                iter(self._supported_speaker_by_casefold.values())
            )
        options = GenerationOptions(
            seed_mode="fixed",
            seed=SEED,
            temperature=GENERATION_ARGUMENTS["temperature"],
            top_k=GENERATION_ARGUMENTS["top_k"],
            top_p=GENERATION_ARGUMENTS["top_p"],
            repetition_penalty=GENERATION_ARGUMENTS["repetition_penalty"],
            subtalker_temperature=GENERATION_ARGUMENTS["subtalker_temperature"],
            subtalker_top_k=GENERATION_ARGUMENTS["subtalker_top_k"],
            subtalker_top_p=GENERATION_ARGUMENTS["subtalker_top_p"],
            speaker=speaker,
        )
        completed = False
        try:
            self.begin_speak(SEED)
            # Prefill emits no audio frame. Forty subsequent frames fill five
            # eight-frame chunks, including CustomVoice's 25+8 context window.
            # Every real Speak resets its seed, so warmup cannot advance its RNG.
            self.generate(
                "你好，我已经准备好了，很高兴陪你一起度过今天，我们可以慢慢聊一聊。",
                options,
                threading.Event(),
                lambda _payload: None,
                lambda _stage: None,
                max_new_tokens=41,
            )
            completed = True
        finally:
            print(
                f"TTS warmup end: status={'ready' if completed else 'failed'} "
                f"elapsed_ms={(time.perf_counter() - started_at) * 1000.0:.1f}",
                file=sys.stderr,
                flush=True,
            )

    def generate(
        self,
        text: str,
        generation_options: GenerationOptions,
        cancel_event: threading.Event,
        emit_pcm: Callable[[bytes], None],
        on_stage: Callable[[str], None],
        *,
        max_new_tokens: int | None = None,
    ) -> None:
        if not text.strip():
            raise ValueError("Speak text must not be blank.")
        if cancel_event.is_set():
            raise GenerationCancelled("Generation cancelled before segment setup")

        started_at = time.perf_counter()
        input_ids = self._model._tokenize_texts(
            [self._model._build_assistant_text(text)]
        )
        generation_inputs = self._prepare_generation_inputs(
            input_ids,
            generation_options,
        )
        generation_arguments = dict(GENERATION_ARGUMENTS)
        if max_new_tokens is not None:
            if max_new_tokens <= 0:
                raise ValueError("The internal generation limit must be positive.")
            generation_arguments["max_new_tokens"] = max_new_tokens
        generation_kwargs = self._model._merge_generate_kwargs(**generation_arguments)
        pipeline = StreamingCodecPipeline(
            self._root.speech_tokenizer,
            reference_codes=self._reference_codes,
            chunk_frames=generation_options.codec_chunk_frames,
            utterance_started_at=started_at,
            cancel_event=cancel_event,
            emit_pcm=emit_pcm,
            on_stage=on_stage,
        )
        self._torch.cuda.synchronize()
        codec_frame_count = 0

        def submit_code_frame(code_frame: object) -> None:
            nonlocal codec_frame_count
            if cancel_event.is_set():
                on_stage("root.generate observed cancel")
                raise GenerationCancelled("Talker generation cancelled")
            codec_frame_count += 1
            if codec_frame_count in (1, 8, 16):
                on_stage(f"codec frame #{codec_frame_count}")
            pipeline.submit_code_frame(code_frame)
            if codec_frame_count == generation_options.codec_chunk_frames:
                on_stage(
                    f"first {generation_options.codec_chunk_frames}-frame chunk queued"
                )

        pipeline_stopping_logged = False
        try:
            with self._talker_patch.capture_stream(
                submit_code_frame,
                temperature=generation_options.temperature,
                top_k=generation_options.top_k,
                top_p=generation_options.top_p,
                repetition_penalty=generation_options.repetition_penalty,
                subtalker_temperature=generation_options.subtalker_temperature,
                subtalker_top_k=generation_options.subtalker_top_k,
                subtalker_top_p=generation_options.subtalker_top_p,
            ):
                talker_codes_list, _ = self._root.generate(
                    non_streaming_mode=True,
                    **generation_inputs,
                    **generation_kwargs,
                )
            on_stage("root.generate returned")
            on_stage("codec pipeline stopping")
            pipeline_stopping_logged = True
            metrics = pipeline.finish()
        except BaseException:
            if not pipeline_stopping_logged:
                on_stage("codec pipeline stopping")
            pipeline.cancel()
            try:
                pipeline.finish()
            except GenerationCancelled:
                pass
            raise

        if cancel_event.is_set():
            raise GenerationCancelled("Generation cancelled")
        if not talker_codes_list or talker_codes_list[0].ndim != 2:
            raise RuntimeError("Root model returned an invalid Talker code tensor.")
        if int(talker_codes_list[0].shape[0]) != metrics.generated_frames:
            raise RuntimeError("Streamed and returned Talker frame counts differ.")

        generation_seconds = time.perf_counter() - started_at
        generation_rtf = (
            generation_seconds / metrics.audio_seconds
            if metrics.audio_seconds > 0.0
            else float("inf")
        )
        first_code_chunk_ms = (
            f"{metrics.first_code_chunk_seconds * 1000.0:.1f}"
            if metrics.first_code_chunk_seconds is not None
            else "none"
        )
        first_pcm_ms = (
            f"{metrics.first_pcm_seconds * 1000.0:.1f}"
            if metrics.first_pcm_seconds is not None
            else "none"
        )
        on_stage(
            f"segment metrics first_code_chunk_ms={first_code_chunk_ms} "
            f"first_pcm_ms={first_pcm_ms} "
            f"generation_ms={generation_seconds * 1000.0:.1f} "
            f"audio_ms={metrics.audio_seconds * 1000.0:.1f} "
            f"generation_rtf={generation_rtf:.3f} "
            f"codec_chunks={metrics.chunk_count} "
            f"generated_frames={metrics.generated_frames}"
        )
