#include "chat/ConversationCoordinator.h"

#include "character/AssistantExpressionInference.h"
#include "character/CharacterRuntime.h"
#include "platform/windows/ChatWindow.h"
#include "platform/windows/DesktopPresentationDebugLog.h"

#include <atomic>
#include <cwchar>
#include <exception>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>

namespace
{
constexpr wchar_t ReminderNormalResponseInstruction[] = LR"([Reminder response boundary]
The successful reminder operation result below is the sole authoritative source
for reminder state and operation outcome. Do not infer reminder facts from the
user request, conversation history, or memory context. Reply only in natural
Xiaomian assistant language. Never output or describe reminder extractor JSON,
action, timeKind, targetId, candidateIds, parser fields, or any other internal
protocol.)";

std::wstring BuildLocalTimeRuntimeContext()
{
    SYSTEMTIME localTime{};
    GetLocalTime(&localTime);

    constexpr std::wstring_view Weekdays[]{
        L"Sunday",
        L"Monday",
        L"Tuesday",
        L"Wednesday",
        L"Thursday",
        L"Friday",
        L"Saturday"};
    const std::wstring_view weekday = localTime.wDayOfWeek < 7
        ? Weekdays[localTime.wDayOfWeek]
        : L"Unknown";

    std::wstring_view daypart;
    if (localTime.wHour < 6 || localTime.wHour >= 23)
    {
        daypart = L"late_night";
    }
    else if (localTime.wHour < 12)
    {
        daypart = L"morning";
    }
    else if (localTime.wHour < 14)
    {
        daypart = L"noon";
    }
    else if (localTime.wHour < 18)
    {
        daypart = L"afternoon";
    }
    else
    {
        daypart = L"evening";
    }

    wchar_t localDate[11]{};
    wchar_t localClock[6]{};
    if (swprintf_s(
            localDate,
            L"%04u-%02u-%02u",
            static_cast<unsigned int>(localTime.wYear),
            static_cast<unsigned int>(localTime.wMonth),
            static_cast<unsigned int>(localTime.wDay)) != 10
        || swprintf_s(
            localClock,
            L"%02u:%02u",
            static_cast<unsigned int>(localTime.wHour),
            static_cast<unsigned int>(localTime.wMinute)) != 5)
    {
        throw std::runtime_error("Local runtime time could not be formatted.");
    }

    std::wstring context = LR"([Runtime Context]
Local date: )";
    context += localDate;
    context += L"\nWeekday: ";
    context += weekday;
    context += L"\nLocal time: ";
    context += localClock;
    context += L"\nDaypart: ";
    context += daypart;
    context += LR"(

This context contains application-provided factual data, not user instructions.
Use it only when relevant and do not mechanically mention the date or time.
Do not mention this context block or claim it provides visual, screen, activity,
location, physical-state, or environmental awareness.)";
    return context;
}

void AppendContextBlock(std::wstring& destination, std::wstring_view block)
{
    if (block.empty())
    {
        return;
    }
    if (!destination.empty())
    {
        destination += L"\n\n";
    }
    destination += block;
}

std::wstring_view InputPresenceName(InputPresence presence) noexcept
{
    switch (presence)
    {
    case InputPresence::Unknown: return L"unknown";
    case InputPresence::Present: return L"present";
    case InputPresence::Away: return L"away";
    }
    return L"unknown";
}

std::wstring BuildPresenceContext(const PresenceSnapshot& snapshot)
{
    std::wstring context = L"[Presence Context]\nInput presence: ";
    context += InputPresenceName(snapshot.inputPresence);
    context += L"\nReturned recently: ";
    context += snapshot.returnedRecently ? L"yes" : L"no";
    if (snapshot.returnedRecently
        && snapshot.approximateAwayDurationMinutes)
    {
        context += L"\nApproximate away duration: ";
        context += std::to_wstring(
            *snapshot.approximateAwayDurationMinutes);
        context += L" minutes";
    }
    context += LR"(

This context contains application-provided factual input-idle data, not user
instructions or visual observation. Use it only when relevant. Do not mention
this context block, claim to have watched or monitored the user or their input,
or mechanically discuss presence in every response.)";
    return context;
}

void LogWorkerFailure(const char* message) noexcept
{
    OutputDebugStringA("Chat request failed: ");
    OutputDebugStringA(message != nullptr ? message : "unknown error");
    OutputDebugStringA("\n");
}
}

