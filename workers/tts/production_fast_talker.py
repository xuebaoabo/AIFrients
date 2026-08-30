"""Production-only runtime sampling adapter for the verified Fast Talker."""

from __future__ import annotations

from contextlib import contextmanager
import math
from typing import Any, Callable, Iterator


class RuntimeSamplingFastTalkerPatch:
    """Reuse Fast Talker while selecting its logits processors per request."""

    _BASELINE = (0.9, 50, 1.0, 1.05, 0.9, 50, 1.0)

    def __init__(self, talker: Any, verified_patch_type: type[Any]) -> None:
        self._patch = verified_patch_type(talker)
        self._verified_prepare_generation_pipeline = (
            self._patch._prepare_generation_pipeline
        )
        self._verified_talker_forward = talker.forward
        self._runtime_sampling: (
            tuple[float, int, float, float, float, int, float] | None
        ) = None
        self._patch._prepare_generation_pipeline = self._prepare_generation_pipeline
        talker.forward = self._talker_forward

    @property
    def enabled(self) -> bool:
        return self._patch.enabled

    def enable(self) -> None:
        self._patch.enable()

    def disable(self) -> None:
        self._patch.disable()

    @contextmanager
    def capture_stream(
        self,
        frame_callback: Callable[[Any], None],
        *,
        temperature: float,
        top_k: int,
        top_p: float,
        repetition_penalty: float,
        subtalker_temperature: float,
        subtalker_top_k: int,
        subtalker_top_p: float,
    ) -> Iterator[None]:
        self._validate_sampling_options(
            temperature,
            top_k,
            top_p,
            repetition_penalty,
            subtalker_temperature,
            subtalker_top_k,
            subtalker_top_p,
        )
        if self._runtime_sampling is not None:
            raise RuntimeError("Fast Talker runtime sampling is already active.")

        self._runtime_sampling = (
            temperature,
            top_k,
            top_p,
            repetition_penalty,
            subtalker_temperature,
            subtalker_top_k,
            subtalker_top_p,
        )
        try:
            with self._patch.capture_stream(frame_callback):
                yield
        finally:
            self._runtime_sampling = None

    def _prepare_generation_pipeline(self, *args: Any, **kwargs: Any) -> Any:
        runtime_sampling = self._runtime_sampling
        if runtime_sampling is not None and runtime_sampling != self._BASELINE:
            temperature, top_k, top_p, repetition_penalty, _, _, _ = runtime_sampling
            kwargs.update(
                temperature=temperature,
                top_k=top_k,
                top_p=top_p,
                repetition_penalty=repetition_penalty,
            )
        return self._verified_prepare_generation_pipeline(*args, **kwargs)

    def _talker_forward(self, *args: Any, **kwargs: Any) -> Any:
        runtime_sampling = self._runtime_sampling
        if runtime_sampling is not None and runtime_sampling != self._BASELINE:
            (
                _,
                _,
                _,
                _,
                subtalker_temperature,
                subtalker_top_k,
                subtalker_top_p,
            ) = runtime_sampling
            kwargs.update(
                subtalker_dosample=True,
                subtalker_temperature=subtalker_temperature,
                subtalker_top_k=subtalker_top_k,
                subtalker_top_p=subtalker_top_p,
            )
        return self._verified_talker_forward(*args, **kwargs)

    @staticmethod
    def _validate_sampling_options(
        temperature: float,
        top_k: int,
        top_p: float,
        repetition_penalty: float,
        subtalker_temperature: float,
        subtalker_top_k: int,
        subtalker_top_p: float,
    ) -> None:
        if not math.isfinite(temperature) or not 0.1 <= temperature <= 2.0:
            raise ValueError("TTS temperature must be between 0.10 and 2.00.")
        if not 1 <= top_k <= 200:
            raise ValueError("TTS Top-K must be between 1 and 200.")
        if not math.isfinite(top_p) or not 0.05 <= top_p <= 1.0:
            raise ValueError("TTS Top-P must be between 0.05 and 1.00.")
        if (
            not math.isfinite(repetition_penalty)
            or not 0.8 <= repetition_penalty <= 1.5
        ):
            raise ValueError("TTS repetition penalty must be between 0.80 and 1.50.")
        if (
            not math.isfinite(subtalker_temperature)
            or not 0.1 <= subtalker_temperature <= 2.0
        ):
            raise ValueError(
                "TTS Subtalker temperature must be between 0.10 and 2.00."
            )
        if not 1 <= subtalker_top_k <= 200:
            raise ValueError("TTS Subtalker Top-K must be between 1 and 200.")
        if not math.isfinite(subtalker_top_p) or not 0.05 <= subtalker_top_p <= 1.0:
            raise ValueError("TTS Subtalker Top-P must be between 0.05 and 1.00.")
