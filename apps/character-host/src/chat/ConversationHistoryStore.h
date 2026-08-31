#pragma once

#include "chat/ChatClient.h"

#include <cstddef>
#include <filesystem>
#include <vector>

class ConversationHistoryStore final
{
public:
    static constexpr std::size_t MaximumMessages = 20;

    static std::filesystem::path GetHistoryPath(
        const std::filesystem::path& executableDirectory);

    void SetPath(std::filesystem::path path);
    [[nodiscard]] std::vector<ChatMessage> Load() const noexcept;
    [[nodiscard]] bool Save(
        const std::vector<ChatMessage>& messages) const noexcept;

private:
    std::filesystem::path path_;
};
