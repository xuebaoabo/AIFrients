#include "audio/PcmPlayer.h"

#include "audio/PcmAudioProcessor.h"
#include "audio/PcmBufferingPolicy.h"
#include "audio/PcmSpeechEnvelope.h"
#include "audio/PcmSpeechTimeline.h"

#include <Windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iterator>
#include <limits>
#include <list>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{
constexpr DWORD SampleRate = 24000;
constexpr WORD Channels = 1;
constexpr WORD BitsPerSample = 16;
constexpr WORD BlockAlign = Channels * BitsPerSample / 8U;
constexpr DWORD AverageBytesPerSecond = SampleRate * BlockAlign;
constexpr float PlaybackSettingEpsilon = 0.0001f;
constexpr DWORD EnvelopeUpdateMs = 20;

void ApplyVolume(std::vector<std::uint8_t>& pcmBytes, float volume) noexcept
{
    const double safeVolume = std::clamp(static_cast<double>(volume), 0.0, 1.5);
    for (std::size_t offset = 0; offset < pcmBytes.size(); offset += 2U)
    {
        std::int16_t sample = 0;
        std::memcpy(&sample, pcmBytes.data() + offset, sizeof(sample));
        const double scaled = std::clamp(
            static_cast<double>(sample) * safeVolume,
            static_cast<double>(std::numeric_limits<std::int16_t>::min()),
            static_cast<double>(std::numeric_limits<std::int16_t>::max()));
        const std::int16_t adjusted = static_cast<std::int16_t>(std::lround(scaled));
        std::memcpy(pcmBytes.data() + offset, &adjusted, sizeof(adjusted));
    }
}

bool HasNonZeroSample(const std::vector<std::uint8_t>& pcmBytes) noexcept
{
    for (std::size_t offset = 0; offset < pcmBytes.size(); offset += 2U)
    {
        std::int16_t sample = 0;
        std::memcpy(&sample, pcmBytes.data() + offset, sizeof(sample));
        if (sample != 0)
        {
            return true;
        }
    }
    return false;
}

void LogFallback(std::wstring_view message) noexcept
{
    OutputDebugStringW(L"TTS: ");
    OutputDebugStringW(std::wstring(message).c_str());
    OutputDebugStringW(L"\n");
}

std::wstring FormatMmResult(
    std::wstring_view operation,
    MMRESULT result)
{
    wchar_t errorText[MAXERRORLENGTH]{};
    const MMRESULT textResult = waveOutGetErrorTextW(
        result,
        errorText,
        static_cast<UINT>(std::size(errorText)));

    std::wostringstream message;
    message << operation << L" result=" << result;
    if (result == MMSYSERR_NOERROR)
    {
        message << L" (MMSYSERR_NOERROR)";
    }
    else if (textResult == MMSYSERR_NOERROR)
    {
        message << L" error=\"" << errorText << L"\"";
    }
    else
    {
        message << L" error=\"waveOutGetErrorTextW failed; result="
                << textResult << L"\"";
    }
    return message.str();
}

struct SubmittedBuffer final
{
    SubmittedBuffer(
        std::uint64_t sourceRequestId,
        std::vector<std::uint8_t> source)
        : requestId(sourceRequestId),
          bytes(std::move(source))
    {
        header.lpData = reinterpret_cast<LPSTR>(bytes.data());
        header.dwBufferLength = static_cast<DWORD>(bytes.size());
    }

    std::uint64_t requestId = 0;
    std::uint64_t firstSample = 0;
    std::vector<std::uint8_t> bytes;
    WAVEHDR header{};
};
}

struct PcmPlayer::State final
{
    struct PendingChunk final
    {
        std::uint64_t requestId = 0;
        std::vector<std::uint8_t> bytes;
        std::wstring text;
    };

    struct SpeechText final
    {
        std::uint64_t requestId;
        std::wstring text;
    };

    struct Failure final
    {
        std::uint64_t requestId = 0;
        std::wstring diagnostic;
    };

    State() noexcept
    {
        changedEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        changedEventCreationError = changedEvent == nullptr
            ? GetLastError()
            : ERROR_SUCCESS;
        playbackEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        playbackEventCreationError = playbackEvent == nullptr
            ? GetLastError()
            : ERROR_SUCCESS;
    }

    ~State()
    {
        if (changedEvent != nullptr)
        {
            CloseHandle(changedEvent);
        }
        if (playbackEvent != nullptr)
        {
            CloseHandle(playbackEvent);
        }
    }

    State(const State&) = delete;
    State& operator=(const State&) = delete;

    void Log(std::wstring_view message, std::uint64_t requestId = 0) const noexcept
    {
        try
        {
            if (diagnosticCallback)
            {
                diagnosticCallback(message, requestId);
                return;
            }
        }
        catch (...)
        {
        }
        LogFallback(message);
    }

