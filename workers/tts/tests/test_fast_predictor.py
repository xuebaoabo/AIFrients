"""Predictor mask scope contracts without Torch, a model, or an audio device."""

from __future__ import annotations

from pathlib import Path
import sys
import threading
import unittest


WORKER_DIR = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(WORKER_DIR))

from production_fast_predictor import UnpaddedFastCodePredictorPatch


class FakePredictor:
    def __init__(self):
        self.calls = []
        self.output = object()

    def __call__(self, *args, **kwargs):
        return self.forward(*args, **kwargs)

    def forward(self, *args, **kwargs):
        self.calls.append((args, kwargs))
        return self.output

    def generate(self, *, attention_mask):
        return self(attention_mask=attention_mask)


class FakeVerifiedPatch:
    """Use the same generate-to-forward dispatch contract as the external patch."""

    def __init__(self, predictor, num_code_groups):
        if num_code_groups != 16:
            raise ValueError("unsupported code groups")
        self.predictor = predictor
        self._original_generate = predictor.generate
        self.enabled = False
        self.full_mask = object()

    def enable(self):
        if not self.enabled:
            self.predictor.generate = lambda *args, **kwargs: self.generate(*args, **kwargs)
            self.enabled = True

    def disable(self):
        self.predictor.generate = self._original_generate
        self.enabled = False

    def generate(self, *, fail=False, during_generate=None):
        output = self.predictor(attention_mask=self.full_mask, use_cache=True)
        if during_generate is not None:
            during_generate()
        if fail:
            raise RuntimeError("synthetic predictor failure")
        return output


class FastPredictorTests(unittest.TestCase):
    def setUp(self):
        self.predictor = FakePredictor()
        self.original_forward = self.predictor.forward
        self.patch = UnpaddedFastCodePredictorPatch(
            self.predictor, num_code_groups=16, verified_patch_type=FakeVerifiedPatch
        )

    def test_verified_generation_omits_mask_and_preserves_output_and_options(self):
        self.patch.enable()
        self.assertIs(self.predictor.generate(), self.predictor.output)
        self.assertEqual(self.predictor.calls[-1], ((), {"attention_mask": None, "use_cache": True}))

    def test_direct_forward_retains_mask_before_and_after_generation(self):
        mask = object()
        self.predictor(attention_mask=mask)
        self.assertIs(self.predictor.calls[-1][1]["attention_mask"], mask)
        self.patch.enable()
        self.predictor.generate()
        self.predictor(attention_mask=mask)
        self.assertIs(self.predictor.calls[-1][1]["attention_mask"], mask)

    def test_exception_clears_scope(self):
        self.patch.enable()
        with self.assertRaisesRegex(RuntimeError, "synthetic predictor failure"):
            self.predictor.generate(fail=True)
        mask = object()
        self.predictor(attention_mask=mask)
        self.assertIs(self.predictor.calls[-1][1]["attention_mask"], mask)
        self.predictor.generate()
        self.assertIsNone(self.predictor.calls[-1][1]["attention_mask"])

    def test_enable_disable_are_reversible_and_idempotent(self):
        mask = object()
        for _ in range(2):
            self.patch.enable()
            self.patch.enable()
            self.assertTrue(self.patch.enabled)
            self.predictor.generate()
            self.assertIsNone(self.predictor.calls[-1][1]["attention_mask"])
            self.patch.disable()
            self.patch.disable()
            self.assertFalse(self.patch.enabled)
            self.assertEqual(self.predictor.forward, self.original_forward)
            self.predictor.generate(attention_mask=mask)
            self.assertIs(self.predictor.calls[-1][1]["attention_mask"], mask)

    def test_other_thread_retains_mask_during_verified_generation(self):
        mask = object()
        self.patch.enable()
        def forward_on_other_thread():
            thread = threading.Thread(target=lambda: self.predictor(attention_mask=mask))
            thread.start()
            thread.join(timeout=2)
            self.assertFalse(thread.is_alive())
        self.predictor.generate(during_generate=forward_on_other_thread)
        self.assertIsNone(self.predictor.calls[0][1]["attention_mask"])
        self.assertIs(self.predictor.calls[1][1]["attention_mask"], mask)

    def test_disabling_during_generation_preserves_subsequent_mask(self):
        mask = object()
        self.patch.enable()
        def disable_then_forward():
            self.patch.disable()
            self.predictor(attention_mask=mask)
        self.predictor.generate(during_generate=disable_then_forward)
        self.assertIs(self.predictor.calls[-1][1]["attention_mask"], mask)


if __name__ == "__main__":
    unittest.main()
