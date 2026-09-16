#include "tts/TtsCoordinator.h"

#include "tts/TtsModelRegistry.h"
#include "memory/MemoryJson.h"

#include <Windows.h>

#include <algorithm>
#include <sstream>
#include <utility>

namespace
{
void Log(const wchar_t* message) noexcept
{
    OutputDebugStringW(L"TTS: ");
    OutputDebugStringW(message);
    OutputDebugStringW(L"\n");
}

void LogRequest(const wchar_t* message, std::uint64_t requestId) noexcept
{
    std::wostringstream output;
    output << L"TTS: " << message << L" request_id=" << requestId << L".\n";
    OutputDebugStringW(output.str().c_str());
}

void LogWorkerDiagnostic(const std::string& diagnostic) noexcept
{
    OutputDebugStringA("TTS: Worker error: ");
    OutputDebugStringA(diagnostic.empty() ? "unknown worker error" : diagnostic.c_str());
    OutputDebugStringA("\n");
}

std::wstring ReadWorkerDiagnostic(const std::string& diagnostic) noexcept
{
    try { return MemoryJson::Utf8ToWide(diagnostic); }
    catch (...) { return L"语音服务失败，请查看诊断并重试。"; }
}

}

TtsCoordinator::TtsCoordinator()
{
    workerClient_.SetEventCallback(
        [this](TtsWorkerClient::Event event)
        {
            HandleWorkerEvent(std::move(event));
        });
    workerClient_.SetPcmCallback(
        [this](
            std::uint64_t requestId,
            std::vector<std::uint8_t> pcmBytes)
        {
            pcmPlayer_.Submit(requestId, std::move(pcmBytes));
        });
    pcmPlayer_.SetCompletionCallback(
        [this](std::uint64_t requestId)
        {
            HandlePlaybackCompleted(requestId);
        });
    workerClient_.SetSpeechTextCallback(
        [this](std::uint64_t requestId, std::wstring text)
        {
            pcmPlayer_.SubmitText(requestId, std::move(text));
        });
    pcmPlayer_.SetSpeechTextCallback(
        [this](std::uint64_t requestId, std::wstring_view text)
        {
            if (requestId == currentRequestId_ && speechTextCallback_)
            {
                speechTextCallback_(requestId, text);
            }
        });
    pcmPlayer_.SetPlaybackStartedCallback(
        [this](std::uint64_t requestId)
        {
            HandlePlaybackStarted(requestId);
        });
    pcmPlayer_.SetFailureCallback(
        [this](std::uint64_t requestId, std::wstring_view diagnostic)
        {
            HandlePlaybackFailed(requestId, diagnostic);
        });
    pcmPlayer_.SetDiagnosticCallback(
        [this](std::wstring_view stage, std::uint64_t requestId)
        {
            workerClient_.LogTiming(stage, requestId);
        });
}

TtsCoordinator::~TtsCoordinator()
{
    Shutdown();
}

void TtsCoordinator::Start(
    DWORD uiThreadId,
    const ApplicationPaths& applicationPaths,
    const TtsWorkerStartOptions& options) noexcept
{
    if (started_)
    {
        return;
    }
    started_ = true;
    uiThreadId_ = uiThreadId;
    applicationPaths_ = applicationPaths;
    if (options.modelDir.empty())
    {
        SetStatus(TtsRuntimeStatus::NotStarted, L"尚未配置语音模型，请下载完整模型并选择文件夹。");
        return;
    }
    pendingOptions_ = options;
    SetStatus(TtsRuntimeStatus::Loading);
    pcmPlayer_.Start(uiThreadId);
    workerClient_.Start(uiThreadId, applicationPaths, options);
}

