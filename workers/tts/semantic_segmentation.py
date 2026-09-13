"""Natural text segmentation for bounded TTS generations."""

from __future__ import annotations


_STRONG_BOUNDARY_CHARS = frozenset("。！？!?；;.\n\r…")
_WEAK_BOUNDARY_CHARS = frozenset("，,：:、 \t")
_TRAILING_CLOSERS = frozenset("\"'”’」』）》】〕〉）]}")
_ABBREVIATIONS = frozenset(("mr", "mrs", "ms", "dr", "prof", "sr", "jr", "vs", "etc"))


def segment_speech_text(
    text: str,
    *,
    min_chars: int,
    target_chars: int,
    soft_max_chars: int,
    tail_merge_max_chars: int,
) -> list[str]:
    """Keep a display cue and its generated audio on the same sentence boundary."""
    boundaries, _ = _find_boundaries(text)
    sentences: list[str] = []
    start = 0
    for boundary in boundaries:
        if boundary <= start:
            continue
        # Keep spacing/newlines without creating whitespace-only generations.
        while boundary < len(text) and text[boundary].isspace():
            boundary += 1
        if text[start:boundary].strip():
            sentences.append(text[start:boundary])
            start = boundary
    if start < len(text):
        sentences.append(text[start:])
    if not sentences:
        sentences = [text]

    return [
        segment
        for sentence in sentences
        for segment in segment_text(
            sentence,
            min_chars=min_chars,
            target_chars=target_chars,
            soft_max_chars=soft_max_chars,
            tail_merge_max_chars=tail_merge_max_chars,
        )
    ]


def _is_strong_boundary(text: str, index: int) -> bool:
    char = text[index]
    if char not in _STRONG_BOUNDARY_CHARS:
        return False
    if char != ".":
        return True
    before = text[index - 1] if index > 0 else ""
    after = text[index + 1] if index + 1 < len(text) else ""
    if before.isdigit() and after.isdigit():
        return False
    if before.isascii() and before.isalnum() and after.isascii() and after.isalnum():
        return False  # Decimal/version components and dotted names such as example.com.
    token_start = index
    while token_start > 0 and text[token_start - 1].isascii() and text[token_start - 1].isalpha():
        token_start -= 1
    return text[token_start:index].casefold() not in _ABBREVIATIONS


def segment_text(
    text: str,
    *,
    min_chars: int,
    target_chars: int,
    soft_max_chars: int,
    tail_merge_max_chars: int,
) -> list[str]:
    """Split text at natural boundaries without changing any input characters."""
    if not text:
        return [text]
    if not 0 < min_chars <= target_chars <= soft_max_chars:
        raise ValueError("TTS segment lengths must satisfy 0 < min <= target <= max.")
    if tail_merge_max_chars < soft_max_chars:
        raise ValueError("The short-tail merge maximum must not be below soft max.")
    if len(text) <= soft_max_chars:
        return [text]

    strong_boundaries, weak_boundaries = _find_boundaries(text)
    segments: list[str] = []
    start = 0

    while len(text) - start > soft_max_chars:
        remaining = len(text) - start
        if remaining <= tail_merge_max_chars:
            break

        lower = start + min_chars
        upper = start + min(soft_max_chars, remaining - min_chars)
        cut = _choose_boundary(strong_boundaries, lower, upper, start + target_chars)
        if cut is None:
            cut = _choose_boundary(weak_boundaries, lower, upper, start + target_chars)
        if cut is None:
            cut = _safe_hard_cut(text, lower, upper)

        segments.append(text[start:cut])
        start = cut

    segments.append(text[start:])
    return segments


def _find_boundaries(text: str) -> tuple[list[int], list[int]]:
    strong: list[int] = []
    weak: list[int] = []
    index = 0
    while index < len(text):
        char = text[index]
        if _is_strong_boundary(text, index):
            boundary = index + 1
            while boundary < len(text) and _is_strong_boundary(text, boundary):
                boundary += 1
            while boundary < len(text) and text[boundary] in _TRAILING_CLOSERS:
                boundary += 1
            strong.append(boundary)
            index = boundary
            continue
        elif char in _WEAK_BOUNDARY_CHARS:
            weak.append(index + 1)
        index += 1
    return strong, weak


def _choose_boundary(
    boundaries: list[int], lower: int, upper: int, target: int
) -> int | None:
    candidates = (boundary for boundary in boundaries if lower <= boundary <= upper)
    return min(
        candidates,
        key=lambda boundary: (abs(boundary - target), -boundary),
        default=None,
    )


def _safe_hard_cut(text: str, lower: int, upper: int) -> int:
    cut = upper
    if cut >= len(text) or not (
        _is_word_char(text[cut - 1]) and _is_word_char(text[cut])
    ):
        return cut

    for boundary in range(cut - 1, lower - 1, -1):
        if not (_is_word_char(text[boundary - 1]) and _is_word_char(text[boundary])):
            return boundary
    return cut


def _is_word_char(char: str) -> bool:
    return char.isascii() and (char.isalnum() or char == "_")