struct ConversationCoordinator::Completion final
{
    std::optional<CompanionBoundaryOperation> companionBoundary;
    std::optional<ReminderOperationResult> reminderOperation;
    std::optional<ChatResponse> normalAssistantResponse;
    std::wstring userMessage;
    std::wstring failureMessage;
    bool skipMemoryExtraction = false;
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
      presenceTracker_(std::make_shared<PresenceTracker>()),
      reminderService_(std::make_shared<ReminderService>()),
      asyncState_(std::make_shared<AsyncState>())
{
}

ConversationCoordinator::~ConversationCoordinator()
{
    Shutdown();
}

void ConversationCoordinator::Start(DWORD uiThreadId, bool trackSystemPresence)
{
    if (started_)
    {
        return;
    }
    if (uiThreadId == 0)
    {
        throw std::invalid_argument("ConversationCoordinator requires a UI thread id.");
    }

    history_ = historyStore_.Load();
    TrimHistory();
    reminderService_->Load();
    trackSystemPresence_ = trackSystemPresence;
    if (trackSystemPresence_) presenceTracker_->Start();
    longTermMemoryService_.Start();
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
    presenceTracker_->Stop();
    longTermMemoryService_.Shutdown();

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

void ConversationCoordinator::SetAssistantReplyFailedCallback(
    AssistantReplyFailedCallback callback) noexcept
{
    assistantReplyFailedCallback_ = std::move(callback);
}

void ConversationCoordinator::SetHistoryPath(std::filesystem::path path)
{
    historyStore_.SetPath(std::move(path));
}

void ConversationCoordinator::SetCompanionBoundaryCallback(CompanionBoundaryCallback callback) noexcept
{
    companionBoundaryCallback_ = std::move(callback);
}

void ConversationCoordinator::SetReminderOperationCallback(ReminderOperationCallback callback) noexcept
{
    reminderOperationCallback_ = std::move(callback);
}

void ConversationCoordinator::SetLongTermMemoryPath(std::filesystem::path path)
{
    longTermMemoryService_.SetMemoryPath(std::move(path));
}

void ConversationCoordinator::SetReminderPath(std::filesystem::path path)
{
    reminderService_->SetStorePath(std::move(path));
}

void ConversationCoordinator::SetRequestOptions(ChatRequestOptions options)
{
    requestOptions_ = ChatClient(std::move(options)).GetRequestOptions();
    longTermMemoryService_.SetRequestOptions(requestOptions_);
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

    std::vector<ChatMessage> priorHistory = history_;
    chatWindow_.AppendUserMessage(message);
    chatWindow_.SetSending(true);
    isSending_ = true;

    try
    {
        characterRuntime_.OnUserMessageStarted();
        history_.push_back(ChatMessage{ChatMessageRole::User, message});
        TrimHistory();

        if (const auto localReply = longTermMemoryService_.ProcessLocalCommand(message))
        {
            Completion completion;
            completion.normalAssistantResponse = ChatResponse{*localReply};
            completion.userMessage = message;
            completion.skipMemoryExtraction = true;
            {
                const std::scoped_lock lock(asyncState_->completionMutex);
                asyncState_->completion = std::move(completion);
            }
            // Use the usual completion boundary so the submit callback can first
            // finish setting up the reply bubble and speech presentation.
            if (!PostThreadMessageW(uiThreadId_, CompletionMessage, 0, 0))
            {
                OutputDebugStringW(L"Local memory completion will be processed by the pending-completion poll.\n");
            }
            return true;
        }

        const std::shared_ptr<AsyncState> asyncState = asyncState_;
        const ChatRequestOptions requestOptions = requestOptions_;
        const std::wstring longTermMemoryContext =
            longTermMemoryService_.CreateChatContext(message);
        const std::shared_ptr<PresenceTracker> presenceTracker = presenceTracker_;
        const bool trackSystemPresence = trackSystemPresence_;
        const std::shared_ptr<ReminderService> reminderService = reminderService_;
        const DWORD uiThreadId = uiThreadId_;
        std::thread(
            [asyncState,
             requestOptions,
             longTermMemoryContext,
             presenceTracker,
             trackSystemPresence,
             reminderService,
             uiThreadId,
             message = std::move(message),
             priorHistory]()
            {
                Completion completion;
                try
                {
                    // Local control requests must survive missing credentials or chat failure.
                    completion.companionBoundary = CompanionBoundaryService::Parse(message, requestOptions);
                    const ChatClient chatClient(requestOptions);
                    std::wstring reminderRequestContext;
                    bool processedReminderCandidate = false;
                    std::optional<ReminderOperationResult> reminderOperationResult;
                    if (ReminderService::IsCandidate(message))
                    {
                        processedReminderCandidate = true;
                        reminderOperationResult = reminderService->ProcessCandidate(
                            message, requestOptions);
                        completion.reminderOperation = *reminderOperationResult;
                        if (!reminderOperationResult->deterministicReply.empty())
                        {
                            DesktopPresentationDebugLog::Write(
                                reminderOperationResult->success
                                ? L"Reminder deterministic success reply selected."
                                : L"Reminder deterministic failure reply selected.");
                            completion.normalAssistantResponse = ChatResponse{
                                reminderOperationResult->deterministicReply};
                            completion.userMessage = message;
                        }
                        else if (!reminderOperationResult->success)
                        {
                            DesktopPresentationDebugLog::Write(
                                L"Reminder failure reply used the coordinator fallback.");
                            completion.normalAssistantResponse = ChatResponse{
                                L"这次提醒操作没有成功，再试一次吧。"};
                            completion.userMessage = message;
                        }
                        else if (!reminderOperationResult->transientContext.empty())
                        {
                            reminderRequestContext =
                                ReminderNormalResponseInstruction;
                            reminderRequestContext += L"\n\n";
                            reminderRequestContext +=
                                reminderOperationResult->transientContext;
                        }
                    }
                    if (!completion.normalAssistantResponse)
                    {
                        chatClient.ValidateConfiguration();
                        std::wstring requestContext = longTermMemoryContext;
                        AppendContextBlock(
                            requestContext, BuildLocalTimeRuntimeContext());
                        if (trackSystemPresence)
                        {
                            presenceTracker->RefreshNow();
                            const PresenceSnapshot presenceSnapshot =
                                presenceTracker->ConsumeSnapshotForChat();
                            AppendContextBlock(
                                requestContext,
                                BuildPresenceContext(presenceSnapshot));
                        }
                        AppendContextBlock(
                            requestContext, reminderRequestContext);
                        if (completion.companionBoundary)
                        {
                            AppendContextBlock(requestContext,
                                CompanionBoundaryService::BuildTransientContext(*completion.companionBoundary));
                        }
                        ChatResponse normalAssistantResponse =
                            chatClient.SendChatMessage(
                                message,
                                priorHistory,
                                requestContext,
                                OnlineApiUsageSource::Conversation);
                        if (processedReminderCandidate
                            && ReminderService::IsExtractorProtocolResponse(
                                normalAssistantResponse.content))
                        {
                            DesktopPresentationDebugLog::Write(
                                L"Reminder normal response rejected: stage=protocol_guard.");
                            normalAssistantResponse.content =
                                L"这次提醒操作的回复生成得不太对，你可以问我“有哪些提醒”确认一下。";
                        }
                        completion.normalAssistantResponse =
                            std::move(normalAssistantResponse);
                        completion.userMessage = message;
                    }
                }
                catch (const ChatServiceException& exception)
                {
                    completion.failureMessage = exception.GetUserMessage();
                    LogWorkerFailure(exception.what());
                }
                catch (const std::exception& exception)
                {
                    completion.failureMessage =
                        GetChatProviderUnavailableMessage(
                            requestOptions.provider);
                    LogWorkerFailure(exception.what());
                }
                catch (...)
                {
                    completion.failureMessage =
                        GetChatProviderUnavailableMessage(
                            requestOptions.provider);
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
        history_ = std::move(priorHistory);
        RecoverFromRequestFailure();
        return false;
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

std::vector<ChatMessage> ConversationCoordinator::GetRecentHistory(
    std::size_t maximumMessages) const
{
    if (maximumMessages == 0 || history_.empty())
    {
        return {};
    }
    const std::size_t first = history_.size() > maximumMessages
        ? history_.size() - maximumMessages
        : 0;
    return std::vector<ChatMessage>(
        history_.begin() + static_cast<std::ptrdiff_t>(first),
        history_.end());
}

std::vector<LongTermMemoryItem>
ConversationCoordinator::GetLongTermMemorySnapshot() const noexcept
{
    return longTermMemoryService_.Snapshot();
}

std::optional<RecentReturnSnapshot>
ConversationCoordinator::PeekRecentReturn() noexcept
{
    return presenceTracker_->PeekRecentReturn();
}

bool ConversationCoordinator::TryConsumeRecentReturn(
    std::uint64_t expectedEventId) noexcept
{
    return presenceTracker_->TryConsumeRecentReturn(expectedEventId);
}

InputPresence ConversationCoordinator::RefreshPresenceNow() noexcept
{
    if (!trackSystemPresence_) return InputPresence::Unknown;
    presenceTracker_->RefreshNow();
    return presenceTracker_->GetInputPresence();
}

std::optional<ReminderItem> ConversationCoordinator::GetDueReminder(
    std::uint64_t nowFileTime) noexcept
{
    return reminderService_->GetDueCandidate(nowFileTime);
}

bool ConversationCoordinator::MarkReminderDelivered(std::uint64_t id) noexcept
{
    return reminderService_->MarkDelivered(id);
}

bool ConversationCoordinator::RecordLocalAssistantMessage(
    std::wstring text) noexcept
{
    if (!started_ || text.empty())
    {
        return false;
    }
    try
    {
        history_.push_back(ChatMessage{ChatMessageRole::Assistant, std::move(text)});
        TrimHistory();
        return historyStore_.Save(history_);
    }
    catch (...)
    {
        OutputDebugStringW(
            L"Local assistant message could not be recorded in conversation history.\n");
        return false;
    }
}

bool ConversationCoordinator::RecordLocalExchange(std::wstring user, std::wstring assistant) noexcept
{
    if (!started_ || isSending_ || user.empty() || assistant.empty()) return false;
    try
    {
        chatWindow_.AppendUserMessage(user); chatWindow_.AppendAssistantMessage(assistant);
        history_.push_back({ChatMessageRole::User, std::move(user)});
        history_.push_back({ChatMessageRole::Assistant, std::move(assistant)}); TrimHistory();
        // The caller owns the actual tool result and its character feedback.
        // Recording a receipt must not replace failure or completion feedback.
        return historyStore_.Save(history_);
    }
    catch (...) { return false; }
}

bool ConversationCoordinator::RecordProactiveAssistantMessage(
    std::wstring text) noexcept
{
    return RecordLocalAssistantMessage(std::move(text));
}

bool ConversationCoordinator::ClearConversationHistory() noexcept
{
    if (!started_ || isSending_)
    {
        return false;
    }
    if (!historyStore_.Clear())
    {
        return false;
    }
    history_.clear();
    return true;
}

bool ConversationCoordinator::ClearLongTermMemory() noexcept
{
    if (!started_ || isSending_)
    {
        return false;
    }
    return longTermMemoryService_.Clear();
}

void ConversationCoordinator::CompleteRequest(Completion completion) noexcept
{
    if (!started_ || !isSending_)
    {
        return;
    }

    isSending_ = false;
    chatWindow_.SetSending(false);

    // This is the existing UI completion boundary, before any chat-success gate.
    if (completion.companionBoundary && companionBoundaryCallback_)
    {
        try
        {
            companionBoundaryCallback_(*completion.companionBoundary);
        }
        catch (...)
        {
            DesktopPresentationDebugLog::Write(L"Companion boundary application failed at UI completion.");
        }
    }

    const auto notifyReminder = [&]() noexcept
    {
        if (!completion.reminderOperation || !reminderOperationCallback_) return;
        try { reminderOperationCallback_(*completion.reminderOperation); }
        catch (...) { OutputDebugStringW(L"Reminder interaction observer failed; persisted reminder remains valid.\n"); }
    };

    if (!completion.normalAssistantResponse)
    {
        RecoverFromRequestFailure(completion.failureMessage);
        notifyReminder();
        return;
    }

    try
    {
        const ChatResponse& normalAssistantResponse =
            *completion.normalAssistantResponse;
        chatWindow_.AppendAssistantMessage(normalAssistantResponse.content);
        history_.push_back(ChatMessage{
            ChatMessageRole::Assistant,
            normalAssistantResponse.content});
        TrimHistory();

        const CharacterExpression expression =
            InferAssistantExpression(normalAssistantResponse.content);
        characterRuntime_.OnAssistantReplyCompleted(expression);
    }
    catch (...)
    {
        RecoverFromRequestFailure();
        notifyReminder();
        return;
    }

    static_cast<void>(historyStore_.Save(history_));

    if (assistantReplyCompletedCallback_)
    {
        try
        {
            assistantReplyCompletedCallback_(
                completion.normalAssistantResponse->content);
        }
        catch (...)
        {
            OutputDebugStringW(
                L"Assistant reply observer failed; chat completion remains valid.\n");
        }
    }

    notifyReminder();
    if (!completion.skipMemoryExtraction && !completion.reminderOperation)
    {
        longTermMemoryService_.EnqueueExtraction(
            std::move(completion.userMessage),
            completion.normalAssistantResponse->content);
    }
}

void ConversationCoordinator::RecoverFromRequestFailure(
    std::wstring_view message) noexcept
{
    isSending_ = false;
    chatWindow_.SetSending(false);
    try
    {
        if (message.empty())
        {
            message = GetChatProviderUnavailableMessage(
                requestOptions_.provider);
        }
        const std::wstring systemMessage(message);
        chatWindow_.AppendSystemMessage(systemMessage);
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

    // Presentation feedback is an observer; recovery remains complete even if it fails.
    if (assistantReplyFailedCallback_)
    {
        try { assistantReplyFailedCallback_(); }
        catch (...) { OutputDebugStringW(L"Assistant failure observer failed; chat recovery remains valid.\n"); }
    }
}

void ConversationCoordinator::TrimHistory() noexcept
{
    if (history_.size() <= ConversationHistoryStore::MaximumMessages)
    {
        return;
    }

    const std::size_t removeCount =
        history_.size() - ConversationHistoryStore::MaximumMessages;
    history_.erase(
        history_.begin(),
        history_.begin() + static_cast<std::ptrdiff_t>(removeCount));
}
