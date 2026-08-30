"""Binary TTS IPC framing shared by the Python worker."""

from __future__ import annotations

from dataclasses import dataclass
from enum import IntEnum
import struct


MAGIC = 0x53545441
VERSION = 1
SAMPLE_RATE = 24000
CHANNELS = 1
SAMPLE_FORMAT_S16LE = 1
MAX_CONTROL_PAYLOAD = 4 * 1024 * 1024
MAX_PCM_PAYLOAD = 1024 * 1024
HEADER = struct.Struct("<IHHQIIHHI")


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


@dataclass(frozen=True)
class Frame:
    message_type: MessageType
    request_id: int = 0
    payload: bytes = b""
    sample_rate: int = 0
    channels: int = 0
    sample_format: int = 0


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
