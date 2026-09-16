"""Binary TTS IPC framing shared by the Python worker."""

from __future__ import annotations

from dataclasses import dataclass
from enum import IntEnum
import math
import struct


MAGIC = 0x53545441
VERSION = 3
SAMPLE_RATE = 24000
CHANNELS = 1
SAMPLE_FORMAT_S16LE = 1
MAX_CONTROL_PAYLOAD = 4 * 1024 * 1024
MAX_PCM_PAYLOAD = 1024 * 1024
HEADER = struct.Struct("<IHHQIIHHI")
SPEAK_PAYLOAD_V2_HEADER = struct.Struct("<IIQ7I")
SPEAK_PAYLOAD_V3_HEADER = struct.Struct("<IIQ9I")
SPEAK_PAYLOAD_V4_HEADER = struct.Struct("<IIQ10I")
SPEAK_PAYLOAD_HEADER = struct.Struct("<IIQ14I")
SPEAK_PAYLOAD_V6_HEADER = struct.Struct("<IIQ15I")
MULTILINGUAL_SPEAK_PAYLOAD_VERSION = 6
SPEAK_PAYLOAD_VERSION_2 = 2
SPEAK_PAYLOAD_VERSION_3 = 3
SPEAK_PAYLOAD_VERSION_4 = 4
SPEAK_PAYLOAD_VERSION = 5
SPEAK_PAYLOAD_SCALAR_SCALE = 100
DEFAULT_CODEC_CHUNK_FRAMES = 8
MIN_CODEC_CHUNK_FRAMES = 4
MAX_CODEC_CHUNK_FRAMES = 24
MAX_SPEAKER_BYTES = 1024
MAX_INSTRUCT_BYTES = 64 * 1024
DEFAULT_SEGMENTATION_MIN_CHARS = 60
DEFAULT_SEGMENTATION_TARGET_CHARS = 90
DEFAULT_SEGMENTATION_SOFT_MAX_CHARS = 120
DEFAULT_SEGMENTATION_TAIL_MERGE_MAX_CHARS = 140
MIN_SEGMENTATION_MIN_CHARS = 20
MAX_SEGMENTATION_MIN_CHARS = 200
MIN_SEGMENTATION_TARGET_CHARS = 20
MAX_SEGMENTATION_TARGET_CHARS = 250
MIN_SEGMENTATION_SOFT_MAX_CHARS = 20
MAX_SEGMENTATION_SOFT_MAX_CHARS = 300
MIN_SEGMENTATION_TAIL_MERGE_MAX_CHARS = 20
MAX_SEGMENTATION_TAIL_MERGE_MAX_CHARS = 400


class MessageType(IntEnum):
    HELLO = 1
    READY = 2
    SPEAK = 3
    CANCEL = 4
    SHUTDOWN = 5
    GENERATION_STARTED = 6
    PCM = 7
    COMPLETED = 8
    CANCELLED = 9
    ERROR = 10
    SPEECH_TEXT = 11


@dataclass(frozen=True)
class Frame:
    message_type: MessageType
    request_id: int = 0
    payload: bytes = b""
    sample_rate: int = 0
    channels: int = 0
    sample_format: int = 0


@dataclass(frozen=True)
class GenerationOptions:
    seed_mode: str
    seed: int
    temperature: float
    top_k: int
    top_p: float
    repetition_penalty: float
    subtalker_temperature: float
    subtalker_top_k: int
    subtalker_top_p: float
    speaker: str = ""
    instruct: str = ""
    codec_chunk_frames: int = 8
    segmentation_min_chars: int = DEFAULT_SEGMENTATION_MIN_CHARS
    segmentation_target_chars: int = DEFAULT_SEGMENTATION_TARGET_CHARS
    segmentation_soft_max_chars: int = DEFAULT_SEGMENTATION_SOFT_MAX_CHARS
    segmentation_tail_merge_max_chars: int = (
        DEFAULT_SEGMENTATION_TAIL_MERGE_MAX_CHARS
    )
    language: str = "Chinese"


