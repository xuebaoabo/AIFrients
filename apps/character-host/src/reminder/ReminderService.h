#pragma once

#include "chat/ChatClient.h"
#include "data/StoreLoadStatus.h"
#include "reminder/ReminderItem.h"

#include <cstddef>
#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

enum class ReminderOperation
{
    Unknown,
    Create,
    List,
    CancelLatest,
    CancelAll,
    CancelSpecific,
    Reschedule,
    Ambiguous,
    None
};

enum class ReminderOperationFailure
{
    None,
    ExtractionFailed,
    ValidationFailed,
    Unsupported,
    AmbiguousTarget,
    TargetUnavailable,
    InvalidTime,
    PastTime,
    CapacityReached,
    IdExhausted,
    StoreSaveFailed,
    InternalFailure,
    EditConflict
};

struct ReminderOperationResult final
{
    ReminderOperation operation = ReminderOperation::Unknown;
    bool executed = false;
    bool success = false;
    ReminderOperationFailure failure = ReminderOperationFailure::None;
    std::optional<std::uint64_t> reminderId;
    std::optional<std::uint64_t> dueAtFileTime;
    std::size_t affectedCount = 0;
    std::vector<ReminderItem> pendingSnapshot;
    std::wstring transientContext;
    std::wstring deterministicReply;
};

class ReminderService final
{
public:
    void SetStorePath(std::filesystem::path path);
    void Load() noexcept;
    [[nodiscard]] StoreLoadStatus GetLastLoadStatus() const
    {
        const std::scoped_lock lock(remindersMutex_);
        return lastLoadStatus_;
    }

    [[nodiscard]] static bool IsCandidate(std::wstring_view userMessage) noexcept;
    [[nodiscard]] static bool IsExtractorProtocolResponse(
        std::wstring_view response) noexcept;
    [[nodiscard]] ReminderOperationResult ProcessCandidate(
        const std::wstring& userMessage,
        const ChatRequestOptions& requestOptions) noexcept;
    [[nodiscard]] std::vector<ReminderItem> GetPendingSnapshot() const;
    // Explicit local actions from the floating page; no model request is needed.
    [[nodiscard]] ReminderOperationResult CreateDirect(std::wstring_view text,
        std::uint64_t dueAtFileTime, const std::vector<LocalAttachment>* attachments = nullptr) noexcept;
    [[nodiscard]] ReminderOperationResult RescheduleDirect(std::uint64_t id,
        std::uint64_t dueAtFileTime) noexcept;
    [[nodiscard]] ReminderOperationResult UpdateDirect(std::uint64_t id, std::wstring_view text,
        std::uint64_t dueAtFileTime, const std::vector<LocalAttachment>* attachments = nullptr) noexcept;
    // Compare and commit under the same mutation lock. The baseline belongs to
    // this service instance; it does not arbitrate independent store writers.
    [[nodiscard]] ReminderOperationResult UpdateDirectIfUnchanged(std::uint64_t id,
        std::wstring_view text, std::uint64_t dueAtFileTime,
        std::wstring_view expectedText, std::uint64_t expectedDueAtFileTime,
        const std::vector<LocalAttachment>* attachments = nullptr,
        const std::vector<LocalAttachment>* expectedAttachments = nullptr) noexcept;
    [[nodiscard]] ReminderOperationResult CancelDirectIfUnchanged(std::uint64_t id,
        std::wstring_view expectedText, std::uint64_t expectedDueAtFileTime,
        const std::vector<LocalAttachment>* expectedAttachments = nullptr) noexcept;
    [[nodiscard]] ReminderOperationResult CancelDirect(std::uint64_t id) noexcept;

    [[nodiscard]] std::optional<ReminderItem> GetDueCandidate(
        std::uint64_t nowFileTime) noexcept;
    [[nodiscard]] bool MarkDelivered(std::uint64_t id) noexcept;

private:
    [[nodiscard]] ReminderOperationResult ApplyDirect(ReminderOperation operation,
        std::uint64_t id, std::wstring_view text, std::uint64_t dueAtFileTime, bool updateText = false,
        std::wstring_view expectedText = {},
        std::optional<std::uint64_t> expectedDueAtFileTime = std::nullopt,
        const std::vector<LocalAttachment>* attachments = nullptr,
        const std::vector<LocalAttachment>* expectedAttachments = nullptr) noexcept;
    [[nodiscard]] bool SaveAndCommitPendingCandidate(
        std::vector<ReminderItem>& candidate,
        std::wstring_view operation,
        std::optional<std::uint64_t> committedNextId = std::nullopt);

    std::filesystem::path storePath_;
    StoreLoadStatus lastLoadStatus_ = StoreLoadStatus::NotLoaded;
    std::vector<ReminderItem> reminders_;
    // Numbered chat commands refer only to the last page/search page shown in chat.
    // A missing target must not silently become the next item after delivery.
    std::optional<std::vector<std::uint64_t>> lastListedInventoryIds_;
    std::uint64_t nextId_ = 1;
    mutable std::mutex remindersMutex_;
    std::mutex mutationMutex_;
};
