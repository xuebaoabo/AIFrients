#include "chat/ConversationCoordinator.h"

#include "character/AssistantExpressionInference.h"
#include "character/CharacterRuntime.h"
#include "platform/windows/ChatWindow.h"

#include <atomic>
#include <exception>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace
{
constexpr std::size_t MaximumHistoryMessages = 20;
constexpr wchar_t BackendUnavailableMessage[] = L"无法连接到本地 Ollama 服务。";

void LogWorkerFailure(const char* message) noexcept
{
    OutputDebugStringA("Chat request failed: ");
    OutputDebugStringA(message != nullptr ? message : "unknown error");
    OutputDebugStringA("\n");
}
}

struct ConversationCoordinator::Completion final
{
    std::optional<ChatResponse> response;
};

struct ConversationCoordinator::AsyncState final
{
    std::mutex completionMutex;
    std::optional<Completion> completion;
    std::atomic_bool acceptsCompletions = false;
};

ConversationCoordinator::ConversationCoordinator(
    CharacterRuntime& characterRuntime,
    ChatWindow& chatWindow)
    : characterRuntime_(characterRuntime),
      chatWindow_(chatWindow),
      asyncState_(std::make_shared<AsyncState>())
{
}

ConversationCoordinator::~ConversationCoordinator()
{
    Shutdown();
}

void ConversationCoordinator::Start(DWORD uiThreadId)
{
    if (started_)
    {
        return;
    }
    if (uiThreadId == 0)
    {
        throw std::invalid_argument("ConversationCoordinator requires a UI thread id.");
    }

    uiThreadId_ = uiThreadId;
    asyncState_->acceptsCompletions.store(true, std::memory_order_release);
    started_ = true;
}

void ConversationCoordinator::Shutdown() noexcept
{
    if (!started_)
    {
        return;
    }

    asyncState_->acceptsCompletions.store(false, std::memory_order_release);
    {
        const std::scoped_lock lock(asyncState_->completionMutex);
        asyncState_->completion.reset();
    }

    isSending_ = false;
    chatWindow_.SetSending(false);
    started_ = false;
    uiThreadId_ = 0;
}

void ConversationCoordinator::SetAssistantReplyCompletedCallback(
    AssistantReplyCompletedCallback callback) noexcept
{
    assistantReplyCompletedCallback_ = std::move(callback);
}

void ConversationCoordinator::SetRequestOptions(ChatRequestOptions options)
{
    requestOptions_ = ChatClient(std::move(options)).GetRequestOptions();
}

ChatRequestOptions ConversationCoordinator::GetRequestOptions() const
{
    return requestOptions_;
}

bool ConversationCoordinator::SubmitUserMessage(std::wstring message)
{
    if (!started_ || isSending_ || message.empty())
    {
        return false;
    }

    const std::vector<ChatMessage> priorHistory = history_;
    chatWindow_.AppendUserMessage(message);
    chatWindow_.SetSending(true);
    isSending_ = true;

    try
    {
        characterRuntime_.OnUserMessageStarted();
        history_.push_back(ChatMessage{ChatMessageRole::User, message});
        TrimHistory();

        const std::shared_ptr<AsyncState> asyncState = asyncState_;
        const ChatRequestOptions requestOptions = requestOptions_;
        const DWORD uiThreadId = uiThreadId_;
        std::thread(
            [asyncState, requestOptions, uiThreadId, message = std::move(message), priorHistory]()
            {
                Completion completion;
                try
                {
                    const ChatClient chatClient(requestOptions);
                    completion.response = chatClient.SendChatMessage(message, priorHistory);
                }
                catch (const std::exception& exception)
                {
                    LogWorkerFailure(exception.what());
                }
                catch (...)
                {
                    LogWorkerFailure("unknown error");
                }

                bool shouldPostCompletion = false;
                {
                    const std::scoped_lock lock(asyncState->completionMutex);
                    if (asyncState->acceptsCompletions.load(std::memory_order_acquire))
                    {
                        asyncState->completion = std::move(completion);
                        shouldPostCompletion = true;
                    }
                }

                if (shouldPostCompletion
                    && !PostThreadMessageW(uiThreadId, CompletionMessage, 0, 0))
                {
                    OutputDebugStringW(
                        L"PostThreadMessageW for chat completion failed.\n");
                }
            })
            .detach();
    }
    catch (...)
    {
        RecoverFromRequestFailure();
    }

    return true;
}

bool ConversationCoordinator::HandleThreadMessage(const MSG& message) noexcept
{
    if (message.hwnd != nullptr || message.message != CompletionMessage)
    {
        return false;
    }

    ProcessPendingCompletion();
    return true;
}

void ConversationCoordinator::ProcessPendingCompletion() noexcept
{
    if (!started_)
    {
        return;
    }

    std::optional<Completion> completion;
    {
        const std::scoped_lock lock(asyncState_->completionMutex);
        completion = std::move(asyncState_->completion);
        asyncState_->completion.reset();
    }

    if (completion)
    {
        CompleteRequest(std::move(*completion));
    }
}

bool ConversationCoordinator::IsSending() const noexcept
{
    return isSending_;
}

void ConversationCoordinator::CompleteRequest(Completion completion) noexcept
{
    if (!started_ || !isSending_)
    {
        return;
    }

    isSending_ = false;
    chatWindow_.SetSending(false);

    if (!completion.response)
    {
        RecoverFromRequestFailure();
        return;
    }

    try
    {
        const ChatResponse& response = *completion.response;
        chatWindow_.AppendAssistantMessage(response.content);
        history_.push_back(ChatMessage{ChatMessageRole::Assistant, response.content});
        TrimHistory();

        const CharacterExpression expression =
            InferAssistantExpression(response.content);
        characterRuntime_.OnAssistantReplyCompleted(expression);
    }
    catch (...)
    {
        RecoverFromRequestFailure();
        return;
    }

    if (assistantReplyCompletedCallback_)
    {
        try
        {
            assistantReplyCompletedCallback_(completion.response->content);
        }
        catch (...)
        {
            OutputDebugStringW(
                L"Assistant reply observer failed; chat completion remains valid.\n");
        }
    }
}

void ConversationCoordinator::RecoverFromRequestFailure() noexcept
{
    isSending_ = false;
    chatWindow_.SetSending(false);
    try
    {
        chatWindow_.AppendSystemMessage(BackendUnavailableMessage);
    }
    catch (...)
    {
        OutputDebugStringW(L"ChatWindow could not display a backend error.\n");
    }

    try
    {
        characterRuntime_.OnAssistantReplyFailed();
    }
    catch (...)
    {
        OutputDebugStringW(L"CharacterRuntime failed to recover from a chat error.\n");
    }
}

void ConversationCoordinator::TrimHistory() noexcept
{
    if (history_.size() <= MaximumHistoryMessages)
    {
        return;
    }

    const std::size_t removeCount = history_.size() - MaximumHistoryMessages;
    history_.erase(
        history_.begin(),
        history_.begin() + static_cast<std::ptrdiff_t>(removeCount));
}
