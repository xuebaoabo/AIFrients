"""Resident Qwen3-TTS worker connected to CharacterHost over a named pipe."""

from __future__ import annotations

import argparse
import os
import ctypes
from ctypes import wintypes
from dataclasses import replace
import secrets
import sys
import threading
import time
import traceback

# Process-local only, before transformers/huggingface imports (including nested
# tokenizer loaders). Missing files must fail rather than fetch a cached repo.
os.environ["HF_HUB_OFFLINE"] = "1"
os.environ["TRANSFORMERS_OFFLINE"] = "1"
os.environ["HF_HUB_DISABLE_TELEMETRY"] = "1"

from streaming_types import GenerationCancelled
from semantic_segmentation import segment_speech_text
from tts_config import (
    CHANNELS,
    SAMPLE_FORMAT,
    SAMPLE_RATE,
    configure_runtime_paths,
)
from tts_protocol import (
    CHANNELS as PROTOCOL_CHANNELS,
    HEADER,
    SAMPLE_FORMAT_S16LE,
    SAMPLE_RATE as PROTOCOL_SAMPLE_RATE,
    Frame,
    GenerationOptions,
    MessageType,
    decode_header,
    decode_speak_payload,
    encode_header,
)


GENERIC_READ = 0x80000000
GENERIC_WRITE = 0x40000000
OPEN_EXISTING = 3
FILE_FLAG_OVERLAPPED = 0x40000000
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
ERROR_BROKEN_PIPE = 109
ERROR_OPERATION_ABORTED = 995
ERROR_IO_PENDING = 997
ERROR_NOT_FOUND = 1168
ERROR_PIPE_NOT_CONNECTED = 233
ERROR_PIPE_BUSY = 231
ERROR_FILE_NOT_FOUND = 2


class Overlapped(ctypes.Structure):
    _fields_ = [
        ("Internal", ctypes.c_size_t),
        ("InternalHigh", ctypes.c_size_t),
        ("Offset", wintypes.DWORD),
        ("OffsetHigh", wintypes.DWORD),
        ("hEvent", wintypes.HANDLE),
    ]


kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
kernel32.CreateFileW.argtypes = [
    wintypes.LPCWSTR,
    wintypes.DWORD,
    wintypes.DWORD,
    wintypes.LPVOID,
    wintypes.DWORD,
    wintypes.DWORD,
    wintypes.HANDLE,
]
kernel32.CreateFileW.restype = wintypes.HANDLE
kernel32.WaitNamedPipeW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD]
kernel32.WaitNamedPipeW.restype = wintypes.BOOL
kernel32.ReadFile.argtypes = [
    wintypes.HANDLE,
    wintypes.LPVOID,
    wintypes.DWORD,
    ctypes.POINTER(wintypes.DWORD),
    ctypes.POINTER(Overlapped),
]
kernel32.ReadFile.restype = wintypes.BOOL
kernel32.WriteFile.argtypes = kernel32.ReadFile.argtypes
kernel32.WriteFile.restype = wintypes.BOOL
kernel32.CreateEventW.argtypes = [
    wintypes.LPVOID,
    wintypes.BOOL,
    wintypes.BOOL,
    wintypes.LPCWSTR,
]
kernel32.CreateEventW.restype = wintypes.HANDLE
kernel32.ResetEvent.argtypes = [wintypes.HANDLE]
kernel32.ResetEvent.restype = wintypes.BOOL
kernel32.GetOverlappedResult.argtypes = [
    wintypes.HANDLE,
    ctypes.POINTER(Overlapped),
    ctypes.POINTER(wintypes.DWORD),
    wintypes.BOOL,
]
kernel32.GetOverlappedResult.restype = wintypes.BOOL
kernel32.CancelIoEx.argtypes = [wintypes.HANDLE, ctypes.POINTER(Overlapped)]
kernel32.CancelIoEx.restype = wintypes.BOOL
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.CloseHandle.restype = wintypes.BOOL


def log_generation_stage(
    stage: str, request_id: int, started_at: float, *, detail: str = ""
) -> None:
    elapsed_ms = max(0.0, (time.perf_counter() - started_at) * 1000.0)
    suffix = f" {detail}" if detail else ""
    print(
        f"{stage}: request_id={request_id} "
        f"thread_id={threading.get_native_id()} elapsed_ms={elapsed_ms:.1f}{suffix}",
        file=sys.stderr,
        flush=True,
    )


