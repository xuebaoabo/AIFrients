#pragma once

#include "chat/ChatClient.h"
#include "data/StoreLoadStatus.h"

#include <cstddef>
#include <filesystem>
#include <vector>

class ConversationHistoryStore final
{
public:
    static constexpr std::size_t MaximumMessages = 20;

    void SetPath(std::filesystem::path path);
    [[nodiscard]] std::vector<ChatMessage> Load() const noexcept;
    [[nodiscard]] StoreLoadStatus GetLastLoadStatus() const noexcept { return lastLoadStatus_; }
    [[nodiscard]] bool Clear() const noexcept;
    [[nodiscard]] bool Save(
        const std::vector<ChatMessage>& messages) const noexcept;

private:
    std::filesystem::path path_;
    mutable StoreLoadStatus lastLoadStatus_ = StoreLoadStatus::NotLoaded;
};
