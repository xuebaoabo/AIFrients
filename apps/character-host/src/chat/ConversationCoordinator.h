#pragma once

#include "chat/ChatClient.h"

#include <Windows.h>

#include <functional>
#include <memory>
#include <string_view>
#include <vector>

class CharacterRuntime;
class ChatWindow;

class ConversationCoordinator final
{
public:
    using AssistantReplyCompletedCallback = std::function<void(std::wstring_view)>;

    static constexpr UINT CompletionMessage = WM_APP + 0x120;

    ConversationCoordinator(
        CharacterRuntime& characterRuntime,
        ChatWindow& chatWindow);
    ~ConversationCoordinator();

    ConversationCoordinator(const ConversationCoordinator&) = delete;
    ConversationCoordinator& operator=(const ConversationCoordinator&) = delete;

    void Start(DWORD uiThreadId);
    void Shutdown() noexcept;
    void SetAssistantReplyCompletedCallback(
        AssistantReplyCompletedCallback callback) noexcept;
    void SetRequestOptions(ChatRequestOptions options);
    [[nodiscard]] ChatRequestOptions GetRequestOptions() const;
    [[nodiscard]] bool SubmitUserMessage(std::wstring message);
    [[nodiscard]] bool HandleThreadMessage(const MSG& message) noexcept;
    void ProcessPendingCompletion() noexcept;
    [[nodiscard]] bool IsSending() const noexcept;

private:
    struct AsyncState;
    struct Completion;

    void CompleteRequest(Completion completion) noexcept;
    void RecoverFromRequestFailure() noexcept;
    void TrimHistory() noexcept;

    CharacterRuntime& characterRuntime_;
    ChatWindow& chatWindow_;
    ChatRequestOptions requestOptions_;
    std::shared_ptr<AsyncState> asyncState_;
    std::vector<ChatMessage> history_;
    DWORD uiThreadId_ = 0;
    bool isSending_ = false;
    bool started_ = false;
    AssistantReplyCompletedCallback assistantReplyCompletedCallback_;
};
