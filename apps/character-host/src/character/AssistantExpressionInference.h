#pragma once

#include "character/CharacterExpression.h"

#include <string_view>

// A conservative local cue matcher for the reply, with neutral fallback.
// It does not infer the user's feelings or require another model request.
[[nodiscard]] CharacterExpression InferAssistantExpression(
    std::wstring_view assistantText) noexcept;
