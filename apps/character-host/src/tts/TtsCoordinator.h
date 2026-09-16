#pragma once

#include "audio/PcmPlayer.h"
#include "platform/windows/ApplicationPaths.h"
#include "tts/TtsWorkerClient.h"
#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <cstdint>
#include <filesystem>
#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

enum class TtsRuntimeStatus
{
    NotStarted,
    Loading,
    Ready,
    Error,
};

enum class TtsSpeechEventType
{
    PlaybackStarted,
    PlaybackCompleted,
    Failed,
    Cancelled,
};

struct TtsSpeechEvent final
{
    TtsSpeechEventType type = TtsSpeechEventType::Failed;
    std::uint64_t requestId = 0;
    std::wstring diagnostic;
};

// Per-request overrides. Ordinary chat retains its frozen Chinese/default tuning.
enum class TtsSpeechLanguage : std::uint32_t { Chinese, English, Russian, Auto };
struct TtsSpeechOptions final
{
    TtsSpeechLanguage language = TtsSpeechLanguage::Chinese;
    float rateScale = 1.0f;
    bool allowWhenMuted = false; // An explicit, independent practice read-aloud toggle.
};

class TtsCoordinator final
{
public:
    static constexpr UINT LifecycleCompletionMessage = WM_APP + 0x132;
    using StatusChangedCallback = std::function<void(
        TtsRuntimeStatus status,
        const std::filesystem::path& effectiveModel,
        std::wstring_view diagnostic)>;
    using SpeechEventCallback = std::function<void(const TtsSpeechEvent&)>;
    using SpeechTextCallback = std::function<void(std::uint64_t, std::wstring_view)>;

    TtsCoordinator();
    ~TtsCoordinator();

    TtsCoordinator(const TtsCoordinator&) = delete;
    TtsCoordinator& operator=(const TtsCoordinator&) = delete;

    void Start(
        DWORD uiThreadId,
        const ApplicationPaths& applicationPaths,
        const TtsWorkerStartOptions& options) noexcept;
    void Shutdown() noexcept;
    std::uint64_t Speak(
        std::wstring_view completeAssistantReply, TtsSpeechOptions options = {}) noexcept;
    void Interrupt() noexcept;
    void SetMuted(bool muted) noexcept;
    void SetVoiceTuning(const VoiceRuntimeConfig& voice) noexcept;
    [[nodiscard]] bool ApplyVoiceModel(
        const TtsWorkerStartOptions& options) noexcept;
    void SetStatusChangedCallback(StatusChangedCallback callback) noexcept;
    void SetSpeechEventCallback(SpeechEventCallback callback) noexcept;
    void SetSpeechTextCallback(SpeechTextCallback callback) noexcept;
    [[nodiscard]] bool IsMuted() const noexcept;
    [[nodiscard]] bool IsReady() const noexcept;
    // Read on the UI thread. Actual device playback telemetry, not generation state.
    [[nodiscard]] float GetSpeechLevel() const noexcept;
    [[nodiscard]] bool IsSpeechPlaying() const noexcept;
    // Includes queued generation, not just audible PCM. UI-thread-only gate
    // for half-duplex capture; absence alone is not a playback-complete event.
    [[nodiscard]] bool HasSpeechRequest() const noexcept { return currentRequestId_ != 0; }
    [[nodiscard]] std::uint64_t CurrentSpeechRequestId() const noexcept { return currentRequestId_; }
    // Read on the UI thread, like statusChangedCallback_.
    [[nodiscard]] TtsRuntimeStatus GetRuntimeStatus() const noexcept { return status_; }
    [[nodiscard]] std::wstring_view GetRuntimeDiagnostic() const noexcept
    {
        return statusDiagnostic_;
    }
    [[nodiscard]] PcmPlayer::Capabilities GetPlaybackCapabilities() const noexcept;
    [[nodiscard]] bool HandleThreadMessage(const MSG& message) noexcept;

private:
    void HandleWorkerEvent(TtsWorkerClient::Event event) noexcept;
    void HandlePlaybackStarted(std::uint64_t requestId) noexcept;
    void HandlePlaybackCompleted(std::uint64_t requestId) noexcept;
    void HandlePlaybackFailed(
        std::uint64_t requestId,
        std::wstring_view diagnostic) noexcept;
    void NotifySpeechEvent(
        TtsSpeechEventType type,
        std::uint64_t requestId,
        std::wstring diagnostic = {}) noexcept;
    void ClearCurrentRequest() noexcept;
    void SetStatus(TtsRuntimeStatus status, std::wstring diagnostic = {}) noexcept;
    void BeginWorkerRestart(const TtsWorkerStartOptions& options) noexcept;
    void BeginRollbackIfAvailable() noexcept;

    TtsWorkerClient workerClient_;
    PcmPlayer pcmPlayer_;
    DWORD uiThreadId_ = 0;
    ApplicationPaths applicationPaths_;
    std::optional<TtsWorkerStartOptions> pendingOptions_;
    std::optional<TtsWorkerStartOptions> effectiveOptions_;
    std::optional<TtsWorkerStartOptions> rollbackOptions_;
    std::thread lifecycleThread_;
    std::atomic_bool lifecycleInProgress_ = false;
    StatusChangedCallback statusChangedCallback_;
    SpeechEventCallback speechEventCallback_;
    SpeechTextCallback speechTextCallback_;
    TtsRuntimeStatus status_ = TtsRuntimeStatus::NotStarted;
    VoiceRuntimeConfig voiceTuning_;
    std::wstring statusDiagnostic_;
    std::uint64_t nextRequestId_ = 0;
    std::uint64_t currentRequestId_ = 0;
    ULONGLONG currentRequestStartedAtTick_ = 0;
    std::uint64_t lastCancelledRequestId_ = 0;
    std::uint64_t lastLoggedStaleRequestId_ = 0;
    bool ready_ = false;
    bool muted_ = false;
    bool isSpeaking_ = false;
    bool started_ = false;
    bool rollbackRequested_ = false;
    bool rollbackAttempt_ = false;
};
