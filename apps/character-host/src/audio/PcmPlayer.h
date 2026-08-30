#pragma once

#include <Windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <thread>
#include <vector>

class PcmPlayer final
{
public:
    static constexpr UINT CompletionMessage = WM_APP + 0x131;
    using CompletionCallback = std::function<void(std::uint64_t)>;
    using DiagnosticCallback =
        std::function<void(std::wstring_view, std::uint64_t)>;

    PcmPlayer();
    ~PcmPlayer();

    PcmPlayer(const PcmPlayer&) = delete;
    PcmPlayer& operator=(const PcmPlayer&) = delete;

    void SetCompletionCallback(CompletionCallback callback) noexcept;
    void SetDiagnosticCallback(DiagnosticCallback callback) noexcept;
    void Start(DWORD uiThreadId) noexcept;
    void BeginStream(std::uint64_t requestId) noexcept;
    void Submit(std::uint64_t requestId, std::vector<std::uint8_t> pcmBytes) noexcept;
    void EndStream(std::uint64_t requestId) noexcept;
    void Stop() noexcept;
    void Shutdown() noexcept;
    [[nodiscard]] bool HandleThreadMessage(const MSG& message) noexcept;

private:
    struct State;
    static void AudioThreadMain(const std::shared_ptr<State>& state) noexcept;
    void DrainCompletions() noexcept;

    std::shared_ptr<State> state_;
    std::thread audioThread_;
    CompletionCallback completionCallback_;
    bool started_ = false;
};
