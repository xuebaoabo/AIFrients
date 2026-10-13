#pragma once

#include "chat/ChatClient.h"
#include "chat/ConversationHistoryStore.h"
#include "context/PresenceTracker.h"
#include "memory/LongTermMemoryService.h"
#include "proactive/CompanionBoundaryService.h"
#include "reminder/ReminderItem.h"
#include "reminder/ReminderService.h"

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

class CharacterRuntime;
class ChatWindow;

class ConversationCoordinator final
{
public:
    using AssistantReplyCompletedCallback = std::function<void(std::wstring_view)>;
    using AssistantReplyFailedCallback = std::function<void()>;
    using CompanionBoundaryCallback = std::function<void(const CompanionBoundaryOperation&)>;
    using ReminderOperationCallback = std::function<void(const ReminderOperationResult&)>;

    static constexpr UINT CompletionMessage = WM_APP + 0x120;

    ConversationCoordinator(
        CharacterRuntime& characterRuntime,
        ChatWindow& chatWindow);
    ~ConversationCoordinator();

    ConversationCoordinator(const ConversationCoordinator&) = delete;
    ConversationCoordinator& operator=(const ConversationCoordinator&) = delete;

    void Start(DWORD uiThreadId, bool trackSystemPresence = true);
    void Shutdown() noexcept;
    void SetAssistantReplyCompletedCallback(
        AssistantReplyCompletedCallback callback) noexcept;
    void SetAssistantReplyFailedCallback(AssistantReplyFailedCallback callback) noexcept;
    void SetCompanionBoundaryCallback(CompanionBoundaryCallback callback) noexcept;
    void SetReminderOperationCallback(ReminderOperationCallback callback) noexcept;
    void SetHistoryPath(std::filesystem::path path);
    void SetLongTermMemoryPath(std::filesystem::path path);
    void SetReminderPath(std::filesystem::path path);
    void SetRequestOptions(ChatRequestOptions options);
    [[nodiscard]] ChatRequestOptions GetRequestOptions() const;
    [[nodiscard]] bool SubmitUserMessage(std::wstring message);
    [[nodiscard]] bool HandleThreadMessage(const MSG& message) noexcept;
    void ProcessPendingCompletion() noexcept;
    [[nodiscard]] bool IsSending() const noexcept;
    [[nodiscard]] StoreLoadStatus GetHistoryLoadStatus() const noexcept
    {
        return historyStore_.GetLastLoadStatus();
    }
    [[nodiscard]] StoreLoadStatus GetMemoryLoadStatus() const noexcept
    {
        return longTermMemoryService_.GetLastLoadStatus();
    }
    [[nodiscard]] StoreLoadStatus GetReminderLoadStatus() const
    {
        return reminderService_ ? reminderService_->GetLastLoadStatus()
                                : StoreLoadStatus::NotLoaded;
    }
    [[nodiscard]] std::vector<ChatMessage> GetRecentHistory(
        std::size_t maximumMessages) const;
    [[nodiscard]] std::vector<LongTermMemoryItem> GetLongTermMemorySnapshot() const noexcept;
    [[nodiscard]] std::optional<RecentReturnSnapshot>
        PeekRecentReturn() noexcept;
    [[nodiscard]] bool TryConsumeRecentReturn(
        std::uint64_t expectedEventId) noexcept;
    [[nodiscard]] InputPresence RefreshPresenceNow() noexcept;
    [[nodiscard]] std::optional<ReminderItem> GetDueReminder(
        std::uint64_t nowFileTime) noexcept;
    [[nodiscard]] bool MarkReminderDelivered(std::uint64_t id) noexcept;
    [[nodiscard]] ReminderService& GetReminderService() noexcept { return *reminderService_; }
    [[nodiscard]] bool RecordLocalAssistantMessage(std::wstring text) noexcept;
    // Records the visible receipt; the return value reports history persistence,
    // independently of the tool outcome. Character feedback remains with the caller.
    [[nodiscard]] bool RecordLocalExchange(std::wstring user, std::wstring assistant) noexcept;
    [[nodiscard]] bool RecordProactiveAssistantMessage(std::wstring text) noexcept;
    [[nodiscard]] bool ClearConversationHistory() noexcept;
    [[nodiscard]] bool ClearLongTermMemory() noexcept;

private:
    struct AsyncState;
    struct Completion;

    void CompleteRequest(Completion completion) noexcept;
    void RecoverFromRequestFailure(std::wstring_view message = {}) noexcept;
    void TrimHistory() noexcept;

    CharacterRuntime& characterRuntime_;
    ChatWindow& chatWindow_;
    ChatRequestOptions requestOptions_;
    ConversationHistoryStore historyStore_;
    LongTermMemoryService longTermMemoryService_;
    std::shared_ptr<PresenceTracker> presenceTracker_;
    std::shared_ptr<ReminderService> reminderService_;
    std::shared_ptr<AsyncState> asyncState_;
    std::vector<ChatMessage> history_;
    DWORD uiThreadId_ = 0;
    bool isSending_ = false;
    bool started_ = false;
    bool trackSystemPresence_ = false;
    AssistantReplyCompletedCallback assistantReplyCompletedCallback_;
    AssistantReplyFailedCallback assistantReplyFailedCallback_;
    CompanionBoundaryCallback companionBoundaryCallback_;
    ReminderOperationCallback reminderOperationCallback_;
};