void TtsCoordinator::Shutdown() noexcept
{
    if (!started_)
    {
        return;
    }
    Interrupt();
    if (lifecycleThread_.joinable())
    {
        lifecycleThread_.join();
    }
    workerClient_.Shutdown();
    pcmPlayer_.Shutdown();
    ready_ = false;
    started_ = false;
    pendingOptions_.reset();
    effectiveOptions_.reset();
    rollbackOptions_.reset();
    lifecycleInProgress_.store(false, std::memory_order_release);
    SetStatus(TtsRuntimeStatus::NotStarted);
    uiThreadId_ = 0;
    applicationPaths_ = {};
    rollbackRequested_ = false;
    rollbackAttempt_ = false;
}

std::uint64_t TtsCoordinator::Speak(
    std::wstring_view completeAssistantReply, TtsSpeechOptions options) noexcept
{
    const ULONGLONG startedAtTick = GetTickCount64();
    std::uint64_t requestId = nextRequestId_ + 1;
    if (requestId == 0)
    {
        requestId = 1;
    }

    workerClient_.LogTiming(
        L"Assistant TTS callback begin",
        requestId,
        startedAtTick);
    std::wostringstream callbackState;
    callbackState << L"TTS callback state: coordinator_present=true"
                  << L" worker_ready=" << (ready_ ? L"true" : L"false")
                  << L" muted=" << (muted_ ? L"true" : L"false")
                  << L" shutting_down=" << (!started_ ? L"true" : L"false")
                  << L" text_empty="
                  << (completeAssistantReply.empty() ? L"true" : L"false");
    workerClient_.LogTiming(callbackState.str(), requestId, startedAtTick);

    if (!started_)
    {
        workerClient_.LogTiming(
            L"TTS Speak skipped: shutting_down",
            requestId,
            startedAtTick);
        return 0;
    }
    if (completeAssistantReply.empty())
    {
        workerClient_.LogTiming(
            L"TTS Speak skipped: empty_text",
            requestId,
            startedAtTick);
        return 0;
    }
    if (muted_ && !options.allowWhenMuted)
    {
        workerClient_.LogTiming(
            L"TTS Speak skipped: muted",
            requestId,
            startedAtTick);
        return 0;
    }
    if (!ready_)
    {
        workerClient_.LogTiming(
            L"TTS Speak skipped: worker_not_ready",
            requestId,
            startedAtTick);
        return 0;
    }

    if (!pcmPlayer_.IsStarted())
    {
        pcmPlayer_.Start(uiThreadId_);
        if (!pcmPlayer_.IsStarted())
        {
            workerClient_.LogTiming(
                L"TTS Speak skipped: playback_unavailable",
                requestId,
                startedAtTick);
            return 0;
        }
    }

    workerClient_.LogTiming(
        L"TtsCoordinator Speak begin",
        requestId,
        startedAtTick);
    workerClient_.LogTiming(
        L"Speak stage: coordinator lock not required; state is UI-thread-owned",
        requestId,
        startedAtTick);
    workerClient_.LogTiming(
        L"Speak stage: before interrupt",
        requestId,
        startedAtTick);
    Interrupt();
    workerClient_.LogTiming(
        L"Speak stage: after interrupt",
        requestId,
        startedAtTick);
    workerClient_.LogTiming(
        L"Speak stage: before coordinator state update",
        requestId,
        startedAtTick);
    nextRequestId_ = requestId;
    currentRequestId_ = requestId;
    currentRequestStartedAtTick_ = startedAtTick;
    isSpeaking_ = true;
    lastLoggedStaleRequestId_ = 0;
    workerClient_.LogTiming(
        L"Speak stage: coordinator state updated",
        requestId,
        startedAtTick);
    workerClient_.LogTiming(
        L"Speak stage: before player reset",
        requestId,
        startedAtTick);
    const PcmPlayer::PlaybackSettings playbackSnapshot{
        voiceTuning_.volume,
        std::clamp(voiceTuning_.playbackRate * options.rateScale,
            VoiceRuntimeConfig::MinimumPlaybackRate, VoiceRuntimeConfig::MaximumPlaybackRate),
        voiceTuning_.pitchSemitones,
        voiceTuning_.playbackPrebufferMs};
    const TtsModelKind modelKind = effectiveOptions_
        ? TtsModelRegistry::GetModelKind(effectiveOptions_->modelDir)
        : TtsModelKind::Unsupported;
    const bool isCustomVoice = modelKind == TtsModelKind::CustomVoice;
    const bool supportsInstruction = effectiveOptions_
        && TtsModelRegistry::SupportsCustomVoiceInstruction(effectiveOptions_->modelDir);
    const TtsWorkerClient::GenerationOptions generationSnapshot{
        voiceTuning_.seedMode == VoiceRuntimeConfig::SeedMode::Fixed
            ? TtsWorkerClient::GenerationOptions::SeedMode::Fixed
            : TtsWorkerClient::GenerationOptions::SeedMode::Random,
        static_cast<std::uint64_t>(voiceTuning_.seed),
        voiceTuning_.temperature,
        static_cast<std::uint32_t>(voiceTuning_.topK),
        voiceTuning_.topP,
        voiceTuning_.repetitionPenalty,
        voiceTuning_.subtalkerTemperature,
        static_cast<std::uint32_t>(voiceTuning_.subtalkerTopK),
        voiceTuning_.subtalkerTopP,
        static_cast<std::uint32_t>(voiceTuning_.codecChunkFrames),
        static_cast<std::uint32_t>(voiceTuning_.segmentationMinChars),
        static_cast<std::uint32_t>(voiceTuning_.segmentationTargetChars),
        static_cast<std::uint32_t>(voiceTuning_.segmentationSoftMaxChars),
        static_cast<std::uint32_t>(voiceTuning_.segmentationTailMergeMaxChars),
        isCustomVoice ? voiceTuning_.customVoiceSpeaker : std::wstring{},
        supportsInstruction ? voiceTuning_.customVoiceInstruct : std::wstring{},
        static_cast<std::uint32_t>(options.language)};
    std::wostringstream snapshotMessage;
    snapshotMessage << L"Generation options snapshot: seed_mode="
                    << (voiceTuning_.seedMode == VoiceRuntimeConfig::SeedMode::Fixed
                        ? L"fixed"
                        : L"random")
                    << L" model_kind="
                    << (isCustomVoice ? L"custom_voice" : L"base_voice_clone");
    workerClient_.LogTiming(
        snapshotMessage.str(),
        currentRequestId_,
        currentRequestStartedAtTick_);
    std::wostringstream playbackSnapshotMessage;
    playbackSnapshotMessage
        << L"Playback stream snapshot: codec_chunk_frames="
        << generationSnapshot.codecChunkFrames
        << L" playback_prebuffer_ms="
        << playbackSnapshot.prebufferMs
        << L" segmentation_min_chars="
        << generationSnapshot.segmentationMinChars
        << L" segmentation_target_chars="
        << generationSnapshot.segmentationTargetChars
        << L" segmentation_soft_max_chars="
        << generationSnapshot.segmentationSoftMaxChars
        << L" segmentation_tail_merge_max_chars="
        << generationSnapshot.segmentationTailMergeMaxChars;
    workerClient_.LogTiming(
        playbackSnapshotMessage.str(),
        currentRequestId_,
        currentRequestStartedAtTick_);
    pcmPlayer_.BeginStream(
        currentRequestId_,
        playbackSnapshot);
    workerClient_.LogTiming(
        L"Speak stage: after player reset",
        requestId,
        startedAtTick);
    workerClient_.LogTiming(
        L"Speak stage: before worker enqueue",
        requestId,
        startedAtTick);
    const bool queued = workerClient_.Speak(
        currentRequestId_,
        completeAssistantReply,
        generationSnapshot,
        currentRequestStartedAtTick_);
    workerClient_.LogTiming(
        L"Speak stage: after worker enqueue",
        requestId,
        startedAtTick);
    if (!queued)
    {
        LogRequest(L"Speak request could not be sent", currentRequestId_);
        workerClient_.LogTiming(
            L"TtsCoordinator Speak returned",
            currentRequestId_,
            currentRequestStartedAtTick_);
        pcmPlayer_.Stop();
        ClearCurrentRequest();
        return 0;
    }
    workerClient_.LogTiming(
        L"TtsCoordinator Speak queued",
        currentRequestId_,
        currentRequestStartedAtTick_);
    workerClient_.LogTiming(
        L"TtsCoordinator Speak returned",
        currentRequestId_,
        currentRequestStartedAtTick_);
    return currentRequestId_;
}