    void SignalChange() const noexcept
    {
        if (changedEvent == nullptr || SetEvent(changedEvent))
        {
            return;
        }
        std::wostringstream message;
        message << L"PcmPlayer state event signal failed; GetLastError="
                << GetLastError();
        Log(message.str());
    }

    std::mutex mutex;
    std::deque<PendingChunk> pending;
    std::deque<std::uint64_t> playbackStarts;
    std::deque<SpeechText> speechTexts;
    std::deque<std::uint64_t> completions;
    std::deque<Failure> failures;
    DiagnosticCallback diagnosticCallback;
    HANDLE changedEvent = nullptr;
    HANDLE playbackEvent = nullptr;
    DWORD changedEventCreationError = ERROR_SUCCESS;
    DWORD playbackEventCreationError = ERROR_SUCCESS;
    DWORD uiThreadId = 0;
    std::uint64_t desiredRequestId = 0;
    PlaybackSettings desiredSettings;
    ULONGLONG desiredStreamStartedAtTick = 0;
    std::uint64_t pendingBytes = 0;
    std::uint64_t pcmChunksReceived = 0;
    std::uint64_t totalPcmBytesReceived = 0;
    PcmBufferingPolicy buffering;
    bool inputComplete = false;
    bool resetRequested = false;
    bool stopping = false;
    float playbackLevel = 0.0f;
    bool hasPlayingSample = false;

    void NotifyCompletion(std::uint64_t requestId) noexcept
    {
        {
            const std::scoped_lock lock(mutex);
            completions.push_back(requestId);
        }
        if (!PostThreadMessageW(uiThreadId, CompletionMessage, 0, 0))
        {
            std::wostringstream message;
            message << L"PostThreadMessageW for playback completion failed; GetLastError="
                    << GetLastError();
            Log(message.str(), requestId);
        }
    }

    void NotifyPlaybackStarted(std::uint64_t requestId) noexcept
    {
        {
            const std::scoped_lock lock(mutex);
            playbackStarts.push_back(requestId);
        }
        static_cast<void>(PostThreadMessageW(
            uiThreadId, CompletionMessage, 0, 0));
    }

    void NotifySpeechText(std::uint64_t requestId, std::wstring text) noexcept
    {
        {
            const std::scoped_lock lock(mutex);
            speechTexts.push_back({requestId, std::move(text)});
        }
        static_cast<void>(PostThreadMessageW(uiThreadId, CompletionMessage, 0, 0));
    }

    void NotifyFailure(
        std::uint64_t requestId,
        std::wstring diagnostic) noexcept
    {
        {
            const std::scoped_lock lock(mutex);
            failures.push_back(Failure{requestId, std::move(diagnostic)});
        }
        static_cast<void>(PostThreadMessageW(
            uiThreadId, CompletionMessage, 0, 0));
    }
};

PcmPlayer::PcmPlayer()
    : state_(std::make_shared<State>())
{
}

PcmPlayer::~PcmPlayer()
{
    Shutdown();
}

void PcmPlayer::SetCompletionCallback(CompletionCallback callback) noexcept
{
    completionCallback_ = std::move(callback);
}

void PcmPlayer::SetPlaybackStartedCallback(
    PlaybackStartedCallback callback) noexcept
{
    playbackStartedCallback_ = std::move(callback);
}

void PcmPlayer::SetFailureCallback(FailureCallback callback) noexcept
{
    failureCallback_ = std::move(callback);
}

void PcmPlayer::SetSpeechTextCallback(SpeechTextCallback callback) noexcept
{
    speechTextCallback_ = std::move(callback);
}

void PcmPlayer::SetDiagnosticCallback(DiagnosticCallback callback) noexcept
{
    state_->diagnosticCallback = std::move(callback);
}

void PcmPlayer::Start(DWORD uiThreadId) noexcept
{
    if (started_ || uiThreadId == 0)
    {
        return;
    }
    if (state_->changedEvent == nullptr)
    {
        std::wostringstream message;
        message << L"PcmPlayer state event creation failed; GetLastError="
                << state_->changedEventCreationError;
        state_->Log(message.str());
        return;
    }
    if (state_->playbackEvent == nullptr)
    {
        std::wostringstream message;
        message << L"WinMM playback event creation failed; GetLastError="
                << state_->playbackEventCreationError;
        state_->Log(message.str());
        return;
    }

    state_->uiThreadId = uiThreadId;
    state_->stopping = false;
    try
    {
        audioThread_ = std::thread(&PcmPlayer::AudioThreadMain, state_);
        started_ = true;
        state_->Log(L"PcmPlayer started");
    }
    catch (...)
    {
        state_->Log(L"PCM playback thread could not start");
    }
}

