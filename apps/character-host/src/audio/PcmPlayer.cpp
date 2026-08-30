#include "audio/PcmPlayer.h"

#include <Windows.h>
#include <mmsystem.h>

#include <algorithm>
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
    std::deque<std::uint64_t> completions;
    DiagnosticCallback diagnosticCallback;
    HANDLE changedEvent = nullptr;
    HANDLE playbackEvent = nullptr;
    DWORD changedEventCreationError = ERROR_SUCCESS;
    DWORD playbackEventCreationError = ERROR_SUCCESS;
    DWORD uiThreadId = 0;
    std::uint64_t desiredRequestId = 0;
    bool inputComplete = false;
    bool resetRequested = false;
    bool stopping = false;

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

void PcmPlayer::BeginStream(std::uint64_t requestId) noexcept
{
    if (!started_ || requestId == 0)
    {
        return;
    }
    {
        const std::scoped_lock lock(state_->mutex);
        state_->desiredRequestId = requestId;
        state_->pending.clear();
        state_->inputComplete = false;
        state_->resetRequested = true;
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
    bool staleRequest = false;
    {
        const std::scoped_lock lock(state_->mutex);
        if (requestId != state_->desiredRequestId)
        {
            staleRequest = true;
        }
        else
        {
            state_->pending.push_back(State::PendingChunk{
                requestId,
                std::move(pcmBytes)});
        }
    }

    if (staleRequest)
    {
        state_->Log(L"PCM dropped: stale_request", requestId);
        return;
    }

    std::wostringstream message;
    message << L"Submit queued: bytes=" << byteCount;
    state_->Log(message.str(), requestId);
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
        state_->pending.clear();
        state_->inputComplete = false;
        state_->resetRequested = true;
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
        state_->pending.clear();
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

void PcmPlayer::DrainCompletions() noexcept
{
    std::deque<std::uint64_t> completions;
    {
        const std::scoped_lock lock(state_->mutex);
        completions.swap(state_->completions);
    }
    if (!completionCallback_)
    {
        return;
    }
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
    bool playbackStarted = false;

    const auto openWaveOut = [&](std::uint64_t requestId)
    {
        if (waveOut != nullptr)
        {
            return true;
        }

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
        return true;
    };

    const auto unprepareBuffer = [&](SubmittedBuffer& buffer)
    {
        const MMRESULT result = waveOutUnprepareHeader(
            waveOut,
            &buffer.header,
            sizeof(buffer.header));
        state->Log(
            FormatMmResult(L"waveOutUnprepareHeader", result),
            buffer.requestId);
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

            state->Log(L"WHDR_DONE received", buffer.requestId);
            if (!unprepareBuffer(buffer))
            {
                ++iterator;
                continue;
            }
            iterator = activeBuffers.erase(iterator);
        }
    };

    const auto resetPlayback = [&](std::uint64_t requestId)
    {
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
                if ((buffer.header.dwFlags & WHDR_DONE) != 0)
                {
                    state->Log(L"WHDR_DONE received", buffer.requestId);
                }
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
            INFINITE);
        if (waitResult == WAIT_FAILED)
        {
            std::wostringstream message;
            message << L"PcmPlayer event wait failed; GetLastError=" << GetLastError();
            state->Log(message.str(), currentRequestId);
            break;
        }

        releaseFinishedBuffers();

        std::unique_lock lock(state->mutex);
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
            statsLoggedRequestId = 0;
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

        while (!state->pending.empty())
        {
            if (state->resetRequested || state->stopping)
            {
                break;
            }

            State::PendingChunk chunk = std::move(state->pending.front());
            state->pending.pop_front();
            if (chunk.requestId != currentRequestId)
            {
                const std::uint64_t staleRequestId = chunk.requestId;
                lock.unlock();
                state->Log(L"PCM dropped: stale_request", staleRequestId);
                lock.lock();
                continue;
            }

            const std::size_t byteCount = chunk.bytes.size();
            lock.unlock();

            std::wostringstream dequeueMessage;
            dequeueMessage << L"Audio thread dequeued PCM: bytes=" << byteCount;
            state->Log(dequeueMessage.str(), chunk.requestId);

            auto buffer = std::make_unique<SubmittedBuffer>(
                chunk.requestId,
                std::move(chunk.bytes));
            logFirstPcmStats(*buffer);

            if (!openWaveOut(buffer->requestId))
            {
                state->Log(L"PCM dropped: waveOutOpen_failed", buffer->requestId);
                lock.lock();
                continue;
            }

            const MMRESULT prepareResult = waveOutPrepareHeader(
                waveOut,
                &buffer->header,
                sizeof(buffer->header));
            state->Log(
                FormatMmResult(L"waveOutPrepareHeader", prepareResult),
                buffer->requestId);
            if (prepareResult != MMSYSERR_NOERROR)
            {
                lock.lock();
                continue;
            }

            const MMRESULT writeResult = waveOutWrite(
                waveOut,
                &buffer->header,
                sizeof(buffer->header));
            state->Log(
                FormatMmResult(L"waveOutWrite", writeResult),
                buffer->requestId);
            if (writeResult != MMSYSERR_NOERROR)
            {
                if (!unprepareBuffer(*buffer))
                {
                    activeBuffers.push_back(std::move(buffer));
                }
                lock.lock();
                continue;
            }

            const std::uint64_t submittedRequestId = buffer->requestId;
            activeBuffers.push_back(std::move(buffer));
            state->Log(L"Playback buffer submitted", submittedRequestId);
            if (!playbackStarted)
            {
                playbackStarted = true;
                state->Log(L"Playback started", submittedRequestId);
            }
            lock.lock();
        }

        const bool completed = currentRequestId != 0
            && state->inputComplete
            && state->pending.empty()
            && activeBuffers.empty();
        if (completed)
        {
            const std::uint64_t completedRequestId = currentRequestId;
            currentRequestId = 0;
            state->desiredRequestId = 0;
            state->inputComplete = false;
            if (playbackStarted)
            {
                state->Log(L"Playback stopped", completedRequestId);
                playbackStarted = false;
            }
            lock.unlock();
            closeWaveOut(completedRequestId);
            state->NotifyCompletion(completedRequestId);
        }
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