def decode_speak_payload(payload: bytes) -> tuple[str, GenerationOptions]:
    if len(payload) < 4:
        raise ValueError("TTS Speak payload is truncated.")
    version = struct.unpack_from("<I", payload)[0]
    if version == SPEAK_PAYLOAD_VERSION_2:
        header = SPEAK_PAYLOAD_V2_HEADER
    elif version == SPEAK_PAYLOAD_VERSION_3:
        header = SPEAK_PAYLOAD_V3_HEADER
    elif version == SPEAK_PAYLOAD_VERSION_4:
        header = SPEAK_PAYLOAD_V4_HEADER
    elif version == SPEAK_PAYLOAD_VERSION:
        header = SPEAK_PAYLOAD_HEADER
    elif version == MULTILINGUAL_SPEAK_PAYLOAD_VERSION:
        header = SPEAK_PAYLOAD_V6_HEADER
    else:
        raise ValueError("Unsupported TTS Speak payload version.")
    if len(payload) <= header.size:
        raise ValueError("TTS Speak payload is truncated.")
    (
        _,
        seed_mode_value,
        seed,
        temperature_scaled,
        top_k,
        top_p_scaled,
        repetition_scaled,
        subtalker_temperature_scaled,
        subtalker_top_k,
        subtalker_top_p_scaled,
        *variable_lengths,
    ) = header.unpack_from(payload)
    if seed_mode_value not in (0, 1):
        raise ValueError("Unsupported TTS seed mode.")
    if seed > 0x7FFF_FFFF_FFFF_FFFF:
        raise ValueError("TTS fixed seed exceeds the signed 64-bit range.")
    seed_mode = "fixed" if seed_mode_value == 0 else "random"
    temperature = temperature_scaled / SPEAK_PAYLOAD_SCALAR_SCALE
    top_p = top_p_scaled / SPEAK_PAYLOAD_SCALAR_SCALE
    repetition_penalty = repetition_scaled / SPEAK_PAYLOAD_SCALAR_SCALE
    subtalker_temperature = (
        subtalker_temperature_scaled / SPEAK_PAYLOAD_SCALAR_SCALE
    )
    subtalker_top_p = subtalker_top_p_scaled / SPEAK_PAYLOAD_SCALAR_SCALE
    if not 0.1 <= temperature <= 2.0 or not math.isfinite(temperature):
        raise ValueError("TTS temperature is outside the supported range.")
    if not 1 <= top_k <= 200:
        raise ValueError("TTS Top-K is outside the supported range.")
    if not 0.05 <= top_p <= 1.0 or not math.isfinite(top_p):
        raise ValueError("TTS Top-P is outside the supported range.")
    if (
        not 0.8 <= repetition_penalty <= 1.5
        or not math.isfinite(repetition_penalty)
    ):
        raise ValueError("TTS repetition penalty is outside the supported range.")
    if (
        not 0.1 <= subtalker_temperature <= 2.0
        or not math.isfinite(subtalker_temperature)
    ):
        raise ValueError("TTS Subtalker temperature is outside the supported range.")
    if not 1 <= subtalker_top_k <= 200:
        raise ValueError("TTS Subtalker Top-K is outside the supported range.")
    if not 0.05 <= subtalker_top_p <= 1.0 or not math.isfinite(subtalker_top_p):
        raise ValueError("TTS Subtalker Top-P is outside the supported range.")
    speaker = ""
    instruct = ""
    codec_chunk_frames = DEFAULT_CODEC_CHUNK_FRAMES
    segmentation_min_chars = DEFAULT_SEGMENTATION_MIN_CHARS
    segmentation_target_chars = DEFAULT_SEGMENTATION_TARGET_CHARS
    segmentation_soft_max_chars = DEFAULT_SEGMENTATION_SOFT_MAX_CHARS
    segmentation_tail_merge_max_chars = DEFAULT_SEGMENTATION_TAIL_MERGE_MAX_CHARS
    text_offset = header.size
    language = "Chinese"
    if version == MULTILINGUAL_SPEAK_PAYLOAD_VERSION:
        language_id = variable_lengths.pop()
        if language_id not in (0, 1, 2, 3):
            raise ValueError("Unsupported TTS speech language.")
        language = ("Chinese", "English", "Russian", "Auto")[language_id]
    if version in (
        SPEAK_PAYLOAD_VERSION_3,
        SPEAK_PAYLOAD_VERSION_4,
        SPEAK_PAYLOAD_VERSION,
        MULTILINGUAL_SPEAK_PAYLOAD_VERSION,
    ):
        if version == SPEAK_PAYLOAD_VERSION_3:
            speaker_length, instruct_length = variable_lengths
        elif version == SPEAK_PAYLOAD_VERSION_4:
            speaker_length, instruct_length, codec_chunk_frames = variable_lengths
        else:
            (
                speaker_length,
                instruct_length,
                codec_chunk_frames,
                segmentation_min_chars,
                segmentation_target_chars,
                segmentation_soft_max_chars,
                segmentation_tail_merge_max_chars,
            ) = variable_lengths
        if speaker_length > MAX_SPEAKER_BYTES:
            raise ValueError("TTS CustomVoice speaker exceeds the protocol limit.")
        if instruct_length > MAX_INSTRUCT_BYTES:
            raise ValueError("TTS CustomVoice instruct exceeds the protocol limit.")
        variable_end = text_offset + speaker_length + instruct_length
        if variable_end > len(payload):
            raise ValueError("TTS Speak variable-length fields are truncated.")
        speaker_end = text_offset + speaker_length
        speaker = payload[text_offset:speaker_end].decode("utf-8")
        instruct = payload[speaker_end:variable_end].decode("utf-8")
        text_offset = variable_end
    if not MIN_CODEC_CHUNK_FRAMES <= codec_chunk_frames <= MAX_CODEC_CHUNK_FRAMES:
        raise ValueError("TTS codec chunk frames is outside the supported range.")
    if not (
        MIN_SEGMENTATION_MIN_CHARS
        <= segmentation_min_chars
        <= MAX_SEGMENTATION_MIN_CHARS
    ):
        raise ValueError("TTS segmentation minimum chars is outside the supported range.")
    if not (
        MIN_SEGMENTATION_TARGET_CHARS
        <= segmentation_target_chars
        <= MAX_SEGMENTATION_TARGET_CHARS
    ):
        raise ValueError("TTS segmentation target chars is outside the supported range.")
    if not (
        MIN_SEGMENTATION_SOFT_MAX_CHARS
        <= segmentation_soft_max_chars
        <= MAX_SEGMENTATION_SOFT_MAX_CHARS
    ):
        raise ValueError("TTS segmentation soft max chars is outside the supported range.")
    if not (
        MIN_SEGMENTATION_TAIL_MERGE_MAX_CHARS
        <= segmentation_tail_merge_max_chars
        <= MAX_SEGMENTATION_TAIL_MERGE_MAX_CHARS
    ):
        raise ValueError(
            "TTS segmentation tail merge max chars is outside the supported range."
        )
    if not (
        segmentation_min_chars
        <= segmentation_target_chars
        <= segmentation_soft_max_chars
        <= segmentation_tail_merge_max_chars
    ):
        raise ValueError("TTS segmentation character limits are inconsistent.")
    text_bytes = payload[text_offset:]
    if not text_bytes:
        raise ValueError("TTS Speak text is empty.")
    text = text_bytes.decode("utf-8")
    return text, GenerationOptions(
        seed_mode=seed_mode,
        seed=seed,
        temperature=temperature,
        top_k=top_k,
        top_p=top_p,
        repetition_penalty=repetition_penalty,
        subtalker_temperature=subtalker_temperature,
        subtalker_top_k=subtalker_top_k,
        subtalker_top_p=subtalker_top_p,
        speaker=speaker,
        instruct=instruct,
        language=language,
        codec_chunk_frames=codec_chunk_frames,
        segmentation_min_chars=segmentation_min_chars,
        segmentation_target_chars=segmentation_target_chars,
        segmentation_soft_max_chars=segmentation_soft_max_chars,
        segmentation_tail_merge_max_chars=segmentation_tail_merge_max_chars,
    )


def encode_header(frame: Frame) -> bytes:
    return HEADER.pack(
        MAGIC,
        VERSION,
        int(frame.message_type),
        frame.request_id,
        len(frame.payload),
        frame.sample_rate,
        frame.channels,
        frame.sample_format,
        0,
    )


def decode_header(data: bytes) -> tuple[MessageType, int, int, int, int, int]:
    magic, version, kind, request_id, length, rate, channels, sample_format, reserved = (
        HEADER.unpack(data)
    )
    if magic != MAGIC or version != VERSION or reserved != 0:
        raise ValueError("Unsupported TTS IPC header.")
    message_type = MessageType(kind)
    maximum = MAX_PCM_PAYLOAD if message_type == MessageType.PCM else MAX_CONTROL_PAYLOAD
    if length > maximum:
        raise ValueError("TTS IPC payload exceeds the protocol limit.")
    return message_type, request_id, length, rate, channels, sample_format