void PcmPlayer::BeginStream(
    std::uint64_t requestId,
    const PlaybackSettings& settings) noexcept
{
    if (!started_ || requestId == 0)
    {
        return;
    }
    {
        const std::scoped_lock lock(state_->mutex);
        state_->desiredRequestId = requestId;
        state_->desiredSettings = settings;
        state_->desiredStreamStartedAtTick = GetTickCount64();
        state_->pending.clear();
        state_->pendingBytes = 0;
        state_->pcmChunksReceived = 0;
        state_->totalPcmBytesReceived = 0;
        state_->buffering.Reset(settings.prebufferMs, settings.playbackRate,
            settings.waitForCompleteReply);
        state_->inputComplete = false;
        state_->resetRequested = true;
        state_->playbackLevel = 0.0f;
        state_->hasPlayingSample = false;
    }
    state_->Log(L"BeginStream", requestId);
    state_->SignalChange();
}

void PcmPlayer::Submit(
    std::uint64_t requestId,
    std::vector<std::uint8_t> pcmBytes) noexcept
{
    if (!started_)
    {
        state_->Log(L"PCM dropped: player_not_started", requestId);
        return;
    }
    if (requestId == 0 || pcmBytes.empty() || (pcmBytes.size() % 2U) != 0)
    {
        state_->Log(L"PCM dropped: invalid_pcm", requestId);
        return;
    }

    const std::size_t byteCount = pcmBytes.size();
    bool rejectedRequest = false;
    {
        const std::scoped_lock lock(state_->mutex);
        if (requestId != state_->desiredRequestId || state_->inputComplete)
        {
            rejectedRequest = true;
        }
        else
        {
            state_->pending.push_back(State::PendingChunk{
                requestId,
                std::move(pcmBytes), {}});
            state_->pendingBytes += static_cast<std::uint64_t>(byteCount);
            ++state_->pcmChunksReceived;
            state_->totalPcmBytesReceived += static_cast<std::uint64_t>(byteCount);
            state_->buffering.ObserveChunk(GetTickCount64(), byteCount);
        }
    }

    if (rejectedRequest)
    {
        state_->Log(L"PCM dropped: stale_or_completed_request", requestId);
        return;
    }

    state_->SignalChange();
}

void PcmPlayer::SubmitText(std::uint64_t requestId, std::wstring text) noexcept
{
    if (!started_ || requestId == 0 || text.empty())
    {
        return;
    }
    {
        const std::scoped_lock lock(state_->mutex);
        if (requestId != state_->desiredRequestId || state_->inputComplete)
        {
            return;
        }
        state_->pending.push_back({requestId, {}, std::move(text)});
    }
    state_->SignalChange();
}

void PcmPlayer::EndStream(std::uint64_t requestId) noexcept
{
    if (!started_)
    {
        return;
    }
    bool staleRequest = false;
    {
        const std::scoped_lock lock(state_->mutex);
        if (requestId != state_->desiredRequestId)
        {
            staleRequest = true;
        }
        else
        {
            state_->inputComplete = true;
        }
    }
    if (staleRequest)
    {
        state_->Log(L"EndStream ignored: stale_request", requestId);
        return;
    }
    state_->Log(L"EndStream: input_complete=true", requestId);
    state_->SignalChange();
}

void PcmPlayer::Stop() noexcept
{
    if (!started_)
    {
        return;
    }
    {
        const std::scoped_lock lock(state_->mutex);
        state_->desiredRequestId = 0;
        state_->desiredStreamStartedAtTick = 0;
        state_->pending.clear();
        state_->pendingBytes = 0;
        state_->pcmChunksReceived = 0;
        state_->totalPcmBytesReceived = 0;
        state_->inputComplete = false;
        state_->resetRequested = true;
        state_->playbackLevel = 0.0f;
        state_->hasPlayingSample = false;
    }
    state_->SignalChange();
}

void PcmPlayer::Shutdown() noexcept
{
    if (!started_)
    {
        return;
    }
    {
        const std::scoped_lock lock(state_->mutex);
        state_->stopping = true;
        state_->playbackLevel = 0.0f;
        state_->hasPlayingSample = false;
        state_->pending.clear();
        state_->pendingBytes = 0;
        state_->resetRequested = true;
    }
    state_->SignalChange();
    if (audioThread_.joinable())
    {
        audioThread_.join();
    }
    started_ = false;
}

bool PcmPlayer::HandleThreadMessage(const MSG& message) noexcept
{
    if (message.hwnd != nullptr || message.message != CompletionMessage)
    {
        return false;
    }
    DrainCompletions();
    return true;
}

PcmPlayer::Capabilities PcmPlayer::GetCapabilities() const noexcept
{
    return capabilities_;
}

bool PcmPlayer::IsStarted() const noexcept
{
    return started_;
}

float PcmPlayer::GetPlaybackLevel(std::uint64_t requestId) const noexcept
{
    const std::scoped_lock lock(state_->mutex);
    return requestId != 0 && requestId == state_->desiredRequestId
        && !state_->resetRequested && !state_->stopping
        ? state_->playbackLevel
        : 0.0f;
}

