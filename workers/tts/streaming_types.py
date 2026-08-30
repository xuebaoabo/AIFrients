"""Small contracts shared by the parity runtime adapters."""

from dataclasses import dataclass


class GenerationCancelled(RuntimeError):
    """Raised at a generation boundary after cancellation."""


@dataclass(frozen=True)
class CodecStreamMetrics:
    first_code_chunk_seconds: float | None
    first_pcm_seconds: float | None
    audio_seconds: float
    chunk_count: int
    generated_frames: int