void TtsCoordinator::Interrupt() noexcept
{
    if (currentRequestId_ == 0)
    {
        return;
    }
    const std::uint64_t requestId = currentRequestId_;
    lastCancelledRequestId_ = requestId;
    ClearCurrentRequest();
    workerClient_.Cancel(requestId);
    pcmPlayer_.Stop();
    NotifySpeechEvent(TtsSpeechEventType::Cancelled, requestId);
    LogRequest(L"Cancel requested", requestId);
}

void TtsCoordinator::SetMuted(bool muted) noexcept
{
    if (muted_ == muted)
    {
        return;
    }
    muted_ = muted;
    if (muted_)
    {
        Interrupt();
    }
}

void TtsCoordinator::SetVoiceTuning(const VoiceRuntimeConfig& voice) noexcept
{
    try
    {
        AIFriendsRuntimeConfig validated;
        validated.voice = voice;
        validated.Validate();
        voiceTuning_ = std::move(validated.voice);
    }
    catch (...)
    {
        Log(L"Voice tuning update failed; previous values remain active.");
    }
}

bool TtsCoordinator::ApplyVoiceModel(
    const TtsWorkerStartOptions& options) noexcept
{
    const TtsModelKind modelKind =
        TtsModelRegistry::GetModelKind(options.modelDir);
    const bool hasValidVoicePrompt =
        modelKind == TtsModelKind::CustomVoice
        || (modelKind == TtsModelKind::BaseVoiceClone
            && !options.voiceWav.empty()
            && !options.referenceText.empty());
    if (!started_
        || lifecycleInProgress_.load(std::memory_order_acquire)
        || options.modelDir.empty()
        || options.benchmarkDir.empty()
        || modelKind == TtsModelKind::Unsupported
        || !hasValidVoicePrompt)
    {
        return false;
    }
    Interrupt();
    ready_ = false;
    rollbackOptions_ = effectiveOptions_;
    effectiveOptions_.reset();
    pendingOptions_ = options;
    rollbackRequested_ = false;
    rollbackAttempt_ = false;
    SetStatus(TtsRuntimeStatus::Loading);
    BeginWorkerRestart(options);
    return true;
}