bool PcmPlayer::IsPlaying(std::uint64_t requestId) const noexcept
{
    const std::scoped_lock lock(state_->mutex);
    return requestId != 0 && requestId == state_->desiredRequestId
        && !state_->resetRequested && !state_->stopping
        && state_->hasPlayingSample;
}

void PcmPlayer::DrainCompletions() noexcept
{
    std::deque<std::uint64_t> playbackStarts;
    std::deque<State::SpeechText> speechTexts;
    std::deque<std::uint64_t> completions;
    std::deque<State::Failure> failures;
    {
        const std::scoped_lock lock(state_->mutex);
        playbackStarts.swap(state_->playbackStarts);
        speechTexts.swap(state_->speechTexts);
        completions.swap(state_->completions);
        failures.swap(state_->failures);
    }
    if (playbackStartedCallback_)
    {
        for (const std::uint64_t requestId : playbackStarts)
        {
            try
            {
                playbackStartedCallback_(requestId);
            }
            catch (...)
            {
                state_->Log(L"Playback started callback failed", requestId);
            }
        }
    }
    if (speechTextCallback_)
    {
        for (const auto& cue : speechTexts)
        {
            try
            {
                speechTextCallback_(cue.requestId, cue.text);
            }
            catch (...)
            {
                state_->Log(L"Speech text callback failed", cue.requestId);
            }
        }
    }
    if (completionCallback_)
    {
        for (const std::uint64_t requestId : completions)
        {
            try
            {
                completionCallback_(requestId);
            }
            catch (...)
            {
                state_->Log(L"Playback completion callback failed", requestId);
            }
        }
    }
    if (failureCallback_)
    {
        for (const State::Failure& failure : failures)
        {
            try
            {
                failureCallback_(failure.requestId, failure.diagnostic);
            }
            catch (...)
            {
                state_->Log(L"Playback failure callback failed", failure.requestId);
            }
        }
    }
}

