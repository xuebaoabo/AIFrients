#pragma once

#include "platform/windows/ApplicationPaths.h"

#include <Windows.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

struct TtsWorkerStartOptions final
{
    std::filesystem::path modelDir;
    std::filesystem::path benchmarkDir;
    std::filesystem::path voiceWav;
    std::wstring referenceText;
};

class TtsWorkerClient final
{
public:
    static constexpr UINT EventMessage = WM_APP + 0x130;

    enum class EventType
    {
        Ready,
        GenerationStarted,
        Pcm,
        SpeechText,
        Completed,
        Cancelled,
        Error,
        WorkerStopped,
    };

    struct Event final
    {
        EventType type = EventType::Error;
        std::uint64_t requestId = 0;
        std::vector<std::uint8_t> payload;
        std::string diagnostic;
        std::wstring speechText;
    };

    struct GenerationOptions final
    {
        enum class SeedMode : std::uint32_t
        {
            Fixed = 0,
            Random = 1,
        };

        SeedMode seedMode = SeedMode::Fixed;
        std::uint64_t seed = 0;
        float temperature = 0.0f;
        std::uint32_t topK = 0;
        float topP = 0.0f;
        float repetitionPenalty = 0.0f;
        float subtalkerTemperature = 0.0f;
        std::uint32_t subtalkerTopK = 0;
        float subtalkerTopP = 0.0f;
        std::uint32_t codecChunkFrames = 8;
        std::uint32_t segmentationMinChars = 60;
        std::uint32_t segmentationTargetChars = 90;
        std::uint32_t segmentationSoftMaxChars = 120;
        std::uint32_t segmentationTailMergeMaxChars = 140;
        std::wstring speaker;
        std::wstring instruct;
        std::uint32_t language = 0; // 0 Chinese (V5), 1 English, 2 Russian, 3 Auto (V6).
    };

    using EventCallback = std::function<void(Event)>;
    using PcmCallback =
        std::function<void(std::uint64_t, std::vector<std::uint8_t>)>;
    using SpeechTextCallback = std::function<void(std::uint64_t, std::wstring)>;

    TtsWorkerClient();
    ~TtsWorkerClient();

    TtsWorkerClient(const TtsWorkerClient&) = delete;
    TtsWorkerClient& operator=(const TtsWorkerClient&) = delete;

    void SetEventCallback(EventCallback callback) noexcept;
    void SetPcmCallback(PcmCallback callback) noexcept;
    // Configure before Start(); invoked in order with PCM on the pipe reader.
    void SetSpeechTextCallback(SpeechTextCallback callback) noexcept;
    void Start(
        DWORD uiThreadId,
        const ApplicationPaths& applicationPaths,
        const TtsWorkerStartOptions& options) noexcept;
    // Call on the UI thread before an asynchronous restart so an old worker's
    // queued notifications cannot change the next model's loading state.
    void RetireWorker() noexcept;
    void Shutdown() noexcept;
    [[nodiscard]] bool Speak(
        std::uint64_t requestId,
        std::wstring_view text,
        const GenerationOptions& options,
        ULONGLONG startedAtTick) noexcept;
    void Cancel(std::uint64_t requestId) noexcept;
    void LogTiming(
        std::wstring_view stage,
        std::uint64_t requestId,
        ULONGLONG startedAtTick = 0) noexcept;
    [[nodiscard]] bool HandleThreadMessage(const MSG& message) noexcept;

private:
    struct State;

    static void WorkerThreadMain(
        const std::shared_ptr<State>& state,
        ApplicationPaths applicationPaths,
        TtsWorkerStartOptions options) noexcept;
    static void SenderThreadMain(const std::shared_ptr<State>& state) noexcept;
    static void LogThreadMain(const std::shared_ptr<State>& state) noexcept;
    void DrainEvents() noexcept;

    std::shared_ptr<State> state_;
    std::thread workerThread_;
    std::thread senderThread_;
    std::thread logThread_;
    EventCallback eventCallback_;
    bool started_ = false;
};
