#pragma once

#include "chat/ChatClient.h"
#include "memory/LongTermMemoryItem.h"

#include <Windows.h>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

enum class ProactiveTriggerType
{
    Idle,
    ReturnedRecently
};

struct ProactiveGenerationRequest final
{
    std::uint64_t interactionEpoch = 0;
    ProactiveTriggerType triggerType = ProactiveTriggerType::Idle;
    std::optional<std::uint64_t> approximateAwayDurationMinutes;
    ChatRequestOptions requestOptions;
    std::wstring localTimePeriod;
    std::wstring localTimeDetails;
    std::vector<ChatMessage> recentHistory;
    std::vector<LongTermMemoryItem> longTermMemory;
    std::vector<std::wstring> recentProactiveMessages;
};

struct ProactiveGenerationResult final
{
    std::uint64_t interactionEpoch = 0;
    ProactiveTriggerType triggerType = ProactiveTriggerType::Idle;
    std::optional<std::wstring> text;
};

class ProactiveCompanionService final
{
public:
    using CompletionCallback =
        std::function<void(ProactiveGenerationResult result)>;

    static constexpr UINT CompletionMessage = WM_APP + 0x150;
    static constexpr std::size_t MaximumOutputCharacters = 80;

    ProactiveCompanionService() = default;
    ~ProactiveCompanionService();

    ProactiveCompanionService(const ProactiveCompanionService&) = delete;
    ProactiveCompanionService& operator=(const ProactiveCompanionService&) = delete;

    [[nodiscard]] bool Start(DWORD uiThreadId) noexcept;
    void Shutdown() noexcept;
    void SetCompletionCallback(CompletionCallback callback) noexcept;
    [[nodiscard]] bool TryGenerate(ProactiveGenerationRequest request) noexcept;
    void RecordShownMessage(std::wstring text) noexcept;
    [[nodiscard]] bool HandleThreadMessage(const MSG& message) noexcept;
    [[nodiscard]] bool IsGenerationInFlight() const noexcept;

private:
    void WorkerMain() noexcept;
    void ProcessPendingCompletion() noexcept;
    [[nodiscard]] static std::wstring BuildSystemInstruction();
    [[nodiscard]] static std::wstring BuildInput(
        const ProactiveGenerationRequest& request);
    [[nodiscard]] static std::optional<std::wstring> ValidateOutput(
        std::wstring text,
        const std::vector<std::wstring>& recentProactiveMessages) noexcept;

    static constexpr std::size_t MaximumRecentMessages = 3;

    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::optional<ProactiveGenerationRequest> pendingRequest_;
    std::optional<ProactiveGenerationResult> completion_;
    std::deque<std::wstring> recentProactiveMessages_;
    CompletionCallback completionCallback_;
    std::thread worker_;
    DWORD uiThreadId_ = 0;
    bool started_ = false;
    bool stopRequested_ = false;
    bool generationInFlight_ = false;
};
