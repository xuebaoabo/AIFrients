"""Production PCM sink around the authoritative external codec pipeline."""

from __future__ import annotations

import threading
from typing import Callable

import numpy as np

from standalone_parity import CodecPlaybackPipeline
from streaming_types import CodecStreamMetrics, GenerationCancelled


class PcmSink:
    def __init__(
        self,
        *,
        sample_rate: int,
        channels: int,
        cancel_event: threading.Event,
        emit_pcm: Callable[[bytes], None],
        on_stage: Callable[[str], None],
    ) -> None:
        self.sample_rate = sample_rate
        self.channels = channels
        self.cancel_event = cancel_event
        self.emit_pcm = emit_pcm
        self.on_stage = on_stage
        self.emitted_samples = 0
        self._finished = False
        self._first_callback_logged = False

    def submit_float32(self, audio: np.ndarray) -> None:
        if self.cancel_event.is_set():
            return
        if self._finished:
            raise RuntimeError("Cannot submit PCM after finish().")
        samples = np.asarray(audio, dtype=np.float32)
        if self.channels != 1 or samples.ndim != 1:
            raise ValueError(f"Expected mono PCM, got shape {samples.shape}.")
        clipped = np.clip(samples, -1.0, 1.0)
        scaled = np.where(clipped < 0.0, clipped * 32768.0, clipped * 32767.0)
        payload = np.rint(scaled).astype("<i2", copy=False).tobytes(order="C")
        if payload:
            if self.cancel_event.is_set():
                return
            if not self._first_callback_logged:
                self._first_callback_logged = True
                self.on_stage("first PCM sink callback")
            self.emit_pcm(payload)
            self.emitted_samples += int(samples.shape[0])

    def finish(self) -> None:
        self._finished = True

    def stop(self) -> None:
        self._finished = True
        self.cancel_event.set()

    def drain(self) -> None:
        if self.cancel_event.is_set():
            raise GenerationCancelled("PCM generation cancelled")


class _TimedCodecPlaybackPipeline(CodecPlaybackPipeline):
    def __init__(
        self,
        speech_tokenizer,
        player,
        *,
        chunk_frames: int,
        utterance_started_at: float,
        reference_codes,
        on_stage: Callable[[str], None],
    ) -> None:
        self._on_stage = on_stage
        self._first_decode = True
        super().__init__(
            speech_tokenizer,
            player,
            chunk_frames=chunk_frames,
            utterance_started_at=utterance_started_at,
            reference_codes=reference_codes,
        )

    def _decode_and_submit(self, queued_frames) -> None:
        is_first_decode = self._first_decode
        if is_first_decode:
            self._first_decode = False
            self._on_stage("first codec decode begin")
        super()._decode_and_submit(queued_frames)
        if is_first_decode:
            self._on_stage("first codec decode end")


class StreamingCodecPipeline:
    def __init__(
        self,
        speech_tokenizer,
        *,
        reference_codes,
        chunk_frames: int,
        utterance_started_at: float,
        cancel_event: threading.Event,
        emit_pcm: Callable[[bytes], None],
        on_stage: Callable[[str], None],
    ) -> None:
        self.cancel_event = cancel_event
        self.player = PcmSink(
            sample_rate=int(speech_tokenizer.get_output_sample_rate()),
            channels=1,
            cancel_event=cancel_event,
            emit_pcm=emit_pcm,
            on_stage=on_stage,
        )
        self.pipeline = _TimedCodecPlaybackPipeline(
            speech_tokenizer,
            self.player,
            chunk_frames=chunk_frames,
            utterance_started_at=utterance_started_at,
            reference_codes=reference_codes,
            on_stage=on_stage,
        )

    def submit_code_frame(self, batched_frame) -> None:
        if self.cancel_event.is_set():
            raise GenerationCancelled("PCM generation cancelled")
        self.pipeline.submit_code_frame(batched_frame)

    def finish(self) -> CodecStreamMetrics:
        self.pipeline.finish_generation()
        try:
            self.pipeline.drain()
        except RuntimeError as error:
            if self.cancel_event.is_set():
                raise GenerationCancelled("PCM generation cancelled") from error
            raise
        return CodecStreamMetrics(
            first_code_chunk_seconds=self.pipeline.first_code_chunk_seconds,
            first_pcm_seconds=self.pipeline.first_pcm_seconds,
            audio_seconds=self.player.emitted_samples / float(self.player.sample_rate),
            chunk_count=self.pipeline.chunk_count,
            generated_frames=self.pipeline.generated_frames,
        )

    def cancel(self) -> None:
        self.cancel_event.set()
        try:
            self.pipeline.finish_generation()
        except RuntimeError:
            pass
