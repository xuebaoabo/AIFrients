#pragma once

#include <Windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

class PcmPlayer final
{
public:
    static constexpr UINT CompletionMessage = WM_APP + 0x131;
    using CompletionCallback = std::function<void(std::uint64_t)>;
    using PlaybackStartedCallback = std::function<void(std::uint64_t)>;
    using SpeechTextCallback = std::function<void(std::uint64_t, std::wstring_view)>;
    using FailureCallback =
        std::function<void(std::uint64_t, std::wstring_view)>;
    using DiagnosticCallback =
        std::function<void(std::wstring_view, std::uint64_t)>;

    struct PlaybackSettings final
    {
        float volume = 1.0f;
        float playbackRate = 1.0f;
        float pitchSemitones = 0.0f;
        int prebufferMs = 0;
        // Prepare the entire reply before starting the device. Generation and
        // per-chunk DSP must not introduce pauses after speech has begun.
        bool waitForCompleteReply = true;
    };

    struct Capabilities final
    {
        bool supportsPlaybackRate = true;
        bool supportsPitch = true;
    };

    PcmPlayer();
    ~PcmPlayer();

    PcmPlayer(const PcmPlayer&) = delete;
    PcmPlayer& operator=(const PcmPlayer&) = delete;

    void SetCompletionCallback(CompletionCallback callback) noexcept;
    void SetPlaybackStartedCallback(PlaybackStartedCallback callback) noexcept;
    void SetSpeechTextCallback(SpeechTextCallback callback) noexcept;
    void SetFailureCallback(FailureCallback callback) noexcept;
    void SetDiagnosticCallback(DiagnosticCallback callback) noexcept;
    void Start(DWORD uiThreadId) noexcept;
    void BeginStream(
        std::uint64_t requestId,
        const PlaybackSettings& settings) noexcept;
    void Submit(std::uint64_t requestId, std::vector<std::uint8_t> pcmBytes) noexcept;
    void SubmitText(std::uint64_t requestId, std::wstring text) noexcept;
    void EndStream(std::uint64_t requestId) noexcept;
    void Stop() noexcept;
    void Shutdown() noexcept;
    [[nodiscard]] bool HandleThreadMessage(const MSG& message) noexcept;
    [[nodiscard]] Capabilities GetCapabilities() const noexcept;
    [[nodiscard]] bool IsStarted() const noexcept;
    // Thread-safe device-cursor telemetry. Unsubmitted, stale or stopped streams
    // report zero/false; the level is normalized post-DSP, post-volume PCM RMS.
    [[nodiscard]] float GetPlaybackLevel(std::uint64_t requestId) const noexcept;
    [[nodiscard]] bool IsPlaying(std::uint64_t requestId) const noexcept;

private:
    struct State;
    static void AudioThreadMain(const std::shared_ptr<State>& state) noexcept;
    void DrainCompletions() noexcept;

    std::shared_ptr<State> state_;
    std::thread audioThread_;
    CompletionCallback completionCallback_;
    PlaybackStartedCallback playbackStartedCallback_;
    SpeechTextCallback speechTextCallback_;
    FailureCallback failureCallback_;
    Capabilities capabilities_;
    bool started_ = false;
};