void TtsCoordinator::SetStatusChangedCallback(
    StatusChangedCallback callback) noexcept
{
    statusChangedCallback_ = std::move(callback);
    if (statusChangedCallback_)
    {
        statusChangedCallback_(
            status_,
            effectiveOptions_ ? effectiveOptions_->modelDir : std::filesystem::path{},
            statusDiagnostic_);
    }
}

void TtsCoordinator::SetSpeechEventCallback(
    SpeechEventCallback callback) noexcept
{
    speechEventCallback_ = std::move(callback);
}

bool TtsCoordinator::IsMuted() const noexcept
{
    return muted_;
}

bool TtsCoordinator::IsReady() const noexcept
{
    return ready_;
}

float TtsCoordinator::GetSpeechLevel() const noexcept
{
    // SetMuted already interrupts normal speech. Explicit practice read-aloud
    // may play while the normal-chat preference is muted; report actual PCM.
    return pcmPlayer_.GetPlaybackLevel(currentRequestId_);
}

bool TtsCoordinator::IsSpeechPlaying() const noexcept
{
    return pcmPlayer_.IsPlaying(currentRequestId_);
}

PcmPlayer::Capabilities TtsCoordinator::GetPlaybackCapabilities() const noexcept
{
    return pcmPlayer_.GetCapabilities();
}

