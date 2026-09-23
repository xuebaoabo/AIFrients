#pragma once

#include <optional>
#include <string_view>

// Recognizes only complete, short requests for a desktop-life interaction.
// Returned action ids have static storage; parsing never allocates or sends chat.
[[nodiscard]] std::optional<std::string_view> ParseDesktopLifeRequest(
    std::wstring_view message) noexcept;
