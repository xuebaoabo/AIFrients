#pragma once

#include <optional>
#include <string>
#include <string_view>

class DialogueCredentialStore final
{
public:
    [[nodiscard]] static bool HasDeepSeekApiKey() noexcept;
    [[nodiscard]] static std::optional<std::wstring> ReadDeepSeekApiKey();
    [[nodiscard]] static bool WriteDeepSeekApiKey(std::wstring_view apiKey) noexcept;
    [[nodiscard]] static bool DeleteDeepSeekApiKey() noexcept;
};