bool TtsCoordinator::HandleThreadMessage(const MSG& message) noexcept
{
    if (message.hwnd == nullptr
        && message.message == LifecycleCompletionMessage)
    {
        lifecycleInProgress_.store(false, std::memory_order_release);
        if (lifecycleThread_.joinable())
        {
            lifecycleThread_.join();
        }
        if (rollbackRequested_)
        {
            BeginRollbackIfAvailable();
        }
        return true;
    }
    if (workerClient_.HandleThreadMessage(message))
    {
        return true;
    }
    return pcmPlayer_.HandleThreadMessage(message);
}

void TtsCoordinator::HandleWorkerEvent(TtsWorkerClient::Event event) noexcept
{
    switch (event.type)
    {
    case TtsWorkerClient::EventType::Ready:
        ready_ = true;
        if (pendingOptions_)
        {
            effectiveOptions_ = pendingOptions_;
            pendingOptions_.reset();
        }
        rollbackOptions_.reset();
        rollbackRequested_ = false;
        rollbackAttempt_ = false;
        SetStatus(TtsRuntimeStatus::Ready);
        workerClient_.LogTiming(L"Worker ready state set=true", 0);
        Log(L"Worker ready.");
        return;
    case TtsWorkerClient::EventType::WorkerStopped:
        ready_ = false;
        if (currentRequestId_ != 0)
        {
            const std::uint64_t requestId = currentRequestId_;
            pcmPlayer_.Stop();
            ClearCurrentRequest();
            NotifySpeechEvent(
                TtsSpeechEventType::Failed,
                requestId,
                L"本地语音进程已退出，请重新准备声音后重试。");
        }
        Log(L"Worker stopped.");
        if (!pendingOptions_)
        {
            SetStatus(TtsRuntimeStatus::NotStarted);
        }
        return;
    case TtsWorkerClient::EventType::Error:
        LogWorkerDiagnostic(event.diagnostic);
        if (event.requestId == 0)
        {
            ready_ = false;
            SetStatus(
                TtsRuntimeStatus::Error,
                ReadWorkerDiagnostic(event.diagnostic));
            if (rollbackOptions_ && !rollbackAttempt_)
            {
                if (lifecycleInProgress_.load(std::memory_order_acquire))
                {
                    rollbackRequested_ = true;
                }
                else
                {
                    BeginRollbackIfAvailable();
                }
            }
        }
        if (event.requestId == 0 || event.requestId == currentRequestId_)
        {
            const std::uint64_t failedRequestId = currentRequestId_;
            pcmPlayer_.Stop();
            ClearCurrentRequest();
            if (failedRequestId != 0)
            {
                NotifySpeechEvent(
                    TtsSpeechEventType::Failed,
                    failedRequestId,
                    ReadWorkerDiagnostic(event.diagnostic));
            }
        }
        return;
    default:
        break;
    }

    if (event.type == TtsWorkerClient::EventType::Cancelled
        && event.requestId == lastCancelledRequestId_)
    {
        LogRequest(L"Generation cancelled", event.requestId);
        lastCancelledRequestId_ = 0;
        return;
    }

    if (event.requestId == 0 || event.requestId != currentRequestId_)
    {
        if (event.type == TtsWorkerClient::EventType::Pcm
            && lastLoggedStaleRequestId_ != event.requestId)
        {
            lastLoggedStaleRequestId_ = event.requestId;
            LogRequest(L"Stale PCM discarded", event.requestId);
        }
        return;
    }

    switch (event.type)
    {
    case TtsWorkerClient::EventType::GenerationStarted:
        break;
    case TtsWorkerClient::EventType::Pcm:
        break;
    case TtsWorkerClient::EventType::Completed:
        pcmPlayer_.EndStream(event.requestId);
        break;
    case TtsWorkerClient::EventType::Cancelled:
        LogRequest(L"Generation cancelled", event.requestId);
        pcmPlayer_.Stop();
        ClearCurrentRequest();
        NotifySpeechEvent(TtsSpeechEventType::Cancelled, event.requestId);
        break;
    default:
        break;
    }
}

