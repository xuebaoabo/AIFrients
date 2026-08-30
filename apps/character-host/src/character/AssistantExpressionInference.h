#pragma once

#include "character/CharacterExpression.h"

#include <string_view>

[[nodiscard]] CharacterExpression InferAssistantExpression(
    std::wstring_view assistantText) noexcept;
