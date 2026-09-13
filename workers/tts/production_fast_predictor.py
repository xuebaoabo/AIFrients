"""Production adapter for the verified Predictor's unpadded generation loop."""

from __future__ import annotations

import threading
from typing import Any


class UnpaddedFastCodePredictorPatch:
    """Avoid checking the known full mask on the GPU at every Predictor step."""

    def __init__(
        self,
        predictor: Any,
        *,
        num_code_groups: int,
        verified_patch_type: type[Any],
    ) -> None:
        self._predictor = predictor
        self._patch = verified_patch_type(predictor, num_code_groups=num_code_groups)
        self._verified_generate = self._patch.generate
        self._original_forward = predictor.forward
        self._generation_scope = threading.local()
        self._patch.generate = self._generate

    @property
    def enabled(self) -> bool:
        return self._patch.enabled

    def enable(self) -> None:
        self._patch.enable()
        self._predictor.forward = self._predictor_forward

    def disable(self) -> None:
        self._patch.disable()
        self._predictor.forward = self._original_forward

    def _generate(self, *args: Any, **kwargs: Any) -> Any:
        previous = getattr(self._generation_scope, "unpadded", False)
        self._generation_scope.unpadded = self.enabled
        try:
            return self._verified_generate(*args, **kwargs)
        finally:
            self._generation_scope.unpadded = previous

    def _predictor_forward(self, *args: Any, **kwargs: Any) -> Any:
        if (
            self.enabled
            and getattr(self._generation_scope, "unpadded", False)
            and not args
            and "attention_mask" in kwargs
        ):
            # The verified fixed-step loop constructs this all-one mask itself
            # and passes positions explicitly. None preserves causal attention
            # while avoiding Transformers' padding_mask.all() GPU synchronization.
            # Other forward calls, including other threads, retain their mask.
            kwargs["attention_mask"] = None
        return self._original_forward(*args, **kwargs)
