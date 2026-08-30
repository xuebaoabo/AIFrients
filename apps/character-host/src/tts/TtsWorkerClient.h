#pragma once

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
    };

    using EventCallback = std::function<void(Event)>;
    using PcmCallback =
        std::function<void(std::uint64_t, std::vector<std::uint8_t>)>;

    TtsWorkerClient();
    ~TtsWorkerClient();

    TtsWorkerClient(const TtsWorkerClient&) = delete;
    TtsWorkerClient& operator=(const TtsWorkerClient&) = delete;

    void SetEventCallback(EventCallback callback) noexcept;
    void SetPcmCallback(PcmCallback callback) noexcept;
    void Start(
        DWORD uiThreadId,
        const std::filesystem::path& executableDirectory,
        const TtsWorkerStartOptions& options) noexcept;
    void Shutdown() noexcept;
    [[nodiscard]] bool Speak(
        std::uint64_t requestId,
        std::wstring_view text,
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
        std::filesystem::path executableDirectory,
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