class _OverlappedOperation:
    def __init__(self, name: str) -> None:
        self.name = name
        self.event = kernel32.CreateEventW(None, True, False, None)
        if not self.event:
            raise OSError(
                ctypes.get_last_error(),
                f"CreateEventW for TTS pipe {name} failed",
            )
        self.value = Overlapped()
        self.value.hEvent = self.event

    def reset(self) -> None:
        if not kernel32.ResetEvent(self.event):
            raise OSError(
                ctypes.get_last_error(),
                f"ResetEvent for TTS pipe {self.name} failed",
            )
        ctypes.memset(ctypes.byref(self.value), 0, ctypes.sizeof(self.value))
        self.value.hEvent = self.event

    def close(self) -> None:
        if self.event:
            kernel32.CloseHandle(self.event)
            self.event = None


class PipeConnection:
    def __init__(self, name: str) -> None:
        self._handle = self._connect(name)
        self._write_lock = threading.Lock()
        self._read_operation: _OverlappedOperation | None = None
        self._write_operation: _OverlappedOperation | None = None
        try:
            self._read_operation = _OverlappedOperation("read")
            self._write_operation = _OverlappedOperation("write")
        except BaseException:
            if self._read_operation is not None:
                self._read_operation.close()
            kernel32.CloseHandle(self._handle)
            self._handle = None
            raise
        print("Python pipe opened: overlapped=true", file=sys.stderr, flush=True)

    @staticmethod
    def _connect(name: str):
        deadline = time.monotonic() + 30.0
        while time.monotonic() < deadline:
            handle = kernel32.CreateFileW(
                name,
                GENERIC_READ | GENERIC_WRITE,
                0,
                None,
                OPEN_EXISTING,
                FILE_FLAG_OVERLAPPED,
                None,
            )
            if handle != INVALID_HANDLE_VALUE:
                return handle
            error = ctypes.get_last_error()
            if error not in (ERROR_FILE_NOT_FOUND, ERROR_PIPE_BUSY):
                raise OSError(error, "CreateFileW for the TTS named pipe failed")
            if error == ERROR_PIPE_BUSY:
                kernel32.WaitNamedPipeW(name, 1000)
            else:
                time.sleep(0.05)
        raise TimeoutError("Timed out connecting to the TTS named pipe.")

    def close(self) -> None:
        handle = self._handle
        if handle in (None, INVALID_HANDLE_VALUE):
            return

        if not kernel32.CancelIoEx(handle, None):
            error = ctypes.get_last_error()
            if error not in (ERROR_NOT_FOUND, ERROR_PIPE_NOT_CONNECTED):
                print(
                    f"CancelIoEx for TTS pipe failed: error_code={error}",
                    file=sys.stderr,
                    flush=True,
                )
        with self._write_lock:
            if self._handle == handle:
                self._handle = None
            kernel32.CloseHandle(handle)
        if self._read_operation is not None:
            self._read_operation.close()
            self._read_operation = None
        if self._write_operation is not None:
            self._write_operation.close()
            self._write_operation = None

    @staticmethod
    def _raise_io_error(error: int, operation: str) -> None:
        if error in (ERROR_BROKEN_PIPE, ERROR_PIPE_NOT_CONNECTED):
            raise EOFError(f"TTS pipe disconnected during {operation}; error_code={error}")
        if error == ERROR_OPERATION_ABORTED:
            raise InterruptedError(f"TTS pipe {operation} was cancelled; error_code={error}")
        raise OSError(error, f"TTS pipe {operation} failed")

    def _complete_overlapped(
        self,
        operation: "_OverlappedOperation",
        started: bool,
        transferred: wintypes.DWORD,
        operation_name: str,
    ) -> int:
        if started:
            return transferred.value

        error = ctypes.get_last_error()
        if error != ERROR_IO_PENDING:
            self._raise_io_error(error, operation_name)
        if not kernel32.GetOverlappedResult(
            self._handle,
            ctypes.byref(operation.value),
            ctypes.byref(transferred),
            True,
        ):
            self._raise_io_error(ctypes.get_last_error(), operation_name)
        return transferred.value

    def _read_exact(self, length: int) -> bytes:
        operation = self._read_operation
        if operation is None or self._handle is None:
            raise EOFError("TTS pipe is closed.")
        result = bytearray()
        while len(result) < length:
            remaining = length - len(result)
            buffer = ctypes.create_string_buffer(remaining)
            read = wintypes.DWORD()
            operation.reset()
            started = kernel32.ReadFile(
                self._handle,
                buffer,
                remaining,
                ctypes.byref(read),
                ctypes.byref(operation.value),
            )
            transferred = self._complete_overlapped(
                operation,
                bool(started),
                read,
                "read",
            )
            if transferred == 0:
                raise EOFError("TTS pipe closed.")
            result.extend(buffer.raw[:transferred])
        return bytes(result)

    def read_frame(self) -> Frame:
        header = self._read_exact(HEADER.size)
        kind, request_id, length, rate, channels, sample_format = decode_header(header)
        payload = self._read_exact(length) if length else b""
        return Frame(kind, request_id, payload, rate, channels, sample_format)

    def send(self, frame: Frame) -> None:
        data = encode_header(frame) + frame.payload
        with self._write_lock:
            operation = self._write_operation
            if operation is None or self._handle is None:
                raise EOFError("TTS pipe is closed.")
            offset = 0
            while offset < len(data):
                written = wintypes.DWORD()
                view = (ctypes.c_char * (len(data) - offset)).from_buffer_copy(data[offset:])
                operation.reset()
                started = kernel32.WriteFile(
                    self._handle,
                    view,
                    len(data) - offset,
                    ctypes.byref(written),
                    ctypes.byref(operation.value),
                )
                transferred = self._complete_overlapped(
                    operation,
                    bool(started),
                    written,
                    "write",
                )
                if transferred == 0:
                    raise EOFError("TTS pipe closed while writing.")
                offset += transferred


