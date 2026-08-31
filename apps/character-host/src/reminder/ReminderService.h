#pragma once

#include "chat/ChatClient.h"
#include "reminder/ReminderItem.h"

#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class ReminderService final
{
public:
    void SetStorePath(std::filesystem::path path);
    void Load() noexcept;

    [[nodiscard]] static bool IsCandidate(std::wstring_view userMessage) noexcept;
    [[nodiscard]] std::wstring ProcessCandidate(
        const std::wstring& userMessage,
        const ChatRequestOptions& requestOptions) noexcept;

    [[nodiscard]] std::optional<ReminderItem> GetDueCandidate(
        std::uint64_t nowFileTime) noexcept;
    [[nodiscard]] bool MarkDelivered(std::uint64_t id) noexcept;

private:
    std::filesystem::path storePath_;
    std::vector<ReminderItem> reminders_;
    std::uint64_t nextId_ = 1;
    mutable std::mutex remindersMutex_;
    std::mutex mutationMutex_;
};