void TtsCoordinator::HandlePlaybackStarted(std::uint64_t requestId) noexcept
{
    if (requestId != currentRequestId_)
    {
        return;
    }
    NotifySpeechEvent(TtsSpeechEventType::PlaybackStarted, requestId);
}

void TtsCoordinator::HandlePlaybackCompleted(std::uint64_t requestId) noexcept
{
    if (requestId != currentRequestId_)
    {
        return;
    }
    LogRequest(L"Playback completed", requestId);
    ClearCurrentRequest();
    NotifySpeechEvent(TtsSpeechEventType::PlaybackCompleted, requestId);
}

void TtsCoordinator::HandlePlaybackFailed(
    std::uint64_t requestId,
    std::wstring_view diagnostic) noexcept
{
    if (requestId != currentRequestId_)
    {
        return;
    }
    pcmPlayer_.Stop();
    ClearCurrentRequest();
    NotifySpeechEvent(
        TtsSpeechEventType::Failed,
        requestId,
        std::wstring(diagnostic));
}

void TtsCoordinator::NotifySpeechEvent(
    TtsSpeechEventType type,
    std::uint64_t requestId,
    std::wstring diagnostic) noexcept
{
    if (!speechEventCallback_ || requestId == 0)
    {
        return;
    }
    try
    {
        speechEventCallback_(TtsSpeechEvent{
            type,
            requestId,
            std::move(diagnostic)});
    }
    catch (...)
    {
        Log(L"Speech event observer failed.");
    }
}

void TtsCoordinator::SetSpeechTextCallback(SpeechTextCallback callback) noexcept
{
    speechTextCallback_ = std::move(callback);
}

void TtsCoordinator::ClearCurrentRequest() noexcept
{
    currentRequestId_ = 0;
    currentRequestStartedAtTick_ = 0;
    isSpeaking_ = false;
}

void TtsCoordinator::SetStatus(
    TtsRuntimeStatus status,
    std::wstring diagnostic) noexcept
{
    status_ = status;
    statusDiagnostic_ = std::move(diagnostic);
    if (statusChangedCallback_)
    {
        try
        {
            statusChangedCallback_(
                status_,
                effectiveOptions_ ? effectiveOptions_->modelDir : std::filesystem::path{},
                statusDiagnostic_);
        }
        catch (...)
        {
            Log(L"Status observer failed.");
        }
    }
}

void TtsCoordinator::BeginWorkerRestart(
    const TtsWorkerStartOptions& options) noexcept
{
    // Retire the old worker on the UI thread before the background shutdown.
    // Its expected pipe closure must not fail or roll back the pending model.
    workerClient_.RetireWorker();
    if (lifecycleThread_.joinable())
    {
        lifecycleThread_.join();
    }
    lifecycleInProgress_.store(true, std::memory_order_release);
    try
    {
        lifecycleThread_ = std::thread(
            [this, options]
            {
                workerClient_.Shutdown();
                workerClient_.Start(uiThreadId_, applicationPaths_, options);
                static_cast<void>(PostThreadMessageW(
                    uiThreadId_, LifecycleCompletionMessage, 0, 0));
            });
    }
    catch (...)
    {
        lifecycleInProgress_.store(false, std::memory_order_release);
        SetStatus(TtsRuntimeStatus::Error, L"Could not start TTS lifecycle thread.");
    }
}

void TtsCoordinator::BeginRollbackIfAvailable() noexcept
{
    rollbackRequested_ = false;
    if (!rollbackOptions_ || rollbackAttempt_)
    {
        return;
    }
    rollbackAttempt_ = true;
    pendingOptions_ = rollbackOptions_;
    SetStatus(
        TtsRuntimeStatus::Loading,
        L"Restoring previous voice model after startup failure.");
    BeginWorkerRestart(*rollbackOptions_);
}