class Worker:
    def __init__(self, pipe: PipeConnection) -> None:
        self._pipe = pipe
        self._runtime: object | None = None
        self._generation_thread: threading.Thread | None = None
        self._cancel_event: threading.Event | None = None
        self._active_request_id = 0
        self._active_started_at = 0.0
        self._pending_generation: tuple[int, str, GenerationOptions, float] | None = None
        self._shutdown = False
        self._state_lock = threading.Lock()

    def initialize(self) -> None:
        hello = self._pipe.read_frame()
        if hello.message_type != MessageType.HELLO or hello.request_id != 0:
            raise ValueError("Expected the native TTS hello frame.")
        print("Native hello received; loading TTS runtime.", file=sys.stderr, flush=True)
        # Connect and complete the protocol hello before importing GPU-heavy modules,
        # so model/import failures can always be reported to the native owner.
        from parity_runtime import ParityRuntime

        self._runtime = ParityRuntime()
        if self._runtime.stream_format != (SAMPLE_RATE, CHANNELS, SAMPLE_FORMAT):
            raise RuntimeError("The TTS runtime PCM format is not the frozen parity format.")
        if (SAMPLE_RATE, CHANNELS) != (PROTOCOL_SAMPLE_RATE, PROTOCOL_CHANNELS):
            raise RuntimeError("The worker and IPC PCM formats disagree.")
        # A failed warmup follows the existing initialization-error path. Do
        # not report READY after the real generation/codec path has failed.
        self._runtime.warm_up()
        self._pipe.send(Frame(MessageType.READY))
        print("TTS runtime ready; ready frame sent.", file=sys.stderr, flush=True)

    def run(self) -> None:
        while not self._shutdown:
            frame = self._pipe.read_frame()
            if frame.message_type == MessageType.SPEAK:
                self._start_generation(frame)
            elif frame.message_type == MessageType.CANCEL:
                self._cancel(frame.request_id)
            elif frame.message_type == MessageType.SHUTDOWN:
                self._shutdown = True
                self._cancel(0)
            else:
                raise ValueError(f"Unexpected native message: {frame.message_type.name}")

        thread = self._generation_thread
        if thread is not None:
            thread.join(timeout=10.0)

    def _start_generation(self, frame: Frame) -> None:
        if frame.request_id == 0:
            raise ValueError("Speak requires a non-zero request id.")
        started_at = time.perf_counter()
        log_generation_stage("request received", frame.request_id, started_at)
        try:
            text, generation_options = decode_speak_payload(frame.payload)
        except (UnicodeDecodeError, ValueError) as error:
            self._send_error(frame.request_id, f"Speak payload is invalid: {error}")
            return
        cancelled_request_id = 0
        cancelled_started_at = 0.0
        replaced_pending_request_id = 0
        with self._state_lock:
            if self._active_request_id != 0:
                if self._cancel_event is not None and not self._cancel_event.is_set():
                    self._cancel_event.set()
                    cancelled_request_id = self._active_request_id
                    cancelled_started_at = self._active_started_at
                if self._pending_generation is not None:
                    replaced_pending_request_id = self._pending_generation[0]
                self._pending_generation = (
                    frame.request_id,
                    text,
                    generation_options,
                    started_at,
                )
            else:
                generation_thread = self._prepare_generation_locked(
                    frame.request_id,
                    text,
                    generation_options,
                    started_at,
                )
                log_generation_stage(
                    "generation slot acquired",
                    frame.request_id,
                    started_at,
                )
                generation_thread.start()

        if cancelled_request_id != 0:
            log_generation_stage(
                "cancel_event set",
                cancelled_request_id,
                cancelled_started_at,
            )
        if replaced_pending_request_id != 0:
            self._pipe.send(Frame(MessageType.CANCELLED, replaced_pending_request_id))

    def _prepare_generation_locked(
        self,
        request_id: int,
        text: str,
        generation_options: GenerationOptions,
        started_at: float,
    ) -> threading.Thread:
        cancel_event = threading.Event()
        self._cancel_event = cancel_event
        self._active_request_id = request_id
        self._active_started_at = started_at
        generation_thread = threading.Thread(
            target=self._generate,
            args=(request_id, text, generation_options, cancel_event, started_at),
            name="AIFriendsNextTtsGeneration",
            daemon=True,
        )
        self._generation_thread = generation_thread
        return generation_thread

    def _generate(
        self,
        request_id: int,
        text: str,
        generation_options: GenerationOptions,
        cancel_event: threading.Event,
        started_at: float,
    ) -> None:
        resolved_generation_options = generation_options
        segments = [text]
        pcm_chunk_count = 0
        pcm_bytes = 0
        first_pcm_elapsed_ms: float | None = None
        last_pcm_completed_at: float | None = None
        max_pcm_gap_ms = 0.0
        max_pipe_write_ms = 0.0
        try:
            runtime = self._runtime
            if runtime is None:
                raise RuntimeError("TTS runtime is not initialized.")
            if cancel_event.is_set():
                raise GenerationCancelled("Generation cancelled before start")
            resolved_seed = (
                generation_options.seed
                if generation_options.seed_mode == "fixed"
                else secrets.randbits(63)
            )
            resolved_generation_options = replace(
                generation_options,
                seed=resolved_seed,
            )
            segments = segment_speech_text(
                text,
                min_chars=resolved_generation_options.segmentation_min_chars,
                target_chars=resolved_generation_options.segmentation_target_chars,
                soft_max_chars=resolved_generation_options.segmentation_soft_max_chars,
                tail_merge_max_chars=(
                    resolved_generation_options.segmentation_tail_merge_max_chars
                ),
            )
            print(
                f"Generation start: request_id={request_id} "
                f"{runtime.generation_log_detail(resolved_generation_options)} "
                f"seed_mode={generation_options.seed_mode} "
                f"resolved_seed={resolved_seed} "
                f"temperature={generation_options.temperature:.2f} "
                f"top_k={generation_options.top_k} "
                f"top_p={generation_options.top_p:.2f} "
                f"repetition_penalty={generation_options.repetition_penalty:.2f} "
                f"subtalker_temperature={generation_options.subtalker_temperature:.2f} "
                f"subtalker_top_k={generation_options.subtalker_top_k} "
                f"subtalker_top_p={generation_options.subtalker_top_p:.2f} "
                f"codec_chunk_frames={generation_options.codec_chunk_frames}",
                file=sys.stderr,
                flush=True,
            )
            print(
                f"TTS: segmented request_id={request_id} "
                f"text_chars={len(text)} segments={len(segments)} "
                f"segmentation_min_chars="
                f"{resolved_generation_options.segmentation_min_chars} "
                f"segmentation_target_chars="
                f"{resolved_generation_options.segmentation_target_chars} "
                f"segmentation_soft_max_chars="
                f"{resolved_generation_options.segmentation_soft_max_chars} "
                f"segmentation_tail_merge_max_chars="
                f"{resolved_generation_options.segmentation_tail_merge_max_chars}",
                file=sys.stderr,
                flush=True,
            )
            runtime.begin_speak(resolved_seed)
            self._pipe.send(Frame(MessageType.GENERATION_STARTED, request_id))

            def emit_pcm(payload: bytes) -> None:
                nonlocal pcm_chunk_count, pcm_bytes, first_pcm_elapsed_ms
                nonlocal last_pcm_completed_at, max_pcm_gap_ms, max_pipe_write_ms
                if cancel_event.is_set():
                    raise GenerationCancelled("Generation cancelled")
                is_first_pcm = first_pcm_elapsed_ms is None
                if is_first_pcm:
                    log_generation_stage("PCM pipe write begin", request_id, started_at)
                pipe_write_started_at = time.perf_counter()
                self._pipe.send(
                    Frame(
                        MessageType.PCM,
                        request_id,
                        payload,
                        SAMPLE_RATE,
                        CHANNELS,
                        SAMPLE_FORMAT_S16LE,
                    )
                )
                pcm_completed_at = time.perf_counter()
                max_pipe_write_ms = max(
                    max_pipe_write_ms,
                    (pcm_completed_at - pipe_write_started_at) * 1000.0,
                )
                if last_pcm_completed_at is not None:
                    # Completion intervals describe the supply seen by Native,
                    # including pauses between independently generated segments.
                    max_pcm_gap_ms = max(
                        max_pcm_gap_ms,
                        (pcm_completed_at - last_pcm_completed_at) * 1000.0,
                    )
                last_pcm_completed_at = pcm_completed_at
                pcm_chunk_count += 1
                pcm_bytes += len(payload)
                if is_first_pcm:
                    first_pcm_elapsed_ms = (pcm_completed_at - started_at) * 1000.0
                    log_generation_stage("PCM pipe write completed", request_id, started_at)
                    log_generation_stage("First PCM emitted", request_id, started_at)

            def on_stage(stage: str) -> None:
                log_generation_stage(
                    stage,
                    request_id,
                    started_at,
                    detail=f"segment={segment_index}/{segment_count}",
                )

            log_generation_stage("Generation call begin", request_id, started_at)
            segment_count = len(segments)
            for segment_index, segment in enumerate(segments, start=1):
                if cancel_event.is_set():
                    raise GenerationCancelled(
                        "Generation cancelled before segment start"
                    )
                print(
                    f"TTS: segment_start request_id={request_id} "
                    f"segment={segment_index}/{segment_count} chars={len(segment)} "
                    f"elapsed_ms={(time.perf_counter() - started_at) * 1000.0:.1f}",
                    file=sys.stderr,
                    flush=True,
                )
                # The previous generate() has drained its codec thread. Keep
                # each text cue on the pipe immediately before its own PCM.
                self._pipe.send(
                    Frame(MessageType.SPEECH_TEXT, request_id, segment.encode("utf-8"))
                )
                runtime.generate(
                    segment,
                    resolved_generation_options,
                    cancel_event,
                    emit_pcm,
                    on_stage,
                )
            if cancel_event.is_set():
                self._pipe.send(Frame(MessageType.CANCELLED, request_id))
            else:
                self._pipe.send(Frame(MessageType.COMPLETED, request_id))
                log_generation_stage("Generation completed", request_id, started_at)
        except GenerationCancelled:
            log_generation_stage("Generation cancelled", request_id, started_at)
            self._pipe.send(Frame(MessageType.CANCELLED, request_id))
        except Exception as error:
            error_reason = str(error)
            for segment in segments:
                if segment:
                    error_reason = error_reason.replace(
                        segment,
                        "<user text redacted>",
                    )
            if generation_options.instruct:
                error_reason = error_reason.replace(
                    generation_options.instruct,
                    "<instruct redacted>",
                )
            options_detail = (
                f"temperature={generation_options.temperature:.2f} "
                f"top_k={generation_options.top_k} "
                f"top_p={generation_options.top_p:.2f} "
                f"repetition_penalty={generation_options.repetition_penalty:.2f} "
                f"subtalker_temperature={generation_options.subtalker_temperature:.2f} "
                f"subtalker_top_k={generation_options.subtalker_top_k} "
                f"subtalker_top_p={generation_options.subtalker_top_p:.2f} "
                f"seed_mode={generation_options.seed_mode} "
                f"resolved_seed={resolved_generation_options.seed}"
            )
            log_generation_stage(
                "Generation error",
                request_id,
                started_at,
                detail=(
                    f"{options_detail} error_type={type(error).__name__} "
                    f"error_reason={error_reason}"
                ),
            )
            self._send_error(request_id, error_reason)
        finally:
            first_pcm_detail = (
                f"{first_pcm_elapsed_ms:.1f}"
                if first_pcm_elapsed_ms is not None
                else "none"
            )
            log_generation_stage(
                "PCM stream summary",
                request_id,
                started_at,
                detail=(
                    f"first_pcm_ms={first_pcm_detail} "
                    f"audio_ms={pcm_bytes * 1000.0 / (SAMPLE_RATE * CHANNELS * 2):.1f} "
                    f"pcm_chunks={pcm_chunk_count} "
                    f"max_pcm_gap_ms={max_pcm_gap_ms:.1f} "
                    f"max_pipe_write_ms={max_pipe_write_ms:.1f}"
                ),
            )
            log_generation_stage("generation thread exiting", request_id, started_at)
            with self._state_lock:
                if self._active_request_id == request_id:
                    self._active_request_id = 0
                    self._active_started_at = 0.0
                    self._cancel_event = None
                    self._generation_thread = None
                    log_generation_stage(
                        "generation slot released",
                        request_id,
                        started_at,
                    )
                    if not self._shutdown and self._pending_generation is not None:
                        next_generation = self._pending_generation
                        self._pending_generation = None
                        next_thread = self._prepare_generation_locked(*next_generation)
                        next_request_id, _, _, next_started_at = next_generation
                        log_generation_stage(
                            "next request generation starting",
                            next_request_id,
                            next_started_at,
                        )
                        log_generation_stage(
                            "generation slot acquired",
                            next_request_id,
                            next_started_at,
                        )
                        next_thread.start()

    def _cancel(self, request_id: int) -> None:
        cancelled_request_id = 0
        started_at = 0.0
        cancelled_pending_request_id = 0
        with self._state_lock:
            pending = self._pending_generation
            if request_id == 0 and pending is not None:
                cancelled_pending_request_id = pending[0]
                self._pending_generation = None
            elif pending is not None and request_id == pending[0]:
                cancelled_pending_request_id = pending[0]
                self._pending_generation = None

            if (
                request_id in (0, self._active_request_id)
                and self._cancel_event is not None
                and not self._cancel_event.is_set()
            ):
                self._cancel_event.set()
                cancelled_request_id = self._active_request_id
                started_at = self._active_started_at
        if cancelled_request_id != 0:
            log_generation_stage("cancel_event set", cancelled_request_id, started_at)
        if cancelled_pending_request_id != 0:
            self._pipe.send(Frame(MessageType.CANCELLED, cancelled_pending_request_id))

    def _send_error(self, request_id: int, message: str) -> None:
        safe_message = message.encode("utf-8", errors="replace")[:4096]
        self._pipe.send(Frame(MessageType.ERROR, request_id, safe_message))


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--pipe", required=True)
    parser.add_argument("--model-dir", required=True)
    parser.add_argument("--benchmark-dir", required=True)
    parser.add_argument("--voice-wav")
    parser.add_argument("--reference-text")
    args = parser.parse_args()
    configure_runtime_paths(
        args.model_dir,
        args.benchmark_dir,
        args.voice_wav,
        args.reference_text,
    )
    print("worker_main.py entered.", file=sys.stderr, flush=True)
    pipe = PipeConnection(args.pipe)
    print("Named pipe connected.", file=sys.stderr, flush=True)
    try:
        worker = Worker(pipe)
        worker.initialize()
        worker.run()
        return 0
    except Exception as error:
        traceback.print_exc(file=sys.stderr)
        sys.stderr.flush()
        try:
            pipe.send(Frame(MessageType.ERROR, 0, str(error).encode("utf-8")[:4096]))
        except Exception:
            pass
        return 1
    finally:
        pipe.close()


if __name__ == "__main__":
    sys.exit(main())
