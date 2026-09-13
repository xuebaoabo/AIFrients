"""Sentence cues preserve text and precede their PCM on the worker pipe."""

from __future__ import annotations

import contextlib
import io
from pathlib import Path
import sys
import threading
import time
import unittest
from unittest.mock import Mock


sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from semantic_segmentation import segment_speech_text
from tts_protocol import (
    Frame, GenerationOptions, HEADER, MessageType, VERSION, decode_header, encode_header,
)
from worker_main import Worker


SEGMENT_OPTIONS = dict(
    min_chars=60, target_chars=90, soft_max_chars=120, tail_merge_max_chars=140,
)
GENERATION_OPTIONS = GenerationOptions(
    "fixed", 1234, 0.9, 50, 1.0, 1.05, 0.9, 50, 1.0,
)


class SpeechSentenceTests(unittest.TestCase):
    def test_short_sentences_are_individual_cues(self):
        self.assertEqual(
            segment_speech_text("你好。今天好吗？我们开始吧！", **SEGMENT_OPTIONS),
            ["你好。", "今天好吗？", "我们开始吧！"],
        )

    def test_punctuation_quotes_and_line_breaks_stay_attached(self):
        text = '她说：“你好！”\r\n\r\n 今天好吗？\n再见；好的……结束。'
        parts = segment_speech_text(text, **SEGMENT_OPTIONS)
        self.assertEqual(
            parts,
            ['她说：“你好！”\r\n\r\n ', "今天好吗？\n", "再见；", "好的……", "结束。"],
        )
        self.assertEqual("".join(parts), text)

    def test_decimals_versions_domains_and_abbreviations_are_not_split(self):
        text = "Dr. Wang 使用 v1.2，数值 3.14，网址 example.com。确认了吗？"
        self.assertEqual(
            segment_speech_text(text, **SEGMENT_OPTIONS),
            ["Dr. Wang 使用 v1.2，数值 3.14，网址 example.com。", "确认了吗？"],
        )

    def test_long_sentence_uses_existing_size_limits(self):
        text = "这是一段很长的话" * 40 + "。下一句。"
        parts = segment_speech_text(text, **SEGMENT_OPTIONS)
        self.assertEqual("".join(parts), text)
        self.assertEqual(parts[-1], "下一句。")
        self.assertTrue(all(len(part) <= 140 for part in parts))
        self.assertGreater(len(parts), 2)

    def test_trailing_fragment_and_whitespace_are_preserved(self):
        text = "  你好。 后面没有句号  "
        self.assertEqual(
            segment_speech_text(text, **SEGMENT_OPTIONS),
            ["  你好。 ", "后面没有句号  "],
        )

    def test_speech_text_header_uses_version_three(self):
        frame = Frame(MessageType.SPEECH_TEXT, 7, "你好。".encode("utf-8"))
        encoded = encode_header(frame)
        self.assertEqual(VERSION, 3)
        self.assertEqual(HEADER.unpack(encoded)[1:4], (3, 11, 7))
        self.assertEqual(decode_header(encoded), (MessageType.SPEECH_TEXT, 7, 9, 0, 0, 0))


class SpeechTextWorkerTests(unittest.TestCase):
    def run_worker(self, generate):
        frames = []
        pipe = Mock()
        pipe.send.side_effect = frames.append
        runtime = Mock()
        runtime.generation_log_detail.return_value = "model_kind=fake"
        runtime.generate.side_effect = generate
        worker = Worker(pipe)
        worker._runtime = runtime
        logs = io.StringIO()
        with contextlib.redirect_stderr(logs):
            worker._generate(
                7, "你好。再见。", GENERATION_OPTIONS, threading.Event(), time.perf_counter()
            )
        return frames, runtime, logs.getvalue()

    def test_cues_precede_each_sentences_pcm_and_seed_is_set_once(self):
        def generate(text, options, cancel, emit, on_stage):
            codec = threading.Thread(target=lambda: (emit(b"\0\0"), emit(b"\1\0")))
            codec.start()
            codec.join()

        frames, runtime, logs = self.run_worker(generate)
        self.assertEqual([frame.message_type for frame in frames], [
            MessageType.GENERATION_STARTED,
            MessageType.SPEECH_TEXT, MessageType.PCM, MessageType.PCM,
            MessageType.SPEECH_TEXT, MessageType.PCM, MessageType.PCM,
            MessageType.COMPLETED,
        ])
        cues = [frame.payload.decode("utf-8") for frame in frames if frame.message_type == MessageType.SPEECH_TEXT]
        self.assertEqual(cues, ["你好。", "再见。"])
        self.assertEqual([call.args[0] for call in runtime.generate.call_args_list], cues)
        self.assertTrue(all(frame.request_id == 7 for frame in frames))
        runtime.begin_speak.assert_called_once_with(1234)
        self.assertNotIn("你好", logs)
        self.assertNotIn("再见", logs)

    def test_cancellation_between_sentences_does_not_emit_next_cue(self):
        def generate(text, options, cancel, emit, on_stage):
            emit(b"\0\0")
            cancel.set()

        frames, runtime, _ = self.run_worker(generate)
        self.assertEqual([frame.message_type for frame in frames], [
            MessageType.GENERATION_STARTED, MessageType.SPEECH_TEXT,
            MessageType.PCM, MessageType.CANCELLED,
        ])
        self.assertEqual(runtime.generate.call_count, 1)

    def test_generation_error_does_not_emit_later_sentence_or_log_text(self):
        def generate(text, options, cancel, emit, on_stage):
            raise RuntimeError(f"synthetic failure for {text}")

        frames, runtime, logs = self.run_worker(generate)
        self.assertEqual([frame.message_type for frame in frames], [
            MessageType.GENERATION_STARTED, MessageType.SPEECH_TEXT, MessageType.ERROR,
        ])
        self.assertEqual(runtime.generate.call_count, 1)
        self.assertNotIn("你好", logs)
        self.assertNotIn("你好", frames[-1].payload.decode("utf-8"))


if __name__ == "__main__":
    unittest.main()