void PcmPlayer::AudioThreadMain(const std::shared_ptr<State>& state) noexcept
{
    state->Log(L"Audio thread entered");

    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = Channels;
    format.nSamplesPerSec = SampleRate;
    format.nAvgBytesPerSec = AverageBytesPerSecond;
    format.nBlockAlign = BlockAlign;
    format.wBitsPerSample = BitsPerSample;
    format.cbSize = 0;

    HWAVEOUT waveOut = nullptr;
    std::list<std::unique_ptr<SubmittedBuffer>> activeBuffers;
    std::uint64_t currentRequestId = 0;
    std::uint64_t statsLoggedRequestId = 0;
    ULONGLONG currentStreamStartedAtTick = 0;
    std::uint64_t pcmChunksCompleted = 0;
    std::uint64_t underrunCount = 0;
    ULONGLONG underrunStartedAtTick = 0;
    std::uint64_t totalRebufferWaitMs = 0;
    std::uint64_t maxRebufferWaitMs = 0;
    std::uint64_t prebufferQueuedPcmMs = 0;
    std::size_t prebufferChunksBuffered = 0;
    bool playbackStarted = false;
    bool devicePaused = false;
    bool nonSilentPlaybackStarted = false;
    bool playbackStartNotified = false;
    PcmSpeechTimeline speechTimeline;
    bool prebufferReady = false;
    bool underrunActive = false;
    PlaybackSettings currentSettings;
    std::uint64_t submittedSamples = 0;
    PcmSpeechEnvelope::PositionCounter positionCounter;
    UINT positionType = 0;

    const auto openWaveOut = [&](std::uint64_t requestId)
    {
        if (std::any_of(activeBuffers.begin(), activeBuffers.end(),
            [requestId](const auto& buffer) { return buffer->requestId != requestId; }))
        {
            // Never restart buffers retained by a driver after cancellation.
            return false;
        }
        if (waveOut == nullptr)
        {
            std::wostringstream beginMessage;
            beginMessage << L"waveOutOpen begin: format_tag=" << format.wFormatTag
                         << L" channels=" << format.nChannels
                         << L" sample_rate=" << format.nSamplesPerSec
                         << L" bits_per_sample=" << format.wBitsPerSample
                         << L" block_align=" << format.nBlockAlign
                         << L" avg_bytes_per_sec=" << format.nAvgBytesPerSec
                         << L" cb_size=" << format.cbSize
                         << L" callback=CALLBACK_EVENT";
            state->Log(beginMessage.str(), requestId);

            const MMRESULT result = waveOutOpen(
                &waveOut,
                WAVE_MAPPER,
                &format,
                reinterpret_cast<DWORD_PTR>(state->playbackEvent),
                0,
                CALLBACK_EVENT);
            state->Log(FormatMmResult(L"waveOutOpen", result), requestId);
            if (result != MMSYSERR_NOERROR)
            {
                waveOut = nullptr;
                return false;
            }
        }

        // waveOutWrite starts playback immediately unless the device is paused.
        // Hold it paused while every chunk is processed and queued, including
        // when a handle is reused after reset (pause state is not assumed).
        if (currentSettings.waitForCompleteReply && !devicePaused)
        {
            const MMRESULT result = waveOutPause(waveOut);
            state->Log(FormatMmResult(L"waveOutPause", result), requestId);
            if (result != MMSYSERR_NOERROR) return false;
            devicePaused = true;
        }

        return true;
    };

    const auto unprepareBuffer = [&](SubmittedBuffer& buffer)
    {
        const MMRESULT result = waveOutUnprepareHeader(
            waveOut,
            &buffer.header,
            sizeof(buffer.header));
        if (result != MMSYSERR_NOERROR)
        {
            state->Log(
                FormatMmResult(L"waveOutUnprepareHeader", result),
                buffer.requestId);
        }
        return result == MMSYSERR_NOERROR;
    };

    const auto releaseFinishedBuffers = [&]()
    {
        if (waveOut == nullptr)
        {
            return;
        }
        for (auto iterator = activeBuffers.begin(); iterator != activeBuffers.end();)
        {
            SubmittedBuffer& buffer = **iterator;
            if ((buffer.header.dwFlags & WHDR_DONE) == 0)
            {
                ++iterator;
                continue;
            }

            if (!unprepareBuffer(buffer))
            {
                ++iterator;
                continue;
            }
            if (buffer.requestId == currentRequestId)
            {
                ++pcmChunksCompleted;
            }
            iterator = activeBuffers.erase(iterator);
        }
    };

    const auto resetPlayback = [&](std::uint64_t requestId)
    {
        devicePaused = false;
        submittedSamples = 0;
        positionCounter = {};
        positionType = 0;
        if (waveOut == nullptr)
        {
            playbackStarted = false;
            return;
        }

        const MMRESULT resetResult = waveOutReset(waveOut);
        state->Log(FormatMmResult(L"waveOutReset", resetResult), requestId);
        if (resetResult == MMSYSERR_NOERROR)
        {
            for (auto iterator = activeBuffers.begin(); iterator != activeBuffers.end();)
            {
                SubmittedBuffer& buffer = **iterator;
                if (!unprepareBuffer(buffer))
                {
                    ++iterator;
                    continue;
                }
                iterator = activeBuffers.erase(iterator);
            }
        }
        if (playbackStarted)
        {
            state->Log(L"Playback stopped", requestId);
        }
        playbackStarted = false;
    };

    const auto closeWaveOut = [&](std::uint64_t requestId)
    {
        if (waveOut == nullptr || !activeBuffers.empty())
        {
            return;
        }
        const MMRESULT result = waveOutClose(waveOut);
        state->Log(FormatMmResult(L"waveOutClose", result), requestId);
        if (result == MMSYSERR_NOERROR)
        {
            waveOut = nullptr;
            devicePaused = false;
        }
    };

    const auto logFirstPcmStats = [&](const SubmittedBuffer& buffer)
    {
        if (statsLoggedRequestId == buffer.requestId)
        {
            return;
        }
        statsLoggedRequestId = buffer.requestId;

        std::int16_t minimumSample = std::numeric_limits<std::int16_t>::max();
        std::int16_t maximumSample = std::numeric_limits<std::int16_t>::min();
        std::int32_t peak = 0;
        for (std::size_t offset = 0; offset < buffer.bytes.size(); offset += 2U)
        {
            std::int16_t sample = 0;
            std::memcpy(&sample, buffer.bytes.data() + offset, sizeof(sample));
            minimumSample = std::min(minimumSample, sample);
            maximumSample = std::max(maximumSample, sample);
            const std::int32_t magnitude = sample < 0
                ? -static_cast<std::int32_t>(sample)
                : static_cast<std::int32_t>(sample);
            peak = std::max(peak, magnitude);
        }

        std::wostringstream message;
        message << L"PCM stats: bytes=" << buffer.bytes.size()
                << L" samples=" << (buffer.bytes.size() / 2U)
                << L" min=" << minimumSample
                << L" max=" << maximumSample
                << L" peak=" << peak;
        if (peak == 0)
        {
            message << L" silence=true";
        }
        state->Log(message.str(), buffer.requestId);
    };

    const HANDLE waitHandles[] = {state->changedEvent, state->playbackEvent};
    while (true)
    {
        const DWORD waitResult = WaitForMultipleObjects(
            static_cast<DWORD>(std::size(waitHandles)),
            waitHandles,
            FALSE,
            activeBuffers.empty() ? INFINITE : EnvelopeUpdateMs);
        if (waitResult == WAIT_FAILED)
        {
            std::wostringstream message;
            message << L"PcmPlayer event wait failed; GetLastError=" << GetLastError();
            state->Log(message.str(), currentRequestId);
            if (currentRequestId != 0)
            {
                state->NotifyFailure(
                    currentRequestId,
                    L"音频播放线程异常退出，请重新启动 AI Friends 后重试。");
            }
            break;
        }

        releaseFinishedBuffers();

        std::unique_lock lock(state->mutex);
        // Called with the state lock held. A failed packet invalidates the
        // entire reply; never play a successfully queued prefix with words lost.
        const auto failCurrentStream = [&](std::wstring_view diagnostic)
        {
            const std::uint64_t failedRequestId = currentRequestId;
            const bool notify = failedRequestId != 0
                && failedRequestId == state->desiredRequestId
                && !state->resetRequested && !state->stopping;
            if (notify)
            {
                state->desiredRequestId = 0;
                state->desiredStreamStartedAtTick = 0;
                state->pending.clear();
                state->pendingBytes = 0;
                state->inputComplete = false;
                state->resetRequested = true;
                state->playbackLevel = 0.0f;
                state->hasPlayingSample = false;
            }
            lock.unlock();
            resetPlayback(failedRequestId);
            closeWaveOut(failedRequestId);
            if (notify) state->NotifyFailure(failedRequestId, std::wstring(diagnostic));
            state->SignalChange();
            lock.lock();
        };
        if (state->stopping)
        {
            lock.unlock();
            resetPlayback(currentRequestId);
            closeWaveOut(currentRequestId);
            break;
        }

        if (state->resetRequested)
        {
            const std::uint64_t resetRequestId = currentRequestId;
            currentRequestId = state->desiredRequestId;
            currentSettings = state->desiredSettings;
            currentStreamStartedAtTick = state->desiredStreamStartedAtTick;
            statsLoggedRequestId = 0;
            pcmChunksCompleted = 0;
            underrunCount = 0;
            underrunStartedAtTick = 0;
            totalRebufferWaitMs = 0;
            maxRebufferWaitMs = 0;
            prebufferQueuedPcmMs = 0;
            prebufferChunksBuffered = 0;
            prebufferReady = false;
            underrunActive = false;
            nonSilentPlaybackStarted = false;
            playbackStartNotified = false;
            speechTimeline = {};
            state->resetRequested = false;
            lock.unlock();
            resetPlayback(resetRequestId);
            closeWaveOut(resetRequestId);
            lock.lock();
            if (state->resetRequested)
            {
                continue;
            }
        }

        // Detect depletion before submitting new arrivals. Otherwise a late
        // packet can hide the underrun and immediately cause another short burst.
        if (currentRequestId != 0 && playbackStarted && activeBuffers.empty()
            && !underrunActive && (!state->inputComplete || !state->pending.empty()))
        {
            underrunActive = true;
            underrunStartedAtTick = GetTickCount64();
            prebufferReady = false;
            ++underrunCount;
            state->buffering.OnUnderrun();
            std::wostringstream message;
            message << L"UNDERRUN underrun_count=" << underrunCount
                    << L" pcm_chunks_received=" << state->pcmChunksReceived
                    << L" pcm_chunks_completed=" << pcmChunksCompleted
                    << L" rebuffer_target_ms=" << state->buffering.TargetMs();
            lock.unlock();
            state->Log(message.str(), currentRequestId);
            lock.lock();
            if (state->resetRequested || state->stopping)
            {
                continue;
            }
        }

        if (currentRequestId != 0 && !prebufferReady && !state->pending.empty())
        {
            const std::uint64_t queuedBytes = state->pendingBytes;
            if (state->buffering.Ready(queuedBytes, state->inputComplete))
            {
                prebufferQueuedPcmMs =
                    queuedBytes * 1000ULL / AverageBytesPerSecond;
                prebufferChunksBuffered = static_cast<std::size_t>(std::count_if(
                    state->pending.begin(), state->pending.end(),
                    [](const State::PendingChunk& chunk) { return !chunk.bytes.empty(); }));
                prebufferReady = true;
            }
        }

        while (!state->pending.empty()
            && (prebufferReady || !state->pending.front().text.empty()))
        {
            if (state->resetRequested || state->stopping)
            {
                break;
            }

            State::PendingChunk chunk = std::move(state->pending.front());
            state->pending.pop_front();
            state->pendingBytes -= static_cast<std::uint64_t>(chunk.bytes.size());
            if (chunk.requestId != currentRequestId)
            {
                const std::uint64_t staleRequestId = chunk.requestId;
                lock.unlock();
                state->Log(L"PCM dropped: stale_request", staleRequestId);
                lock.lock();
                continue;
            }

            if (!chunk.text.empty())
            {
                speechTimeline.Add(submittedSamples, std::move(chunk.text));
                continue;
            }

            lock.unlock();

            if (!PcmAudioProcessor::Process(
                    chunk.bytes,
                    currentSettings.playbackRate,
                    currentSettings.pitchSemitones))
            {
                state->Log(
                    L"PCM DSP failed; submitting the original buffer",
                    chunk.requestId);
            }
            if (std::abs(currentSettings.volume - 1.0f) > PlaybackSettingEpsilon)
            {
                ApplyVolume(chunk.bytes, currentSettings.volume);
            }
            const bool hasNonZeroSample = HasNonZeroSample(chunk.bytes);

            auto buffer = std::make_unique<SubmittedBuffer>(
                chunk.requestId,
                std::move(chunk.bytes));
            logFirstPcmStats(*buffer);

            lock.lock();
            if (state->resetRequested || state->stopping
                || currentRequestId != state->desiredRequestId)
            {
                break;
            }
            lock.unlock();

            if (!openWaveOut(buffer->requestId))
            {
                state->Log(L"Reply preparation failed: waveOutOpen_or_pause", buffer->requestId);
                lock.lock();
                failCurrentStream(L"无法准备音频设备，本次语音未播放，请检查输出设备后重试。");
                break;
            }

            const MMRESULT prepareResult = waveOutPrepareHeader(
                waveOut,
                &buffer->header,
                sizeof(buffer->header));
            if (prepareResult != MMSYSERR_NOERROR)
            {
                state->Log(
                    FormatMmResult(L"waveOutPrepareHeader", prepareResult),
                    buffer->requestId);
                lock.lock();
                failCurrentStream(L"音频缓冲准备失败，本次语音已取消，请重试。");
                break;
            }

            const MMRESULT writeResult = waveOutWrite(
                waveOut,
                &buffer->header,
                sizeof(buffer->header));
            if (writeResult != MMSYSERR_NOERROR)
            {
                state->Log(
                    FormatMmResult(L"waveOutWrite", writeResult),
                    buffer->requestId);
                if (!unprepareBuffer(*buffer))
                {
                    activeBuffers.push_back(std::move(buffer));
                }
                lock.lock();
                failCurrentStream(L"音频提交失败，本次语音已取消，请重试。");
                break;
            }

            const std::uint64_t submittedRequestId = buffer->requestId;
            buffer->firstSample = submittedSamples;
            submittedSamples += buffer->bytes.size() / BlockAlign;
            activeBuffers.push_back(std::move(buffer));
            if (underrunActive)
            {
                const std::uint64_t waitMs = GetTickCount64() - underrunStartedAtTick;
                totalRebufferWaitMs += waitMs;
                maxRebufferWaitMs = std::max(maxRebufferWaitMs, waitMs);
                std::wostringstream message;
                message << L"rebuffer_ready wait_ms=" << waitMs
                        << L" queued_pcm_ms=" << prebufferQueuedPcmMs;
                state->Log(message.str(), submittedRequestId);
            }
            underrunActive = false;
            if (!playbackStarted && !currentSettings.waitForCompleteReply)
            {
                playbackStarted = true;
                const ULONGLONG waitingMs = currentStreamStartedAtTick == 0
                    ? 0
                    : GetTickCount64() - currentStreamStartedAtTick;
                std::wostringstream message;
                message << L"prebuffer_ready queued_pcm_ms="
                        << prebufferQueuedPcmMs
                        << L" pcm_chunks_buffered="
                        << prebufferChunksBuffered
                        << L" time_waiting_ms=" << waitingMs;
                state->Log(message.str(), submittedRequestId);
                state->Log(L"Playback started", submittedRequestId);
            }
            if (hasNonZeroSample && !nonSilentPlaybackStarted)
            {
                nonSilentPlaybackStarted = true;
            }
            lock.lock();
        }

        if (state->resetRequested || state->stopping
            || currentRequestId != state->desiredRequestId)
        {
            continue;
        }

        if (devicePaused && state->inputComplete && state->pending.empty()
            && !activeBuffers.empty())
        {
            // Hold the mutex across restart so cancellation/new requests cannot
            // slip between the last identity check and audible device playback.
            const MMRESULT result = waveOutRestart(waveOut);
            state->Log(FormatMmResult(L"waveOutRestart", result), currentRequestId);
            if (result != MMSYSERR_NOERROR)
            {
                failCurrentStream(L"音频设备无法开始播放，本次语音已取消，请重试。");
                continue;
            }
            devicePaused = false;
            playbackStarted = true;
            const ULONGLONG waitingMs = currentStreamStartedAtTick == 0
                ? 0 : GetTickCount64() - currentStreamStartedAtTick;
            std::wostringstream message;
            message << L"continuous_reply_ready time_waiting_ms=" << waitingMs
                    << L" output_pcm_ms=" << submittedSamples * 1000ULL / SampleRate
                    << L" pcm_chunks_buffered=" << activeBuffers.size();
            state->Log(message.str(), currentRequestId);
            state->Log(L"Playback started", currentRequestId);
        }

        state->playbackLevel = 0.0f;
        state->hasPlayingSample = false;
        std::optional<std::wstring> playingText;
        if (waveOut != nullptr && playbackStarted && !devicePaused && !activeBuffers.empty()
            && currentRequestId == state->desiredRequestId
            && !state->resetRequested && !state->stopping)
        {
            MMTIME position{};
            position.wType = TIME_SAMPLES;
            if (waveOutGetPosition(waveOut, &position, sizeof(position))
                    == MMSYSERR_NOERROR
                && (positionType == 0 || positionType == position.wType))
            {
                std::uint64_t samplePosition = 0;
                bool positionAvailable = true;
                switch (position.wType)
                {
                case TIME_SAMPLES:
                    samplePosition = positionCounter.Extend(position.u.sample);
                    break;
                case TIME_BYTES:
                    samplePosition = positionCounter.Extend(position.u.cb) / BlockAlign;
                    break;
                case TIME_MS:
                    samplePosition = positionCounter.Extend(position.u.ms) * SampleRate / 1000ULL;
                    break;
                default:
                    positionAvailable = false;
                    break;
                }
                if (positionAvailable)
                {
                    positionType = position.wType;
                    for (const auto& buffer : activeBuffers)
                    {
                        if (buffer->requestId == currentRequestId
                            && (buffer->header.dwFlags & WHDR_DONE) == 0
                            && samplePosition > buffer->firstSample
                            && samplePosition - buffer->firstSample
                                < buffer->bytes.size() / BlockAlign)
                        {
                            state->playbackLevel = PcmSpeechEnvelope::LevelAt(
                                buffer->bytes, samplePosition - buffer->firstSample);
                            state->hasPlayingSample = true;
                            // The cursor counts consumed samples. At a boundary
                            // it can still be stationary after the previous
                            // sentence; wait until a sample of this one played.
                            playingText = speechTimeline.Advance(samplePosition - 1);
                            break;
                        }
                    }
                }
            }
        }

        const bool notifyStart = state->hasPlayingSample
            && nonSilentPlaybackStarted && !playbackStartNotified;
        if (notifyStart || playingText)
        {
            playbackStartNotified = playbackStartNotified || notifyStart;
            lock.unlock();
            if (notifyStart)
            {
                state->NotifyPlaybackStarted(currentRequestId);
            }
            if (playingText)
            {
                state->NotifySpeechText(currentRequestId, std::move(*playingText));
            }
            lock.lock();
            if (state->resetRequested || state->stopping)
            {
                continue;
            }
        }

        const bool completed = currentRequestId != 0
            && currentRequestId == state->desiredRequestId
            && !state->resetRequested && !state->stopping
            && state->inputComplete
            && state->pending.empty()
            && activeBuffers.empty();
        if (completed)
        {
            const std::uint64_t completedRequestId = currentRequestId;
            const std::uint64_t totalPcmMs =
                state->totalPcmBytesReceived * 1000ULL / AverageBytesPerSecond;
            const std::uint64_t chunksReceived = state->pcmChunksReceived;
            const bool playbackSucceeded = nonSilentPlaybackStarted;
            currentRequestId = 0;
            state->desiredRequestId = 0;
            state->desiredStreamStartedAtTick = 0;
            state->inputComplete = false;
            state->playbackLevel = 0.0f;
            state->hasPlayingSample = false;
            if (playbackStarted)
            {
                state->Log(L"Playback stopped", completedRequestId);
                playbackStarted = false;
            }
            lock.unlock();
            std::wostringstream message;
            message << L"playback_complete underrun_count=" << underrunCount
                    << L" total_rebuffer_wait_ms=" << totalRebufferWaitMs
                    << L" max_rebuffer_wait_ms=" << maxRebufferWaitMs
                    << L" pcm_chunks_received=" << chunksReceived
                    << L" pcm_chunks_completed=" << pcmChunksCompleted
                    << L" total_pcm_ms=" << totalPcmMs;
            state->Log(message.str(), completedRequestId);
            closeWaveOut(completedRequestId);
            if (playbackSucceeded)
            {
                state->NotifyCompletion(completedRequestId);
            }
            else
            {
                state->NotifyFailure(
                    completedRequestId,
                    L"没有非静音音频成功提交到 Windows 播放设备，请检查输出设备和音量后重试。");
            }
        }
    }

    {
        const std::scoped_lock lock(state->mutex);
        state->playbackLevel = 0.0f;
        state->hasPlayingSample = false;
    }

    if (waveOut != nullptr)
    {
        resetPlayback(currentRequestId);
        releaseFinishedBuffers();
        closeWaveOut(currentRequestId);
    }
    if (waveOut != nullptr)
    {
        state->Log(
            L"waveOut handle retained because buffers could not be released",
            currentRequestId);
        for (auto& buffer : activeBuffers)
        {
            static_cast<void>(buffer.release());
        }
        activeBuffers.clear();
        state->playbackEvent = nullptr;
    }
}
