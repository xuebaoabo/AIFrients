#include "tts/TtsWorkerClient.h"

#include "TtsIpcProtocol.h"
#include "tts/TtsModelRegistry.h"
#include "memory/MemoryJson.h"

#include <Windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <exception>
#include <limits>
#include <mutex>
#include <sstream>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace
{
constexpr wchar_t PythonEnvironmentVariable[] = L"AI_FRIENDS_TTS_PYTHON";
constexpr ULONGLONG WorkerConnectTimeoutMilliseconds = 30ULL * 1000ULL;
constexpr ULONGLONG WorkerReadyTimeoutMilliseconds = 10ULL * 60ULL * 1000ULL;

void Log(const wchar_t* message) noexcept
{
    OutputDebugStringW(L"TTS: ");
    OutputDebugStringW(message);
    OutputDebugStringW(L"\n");
}

void LogError(const wchar_t* operation, DWORD error) noexcept
{
    std::wostringstream message;
    message << L"TTS: " << operation << L" failed; GetLastError=" << error << L".\n";
    OutputDebugStringW(message.str().c_str());
}

void LogResolvedStartupPaths(
    const std::filesystem::path& python,
    const std::filesystem::path& script,
    const std::filesystem::path& workingDirectory,
    const std::filesystem::path& logPath) noexcept
{
    std::wostringstream message;
    message << L"TTS: Resolved startup paths: python=\"" << python.native()
            << L"\", worker=\"" << script.native()
            << L"\", working_directory=\"" << workingDirectory.native()
            << L"\", log=\"" << logPath.native() << L"\".\n";
    OutputDebugStringW(message.str().c_str());
}

std::wstring GetEnvironmentValue(const wchar_t* name)
{
    const DWORD required = GetEnvironmentVariableW(name, nullptr, 0);
    if (required == 0)
    {
        return {};
    }

    std::wstring value(required, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), required);
    if (written == 0 || written >= required)
    {
        return {};
    }
    value.resize(written);
    return value;
}

const char* GetTtsRuntimePathDiagnosticUtf8(
    TtsRuntimePathStatus status) noexcept
{
    switch (status)
    {
    case TtsRuntimePathStatus::Available:
        return "TTS runtime paths are available.";
    case TtsRuntimePathStatus::PythonUnavailable:
        return "TTS Python executable is unavailable.";
    case TtsRuntimePathStatus::WorkerDirectoryUnavailable:
        return "TTS worker directory is unavailable.";
    case TtsRuntimePathStatus::WorkerScriptUnavailable:
        return "TTS worker script is unavailable.";
    case TtsRuntimePathStatus::ModelDirectoryUnavailable:
        return "TTS model directory is unavailable.";
    case TtsRuntimePathStatus::BenchmarkDirectoryUnavailable:
        return "TTS benchmark directory is unavailable.";
    case TtsRuntimePathStatus::VoiceWavUnavailable:
        return "TTS voice reference WAV is unavailable.";
    }
    return "TTS runtime paths are unavailable.";
}

void EnsureLogDirectory(const std::filesystem::path& directory) noexcept
{
    try
    {
        if (directory.empty())
        {
            return;
        }

        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (!error)
        {
            return;
        }
    }
    catch (...)
    {
    }
    Log(L"Could not create the TTS log directory; file logging may be unavailable.");
}

std::wstring QuoteCommandLineArgument(std::wstring_view argument)
{
    std::wstring result = L"\"";
    std::size_t backslashes = 0;
    for (const wchar_t character : argument)
    {
        if (character == L'\\')
        {
            ++backslashes;
            continue;
        }
        if (character == L'\"')
        {
            result.append(backslashes * 2 + 1, L'\\');
            result.push_back(character);
            backslashes = 0;
            continue;
        }
        result.append(backslashes, L'\\');
        backslashes = 0;
        result.push_back(character);
    }
    result.append(backslashes * 2, L'\\');
    result.push_back(L'\"');
    return result;
}

std::vector<std::uint8_t> ToUtf8(std::wstring_view text)
{
    if (text.empty())
    {
        return {};
    }
    if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
    {
        return {};
    }
    const int required = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        text.data(),
        static_cast<int>(text.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (required <= 0)
    {
        return {};
    }

    std::vector<std::uint8_t> result(static_cast<std::size_t>(required));
    if (WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            text.data(),
            static_cast<int>(text.size()),
            reinterpret_cast<char*>(result.data()),
            required,
            nullptr,
            nullptr) != required)
    {
        return {};
    }
    return result;
}

void AppendUint32LittleEndian(
    std::vector<std::uint8_t>& destination,
    std::uint32_t value)
{
    destination.push_back(static_cast<std::uint8_t>(value & 0xFFU));
    destination.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    destination.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
    destination.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
}

void AppendUint64LittleEndian(
    std::vector<std::uint8_t>& destination,
    std::uint64_t value)
{
    AppendUint32LittleEndian(
        destination,
        static_cast<std::uint32_t>(value & 0xFFFFFFFFULL));
    AppendUint32LittleEndian(
        destination,
        static_cast<std::uint32_t>(value >> 32U));
}

std::uint32_t EncodeSpeakScalar(float value) noexcept
{
    return static_cast<std::uint32_t>(std::lround(
        static_cast<double>(value)
        * static_cast<double>(TtsIpcProtocol::SpeakPayloadScalarScale)));
}

void WriteLogLine(HANDLE logFile, std::wstring_view text) noexcept
{
    if (logFile == INVALID_HANDLE_VALUE)
    {
        return;
    }
    const std::vector<std::uint8_t> bytes = ToUtf8(text);
    if (bytes.empty())
    {
        return;
    }
    DWORD written = 0;
    static_cast<void>(WriteFile(
        logFile,
        bytes.data(),
        static_cast<DWORD>(bytes.size()),
        &written,
        nullptr));
}

void AppendLogLine(
    const std::filesystem::path& logPath,
    std::wstring_view text) noexcept
{
    const HANDLE logFile = CreateFileW(
        logPath.c_str(),
        FILE_APPEND_DATA,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (logFile == INVALID_HANDLE_VALUE)
    {
        return;
    }
    WriteLogLine(logFile, text);
    CloseHandle(logFile);
}

enum class IoProgress
{
    Pending,
    Completed,
};

struct IoTrace final
{
    using Callback = void (*)(void*, IoProgress) noexcept;

    void* context = nullptr;
    Callback callback = nullptr;
    bool pendingReported = false;

    void ReportPending() noexcept
    {
        if (!pendingReported && callback != nullptr)
        {
            pendingReported = true;
            callback(context, IoProgress::Pending);
        }
    }

    void ReportCompleted() const noexcept
    {
        if (callback != nullptr)
        {
            callback(context, IoProgress::Completed);
        }
    }
};

class OverlappedOperation final
{
public:
    OverlappedOperation() noexcept
        : event_(CreateEventW(nullptr, TRUE, FALSE, nullptr))
    {
        creationError_ = event_ == nullptr ? GetLastError() : ERROR_SUCCESS;
        overlapped_.hEvent = event_;
    }

    ~OverlappedOperation()
    {
        if (event_ != nullptr)
        {
            CloseHandle(event_);
        }
    }

    OverlappedOperation(const OverlappedOperation&) = delete;
    OverlappedOperation& operator=(const OverlappedOperation&) = delete;

    bool IsValid() const noexcept
    {
        return event_ != nullptr;
    }

    HANDLE Event() const noexcept
    {
        return event_;
    }

    DWORD CreationError() const noexcept
    {
        return creationError_;
    }

    OVERLAPPED* Reset(DWORD& error) noexcept
    {
        if (event_ == nullptr)
        {
            error = ERROR_INVALID_HANDLE;
            return nullptr;
        }
        if (!ResetEvent(event_))
        {
            error = GetLastError();
            return nullptr;
        }
        overlapped_ = {};
        overlapped_.hEvent = event_;
        error = ERROR_SUCCESS;
        return &overlapped_;
    }

    OVERLAPPED* Get() noexcept
    {
        return &overlapped_;
    }

private:
    HANDLE event_ = nullptr;
    DWORD creationError_ = ERROR_SUCCESS;
    OVERLAPPED overlapped_{};
};

bool CompleteOverlappedTransfer(
    HANDLE pipe,
    OverlappedOperation& operation,
    BOOL started,
    DWORD& transferred,
    DWORD& error,
    IoTrace* trace) noexcept
{
    if (started)
    {
        error = ERROR_SUCCESS;
        return true;
    }

    error = GetLastError();
    if (error != ERROR_IO_PENDING)
    {
        return false;
    }

    if (trace != nullptr)
    {
        trace->ReportPending();
    }
    if (!GetOverlappedResult(pipe, operation.Get(), &transferred, TRUE))
    {
        error = GetLastError();
        return false;
    }
    error = ERROR_SUCCESS;
    return true;
}

bool WriteExactOverlapped(
    HANDLE pipe,
    const void* data,
    std::size_t length,
    OverlappedOperation& operation,
    DWORD& error,
    std::mutex& pipeLifecycleMutex,
    const std::atomic<HANDLE>& publishedPipe,
    IoTrace* trace = nullptr) noexcept
{
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::size_t offset = 0;
    while (offset < length)
    {
        OVERLAPPED* overlapped = operation.Reset(error);
        if (overlapped == nullptr)
        {
            return false;
        }
        const DWORD toWrite = static_cast<DWORD>(
            (std::min)(length - offset, static_cast<std::size_t>(MAXDWORD)));
        DWORD written = 0;
        BOOL started = FALSE;
        {
            const std::scoped_lock lock(pipeLifecycleMutex);
            if (publishedPipe.load(std::memory_order_acquire) != pipe)
            {
                error = ERROR_PIPE_NOT_CONNECTED;
                return false;
            }
            started = WriteFile(
                pipe,
                bytes + offset,
                toWrite,
                &written,
                overlapped);
        }
        if (!CompleteOverlappedTransfer(
                pipe,
                operation,
                started,
                written,
                error,
                trace))
        {
            return false;
        }
        if (written == 0)
        {
            error = ERROR_WRITE_FAULT;
            return false;
        }
        offset += written;
    }
    error = ERROR_SUCCESS;
    return true;
}

bool ReadExactOverlapped(
    HANDLE pipe,
    void* data,
    std::size_t length,
    OverlappedOperation& operation,
    DWORD& error,
    IoTrace* trace = nullptr) noexcept
{
    auto* bytes = static_cast<std::uint8_t*>(data);
    std::size_t offset = 0;
    while (offset < length)
    {
        OVERLAPPED* overlapped = operation.Reset(error);
        if (overlapped == nullptr)
        {
            return false;
        }
        const DWORD toRead = static_cast<DWORD>(
            (std::min)(length - offset, static_cast<std::size_t>(MAXDWORD)));
        DWORD read = 0;
        const BOOL started = ReadFile(
            pipe,
            bytes + offset,
            toRead,
            &read,
            overlapped);
        if (!CompleteOverlappedTransfer(
                pipe,
                operation,
                started,
                read,
                error,
                trace))
        {
            return false;
        }
        if (read == 0)
        {
            error = ERROR_BROKEN_PIPE;
            return false;
        }
        offset += read;
    }
    error = ERROR_SUCCESS;
    return true;
}

bool TryGetExitedProcessCode(HANDLE process, DWORD& exitCode) noexcept
{
    if (process == nullptr || WaitForSingleObject(process, 0) != WAIT_OBJECT_0)
    {
        return false;
    }
    return GetExitCodeProcess(process, &exitCode) != FALSE;
}

bool ReadWorkerEvent(
    HANDLE pipe,
    OverlappedOperation& readOperation,
    TtsWorkerClient::Event& event,
    std::string& protocolError,
    DWORD& ioError,
    IoTrace* trace = nullptr) noexcept
{
    TtsIpcProtocol::FrameHeader header;
    if (!ReadExactOverlapped(
            pipe,
            &header,
            sizeof(header),
            readOperation,
            ioError,
            trace))
    {
        std::ostringstream diagnostic;
        diagnostic << "Reading the TTS IPC header failed; GetLastError="
                   << ioError << ".";
        protocolError = diagnostic.str();
        return false;
    }
    if (header.magic != TtsIpcProtocol::Magic
        || header.version != TtsIpcProtocol::Version
        || header.reserved != 0)
    {
        protocolError = "Invalid TTS IPC header.";
        return false;
    }

    const bool isPcm = header.messageType == TtsIpcProtocol::MessageType::Pcm;
    const std::uint32_t maximum = isPcm
        ? TtsIpcProtocol::MaximumPcmPayloadBytes
        : TtsIpcProtocol::MaximumControlPayloadBytes;
    if (header.payloadLength > maximum)
    {
        protocolError = "TTS IPC payload is too large.";
        return false;
    }

    event.requestId = header.requestId;
    event.payload.resize(header.payloadLength);
    if (!event.payload.empty()
        && !ReadExactOverlapped(
            pipe,
            event.payload.data(),
            event.payload.size(),
            readOperation,
            ioError,
            trace))
    {
        std::ostringstream diagnostic;
        diagnostic << "Reading the TTS IPC payload failed; GetLastError="
                   << ioError << ".";
        protocolError = diagnostic.str();
        return false;
    }

    switch (header.messageType)
    {
    case TtsIpcProtocol::MessageType::Ready:
        event.type = TtsWorkerClient::EventType::Ready;
        break;
    case TtsIpcProtocol::MessageType::GenerationStarted:
        event.type = TtsWorkerClient::EventType::GenerationStarted;
        break;
    case TtsIpcProtocol::MessageType::Pcm:
        if (header.sampleRate != TtsIpcProtocol::SampleRate
            || header.channels != TtsIpcProtocol::Channels
            || header.sampleFormat != TtsIpcProtocol::SampleFormat::Signed16LittleEndian
            || (header.payloadLength % 2U) != 0)
        {
            protocolError = "Invalid PCM frame metadata.";
            return false;
        }
        event.type = TtsWorkerClient::EventType::Pcm;
        break;
    case TtsIpcProtocol::MessageType::Completed:
        event.type = TtsWorkerClient::EventType::Completed;
        break;
    case TtsIpcProtocol::MessageType::SpeechText:
    {
        if (header.requestId == 0 || event.payload.empty()
            || header.sampleRate != 0 || header.channels != 0
            || header.sampleFormat != TtsIpcProtocol::SampleFormat::None)
        {
            protocolError = "Invalid speech text frame metadata.";
            return false;
        }
        const char* text = reinterpret_cast<const char*>(event.payload.data());
        const int textBytes = static_cast<int>(event.payload.size());
        const int textChars = MultiByteToWideChar(
            CP_UTF8, MB_ERR_INVALID_CHARS, text, textBytes, nullptr, 0);
        if (textChars <= 0)
        {
            protocolError = "Invalid UTF-8 in speech text frame.";
            return false;
        }
        event.speechText.resize(static_cast<std::size_t>(textChars));
        if (MultiByteToWideChar(
                CP_UTF8, MB_ERR_INVALID_CHARS, text, textBytes,
                event.speechText.data(), textChars) != textChars)
        {
            protocolError = "Decoding speech text frame failed.";
            return false;
        }
        event.payload.clear();
        event.type = TtsWorkerClient::EventType::SpeechText;
        break;
    }
    case TtsIpcProtocol::MessageType::Cancelled:
        event.type = TtsWorkerClient::EventType::Cancelled;
        break;
    case TtsIpcProtocol::MessageType::Error:
        event.type = TtsWorkerClient::EventType::Error;
        event.diagnostic.assign(event.payload.begin(), event.payload.end());
        event.payload.clear();
        break;
    default:
        protocolError = "Unexpected TTS worker message.";
        return false;
    }
    if (trace != nullptr)
    {
        trace->ReportCompleted();
    }
    return true;
}
}

struct TtsWorkerClient::State final
{
    struct QueuedEvent final
    {
        std::uint64_t generation = 0;
        Event event;
    };

    struct OutgoingFrame final
    {
        TtsIpcProtocol::MessageType type = TtsIpcProtocol::MessageType::Hello;
        std::uint64_t requestId = 0;
        std::wstring text;
        GenerationOptions generationOptions;
        ULONGLONG startedAtTick = 0;
    };

    std::atomic_bool stopping = false;
    // Retirement suppresses callbacks immediately, while the sender is still
    // alive long enough to deliver the graceful Shutdown frame.
    std::atomic_bool retired = false;
    std::atomic_uint64_t generation = 0;
    std::atomic_bool connected = false;
    std::atomic<HANDLE> pipe = INVALID_HANDLE_VALUE;
    std::mutex pipeLifecycleMutex;
    std::mutex writeMutex;
    std::mutex sendQueueMutex;
    std::condition_variable sendQueueChanged;
    std::deque<OutgoingFrame> outgoingFrames;
    std::atomic_bool logStopping = false;
    std::mutex logQueueMutex;
    std::condition_variable logQueueChanged;
    std::deque<std::wstring> debugLogLines;
    std::mutex eventMutex;
    std::deque<QueuedEvent> events;
    PcmCallback pcmCallback;
    SpeechTextCallback speechTextCallback;
    std::mutex timingMutex;
    std::unordered_map<std::uint64_t, ULONGLONG> requestStartedAtTicks;
    std::mutex processMutex;
    HANDLE process = nullptr;
    DWORD uiThreadId = 0;
    std::wstring pipeName;
    std::filesystem::path nativeLogPath;

    void PublishPipe(HANDLE value) noexcept
    {
        const std::scoped_lock lock(pipeLifecycleMutex);
        pipe.store(value, std::memory_order_release);
    }

    DWORD CancelPendingPipeIo(bool& hadPipe) noexcept
    {
        const std::scoped_lock lock(pipeLifecycleMutex);
        const HANDLE currentPipe = pipe.load(std::memory_order_acquire);
        hadPipe = currentPipe != INVALID_HANDLE_VALUE;
        if (!hadPipe)
        {
            return ERROR_SUCCESS;
        }
        pipe.store(INVALID_HANDLE_VALUE, std::memory_order_release);
        if (CancelIoEx(currentPipe, nullptr))
        {
            return ERROR_SUCCESS;
        }
        return GetLastError();
    }

    void ClosePipe(HANDLE ownedPipe, bool disconnect) noexcept
    {
        {
            const std::scoped_lock lock(pipeLifecycleMutex);
            if (pipe.load(std::memory_order_acquire) == ownedPipe)
            {
                pipe.store(INVALID_HANDLE_VALUE, std::memory_order_release);
            }
            static_cast<void>(CancelIoEx(ownedPipe, nullptr));
        }

        // A writer that issued I/O before the handle was retired observes the
        // cancellation and releases this lock before the handle is closed.
        const std::scoped_lock writeLock(writeMutex);
        if (disconnect)
        {
            static_cast<void>(DisconnectNamedPipe(ownedPipe));
        }
        CloseHandle(ownedPipe);
    }

    void QueueEvent(Event event) noexcept
    {
        {
            const std::scoped_lock lock(eventMutex);
            if (retired.load(std::memory_order_acquire))
            {
                return;
            }
            events.push_back(QueuedEvent{
                generation.load(std::memory_order_acquire), std::move(event)});
        }
        if (!PostThreadMessageW(uiThreadId, EventMessage, 0, 0))
        {
            LogError(L"PostThreadMessageW for worker event", GetLastError());
        }
    }

    bool QueueFrame(OutgoingFrame frame) noexcept
    {
        if (stopping.load(std::memory_order_acquire)
            || (retired.load(std::memory_order_acquire)
                && frame.type != TtsIpcProtocol::MessageType::Shutdown)
            || !connected.load(std::memory_order_acquire))
        {
            return false;
        }

        const bool recordsTiming =
            frame.type == TtsIpcProtocol::MessageType::Speak;
        try
        {
            if (recordsTiming)
            {
                const std::scoped_lock lock(timingMutex);
                requestStartedAtTicks[frame.requestId] = frame.startedAtTick;
            }
            bool stoppedBeforeQueue = false;
            {
                const std::scoped_lock lock(sendQueueMutex);
                if (stopping.load(std::memory_order_acquire))
                {
                    stoppedBeforeQueue = true;
                }
                else
                {
                    outgoingFrames.push_back(std::move(frame));
                }
            }
            if (stoppedBeforeQueue)
            {
                if (recordsTiming)
                {
                    ForgetRequest(frame.requestId);
                }
                return false;
            }
            sendQueueChanged.notify_one();
            return true;
        }
        catch (...)
        {
            if (recordsTiming)
            {
                ForgetRequest(frame.requestId);
            }
            return false;
        }
    }

    ULONGLONG FindRequestStartedAt(std::uint64_t requestId) noexcept
    {
        const std::scoped_lock lock(timingMutex);
        const auto iterator = requestStartedAtTicks.find(requestId);
        return iterator == requestStartedAtTicks.end() ? 0 : iterator->second;
    }

    void ForgetRequest(std::uint64_t requestId) noexcept
    {
        const std::scoped_lock lock(timingMutex);
        requestStartedAtTicks.erase(requestId);
    }

    void QueueTimingLog(
        std::wstring_view stage,
        std::uint64_t requestId,
        ULONGLONG startedAtTick = 0) noexcept
    {
        try
        {
            const ULONGLONG tick = GetTickCount64();
            if (startedAtTick == 0 && requestId != 0)
            {
                startedAtTick = FindRequestStartedAt(requestId);
            }
            const ULONGLONG elapsed = startedAtTick == 0 || tick < startedAtTick
                ? 0
                : tick - startedAtTick;
            std::wostringstream message;
            message << L"TTS: " << stage
                    << L" thread_id=" << GetCurrentThreadId()
                    << L" request_id=" << requestId
                    << L" tick_ms=" << tick
                    << L" elapsed_ms=" << elapsed << L".";
            const std::wstring line = message.str();
            {
                const std::scoped_lock lock(logQueueMutex);
                debugLogLines.push_back(line + L"\r\n");
            }
            logQueueChanged.notify_one();
        }
        catch (...)
        {
            Log(L"Could not queue a native timing log line.");
        }
    }

    bool SendFrame(
        TtsIpcProtocol::MessageType type,
        std::uint64_t requestId,
        OverlappedOperation& writeOperation,
        DWORD& ioError,
        const std::vector<std::uint8_t>& payload = {},
        IoTrace* trace = nullptr) noexcept
    {
        const std::scoped_lock lock(writeMutex);
        if (!connected.load(std::memory_order_acquire))
        {
            ioError = ERROR_PIPE_NOT_CONNECTED;
            return false;
        }
        if (payload.size() > TtsIpcProtocol::MaximumControlPayloadBytes)
        {
            ioError = ERROR_BAD_LENGTH;
            return false;
        }
        const HANDLE currentPipe = pipe.load(std::memory_order_acquire);
        if (currentPipe == INVALID_HANDLE_VALUE)
        {
            ioError = ERROR_INVALID_HANDLE;
            return false;
        }

        TtsIpcProtocol::FrameHeader header;
        header.messageType = type;
        header.requestId = requestId;
        header.payloadLength = static_cast<std::uint32_t>(payload.size());
        if (!WriteExactOverlapped(
                currentPipe,
                &header,
                sizeof(header),
                writeOperation,
                ioError,
                pipeLifecycleMutex,
                pipe,
                trace))
        {
            return false;
        }
        if (!payload.empty()
            && !WriteExactOverlapped(
                currentPipe,
                payload.data(),
                payload.size(),
                writeOperation,
                ioError,
                pipeLifecycleMutex,
                pipe,
                trace))
        {
            return false;
        }
        if (trace != nullptr)
        {
            trace->ReportCompleted();
        }
        ioError = ERROR_SUCCESS;
        return true;
    }
};

TtsWorkerClient::TtsWorkerClient()
    : state_(std::make_shared<State>())
{
}

TtsWorkerClient::~TtsWorkerClient()
{
    Shutdown();
}

void TtsWorkerClient::SetEventCallback(EventCallback callback) noexcept
{
    eventCallback_ = std::move(callback);
}

void TtsWorkerClient::SetPcmCallback(PcmCallback callback) noexcept
{
    state_->pcmCallback = std::move(callback);
}

void TtsWorkerClient::SetSpeechTextCallback(SpeechTextCallback callback) noexcept
{
    state_->speechTextCallback = std::move(callback);
}

void TtsWorkerClient::Start(
    DWORD uiThreadId,
    const ApplicationPaths& applicationPaths,
    const TtsWorkerStartOptions& options) noexcept
{
    if (started_ || uiThreadId == 0)
    {
        return;
    }

    state_->uiThreadId = uiThreadId;
    {
        const std::scoped_lock lock(state_->eventMutex);
        // Shutdown joined both producers before this State can be reused. A
        // generation also invalidates any batch already taken by DrainEvents.
        state_->generation.fetch_add(1, std::memory_order_acq_rel);
        state_->events.clear();
        state_->retired.store(false, std::memory_order_release);
    }
    state_->stopping.store(false, std::memory_order_release);
    state_->logStopping.store(false, std::memory_order_release);
    {
        const std::scoped_lock lock(state_->sendQueueMutex);
        state_->outgoingFrames.clear();
    }
    {
        const std::scoped_lock lock(state_->timingMutex);
        state_->requestStartedAtTicks.clear();
    }
    std::wostringstream pipeName;
    pipeName << L"\\\\.\\pipe\\AIFriendsNext.Tts."
             << GetCurrentProcessId() << L"." << GetTickCount64();
    state_->pipeName = pipeName.str();
    EnsureLogDirectory(applicationPaths.logsDirectory);
    state_->nativeLogPath = applicationPaths.ttsNativeDebugLogPath;
    Log(L"Worker starting.");

    try
    {
        logThread_ = std::thread(
            &TtsWorkerClient::LogThreadMain,
            state_);
        state_->QueueTimingLog(L"Sender thread starting", 0);
        senderThread_ = std::thread(
            &TtsWorkerClient::SenderThreadMain,
            state_);
        workerThread_ = std::thread(
            &TtsWorkerClient::WorkerThreadMain,
            state_,
            applicationPaths,
            options);
        started_ = true;
    }
    catch (...)
    {
        state_->stopping.store(true, std::memory_order_release);
        state_->sendQueueChanged.notify_all();
        if (senderThread_.joinable())
        {
            senderThread_.join();
        }
        state_->logStopping.store(true, std::memory_order_release);
        state_->logQueueChanged.notify_all();
        if (logThread_.joinable())
        {
            logThread_.join();
        }
        state_->QueueEvent(Event{EventType::Error, 0, {}, "Could not start TTS owner thread."});
    }
}

void TtsWorkerClient::RetireWorker() noexcept
{
    const std::scoped_lock lock(state_->eventMutex);
    state_->retired.store(true, std::memory_order_release);
    state_->events.clear();
}

void TtsWorkerClient::Shutdown() noexcept
{
    if (!started_)
    {
        return;
    }

    // The worker normally closes its pipe before its process handle signals.
    // Mark that closure intentional before asking it to exit or waiting for it.
    RetireWorker();
    static_cast<void>(state_->QueueFrame(State::OutgoingFrame{
        TtsIpcProtocol::MessageType::Shutdown}));

    HANDLE process = nullptr;
    {
        const std::scoped_lock lock(state_->processMutex);
        process = state_->process;
    }
    if (process != nullptr && WaitForSingleObject(process, 5000) == WAIT_TIMEOUT)
    {
        // This handle belongs to the worker created by this client only.
        TerminateProcess(process, ERROR_CANCELLED);
    }
    state_->stopping.store(true, std::memory_order_release);
    state_->sendQueueChanged.notify_all();

    const bool pipeWasPublished =
        state_->pipe.load(std::memory_order_acquire) != INVALID_HANDLE_VALUE;
    if (pipeWasPublished)
    {
        state_->QueueTimingLog(L"Pending pipe I/O cancellation begin", 0);
    }
    bool hadPipe = false;
    const DWORD cancelError = state_->CancelPendingPipeIo(hadPipe);
    if (pipeWasPublished || hadPipe)
    {
        std::wostringstream stage;
        stage << L"Pending pipe I/O cancellation end error_code=" << cancelError;
        state_->QueueTimingLog(stage.str(), 0);
    }

    if (workerThread_.joinable())
    {
        workerThread_.join();
    }
    if (senderThread_.joinable())
    {
        senderThread_.join();
    }
    state_->logStopping.store(true, std::memory_order_release);
    state_->logQueueChanged.notify_all();
    if (logThread_.joinable())
    {
        logThread_.join();
    }

    {
        const std::scoped_lock lock(state_->processMutex);
        if (state_->process != nullptr)
        {
            if (WaitForSingleObject(state_->process, 1000) == WAIT_TIMEOUT)
            {
                // The process is the exact child created by this client.
                TerminateProcess(state_->process, ERROR_CANCELLED);
                WaitForSingleObject(state_->process, 1000);
            }
            CloseHandle(state_->process);
            state_->process = nullptr;
        }
    }
    state_->connected.store(false, std::memory_order_release);
    started_ = false;
}

bool TtsWorkerClient::Speak(
    std::uint64_t requestId,
    std::wstring_view text,
    const GenerationOptions& options,
    ULONGLONG startedAtTick) noexcept
{
    if (requestId == 0 || text.empty())
    {
        return false;
    }

    try
    {
        State::OutgoingFrame frame;
        frame.type = TtsIpcProtocol::MessageType::Speak;
        frame.requestId = requestId;
        frame.text.assign(text);
        frame.generationOptions = options;
        frame.startedAtTick = startedAtTick;
        return state_->QueueFrame(std::move(frame));
    }
    catch (...)
    {
        return false;
    }
}

void TtsWorkerClient::Cancel(std::uint64_t requestId) noexcept
{
    if (requestId != 0)
    {
        static_cast<void>(state_->QueueFrame(State::OutgoingFrame{
            TtsIpcProtocol::MessageType::Cancel,
            requestId,
            {},
            {},
            state_->FindRequestStartedAt(requestId)}));
    }
}

void TtsWorkerClient::LogTiming(
    std::wstring_view stage,
    std::uint64_t requestId,
    ULONGLONG startedAtTick) noexcept
{
    state_->QueueTimingLog(stage, requestId, startedAtTick);
}

bool TtsWorkerClient::HandleThreadMessage(const MSG& message) noexcept
{
    if (message.hwnd != nullptr || message.message != EventMessage)
    {
        return false;
    }
    DrainEvents();
    return true;
}

void TtsWorkerClient::DrainEvents() noexcept
{
    std::deque<State::QueuedEvent> events;
    {
        const std::scoped_lock lock(state_->eventMutex);
        events.swap(state_->events);
    }
    for (State::QueuedEvent& queued : events)
    {
        if (state_->retired.load(std::memory_order_acquire)
            || queued.generation != state_->generation.load(std::memory_order_acquire))
        {
            continue;
        }
        if (eventCallback_)
        {
            try
            {
                eventCallback_(std::move(queued.event));
            }
            catch (...)
            {
                Log(L"Event callback failed.");
            }
        }
    }
}

void TtsWorkerClient::SenderThreadMain(const std::shared_ptr<State>& state) noexcept
{
    state->QueueTimingLog(L"Sender thread entered", 0);
    OverlappedOperation writeOperation;
    if (!writeOperation.IsValid())
    {
        const DWORD error = writeOperation.CreationError();
        std::wostringstream stage;
        stage << L"Write OVERLAPPED event creation failed error_code=" << error;
        state->QueueTimingLog(stage.str(), 0);
        state->QueueEvent(Event{
            EventType::Error,
            0,
            {},
            "Creating the TTS pipe write event failed."});
        return;
    }

    while (!state->stopping.load(std::memory_order_acquire))
    {
        State::OutgoingFrame frame;
        bool shouldExit = false;
        {
            state->QueueTimingLog(L"Sender thread waiting", 0);
            std::unique_lock lock(state->sendQueueMutex);
            state->sendQueueChanged.wait(
                lock,
                [&]
                {
                    return state->stopping.load(std::memory_order_acquire)
                        || !state->outgoingFrames.empty();
                });
            if (state->stopping.load(std::memory_order_acquire))
            {
                shouldExit = true;
            }
            else
            {
                frame = std::move(state->outgoingFrames.front());
                state->outgoingFrames.pop_front();
            }
        }
        if (shouldExit)
        {
            break;
        }
        state->QueueTimingLog(L"Sender thread awakened", 0);
        state->QueueTimingLog(
            L"Sender command dequeued",
            frame.requestId,
            frame.startedAtTick);

        std::vector<std::uint8_t> payload;
        if (frame.type == TtsIpcProtocol::MessageType::Speak)
        {
            std::vector<std::uint8_t> textPayload = ToUtf8(frame.text);
            std::vector<std::uint8_t> speakerPayload =
                ToUtf8(frame.generationOptions.speaker);
            std::vector<std::uint8_t> instructPayload =
                ToUtf8(frame.generationOptions.instruct);
            const bool speakerEncodingFailed =
                !frame.generationOptions.speaker.empty() && speakerPayload.empty();
            const bool instructEncodingFailed =
                !frame.generationOptions.instruct.empty() && instructPayload.empty();
            const std::size_t variablePayloadBytes =
                speakerPayload.size() + instructPayload.size() + textPayload.size();
            if (textPayload.empty()
                || speakerEncodingFailed
                || instructEncodingFailed
                || frame.generationOptions.codecChunkFrames
                    < TtsIpcProtocol::MinimumCodecChunkFrames
                || frame.generationOptions.codecChunkFrames
                    > TtsIpcProtocol::MaximumCodecChunkFrames
                || frame.generationOptions.segmentationMinChars
                    < TtsIpcProtocol::MinimumSegmentationMinChars
                || frame.generationOptions.segmentationMinChars
                    > TtsIpcProtocol::MaximumSegmentationMinChars
                || frame.generationOptions.segmentationTargetChars
                    < TtsIpcProtocol::MinimumSegmentationTargetChars
                || frame.generationOptions.segmentationTargetChars
                    > TtsIpcProtocol::MaximumSegmentationTargetChars
                || frame.generationOptions.segmentationSoftMaxChars
                    < TtsIpcProtocol::MinimumSegmentationSoftMaxChars
                || frame.generationOptions.segmentationSoftMaxChars
                    > TtsIpcProtocol::MaximumSegmentationSoftMaxChars
                || frame.generationOptions.segmentationTailMergeMaxChars
                    < TtsIpcProtocol::MinimumSegmentationTailMergeMaxChars
                || frame.generationOptions.segmentationTailMergeMaxChars
                    > TtsIpcProtocol::MaximumSegmentationTailMergeMaxChars
                || frame.generationOptions.segmentationMinChars
                    > frame.generationOptions.segmentationTargetChars
                || frame.generationOptions.segmentationTargetChars
                    > frame.generationOptions.segmentationSoftMaxChars
                || frame.generationOptions.segmentationSoftMaxChars
                    > frame.generationOptions.segmentationTailMergeMaxChars
                || frame.generationOptions.language > 3U
                || speakerPayload.size() > std::numeric_limits<std::uint32_t>::max()
                || instructPayload.size() > std::numeric_limits<std::uint32_t>::max()
                || variablePayloadBytes
                    > TtsIpcProtocol::MaximumControlPayloadBytes
                        - TtsIpcProtocol::MultilingualSpeakPayloadHeaderBytes)
            {
                state->QueueEvent(Event{
                    EventType::Error,
                    frame.requestId,
                    {},
                    "The queued TTS text could not be encoded as a valid IPC payload."});
                state->ForgetRequest(frame.requestId);
                continue;
            }
            payload.reserve(
                TtsIpcProtocol::MultilingualSpeakPayloadHeaderBytes + variablePayloadBytes);
            AppendUint32LittleEndian(
                payload,
                frame.generationOptions.language == 0
                    ? TtsIpcProtocol::SpeakPayloadVersion : TtsIpcProtocol::MultilingualSpeakPayloadVersion);
            AppendUint32LittleEndian(
                payload,
                static_cast<std::uint32_t>(frame.generationOptions.seedMode));
            AppendUint64LittleEndian(payload, frame.generationOptions.seed);
            AppendUint32LittleEndian(
                payload,
                EncodeSpeakScalar(frame.generationOptions.temperature));
            AppendUint32LittleEndian(payload, frame.generationOptions.topK);
            AppendUint32LittleEndian(
                payload,
                EncodeSpeakScalar(frame.generationOptions.topP));
            AppendUint32LittleEndian(
                payload,
                EncodeSpeakScalar(frame.generationOptions.repetitionPenalty));
            AppendUint32LittleEndian(
                payload,
                EncodeSpeakScalar(frame.generationOptions.subtalkerTemperature));
            AppendUint32LittleEndian(
                payload,
                frame.generationOptions.subtalkerTopK);
            AppendUint32LittleEndian(
                payload,
                EncodeSpeakScalar(frame.generationOptions.subtalkerTopP));
            AppendUint32LittleEndian(
                payload,
                static_cast<std::uint32_t>(speakerPayload.size()));
            AppendUint32LittleEndian(
                payload,
                static_cast<std::uint32_t>(instructPayload.size()));
            AppendUint32LittleEndian(
                payload,
                frame.generationOptions.codecChunkFrames);
            AppendUint32LittleEndian(
                payload,
                frame.generationOptions.segmentationMinChars);
            AppendUint32LittleEndian(
                payload,
                frame.generationOptions.segmentationTargetChars);
            AppendUint32LittleEndian(
                payload,
                frame.generationOptions.segmentationSoftMaxChars);
            AppendUint32LittleEndian(
                payload,
                frame.generationOptions.segmentationTailMergeMaxChars);
            if (frame.generationOptions.language != 0)
                AppendUint32LittleEndian(payload, frame.generationOptions.language);
            payload.insert(
                payload.end(),
                speakerPayload.begin(),
                speakerPayload.end());
            payload.insert(
                payload.end(),
                instructPayload.begin(),
                instructPayload.end());
            payload.insert(payload.end(), textPayload.begin(), textPayload.end());
            state->QueueTimingLog(
                L"IPC Speak write begin",
                frame.requestId,
                frame.startedAtTick);
        }
        else if (frame.type == TtsIpcProtocol::MessageType::Cancel)
        {
            state->QueueTimingLog(
                L"IPC Cancel write begin",
                frame.requestId,
                frame.startedAtTick);
        }

        struct WriteLogContext final
        {
            State* state = nullptr;
            TtsIpcProtocol::MessageType type = TtsIpcProtocol::MessageType::Hello;
            std::uint64_t requestId = 0;
            ULONGLONG startedAtTick = 0;
        };
        WriteLogContext logContext{
            state.get(),
            frame.type,
            frame.requestId,
            frame.startedAtTick};
        IoTrace trace;
        if (frame.type == TtsIpcProtocol::MessageType::Speak
            || frame.type == TtsIpcProtocol::MessageType::Cancel)
        {
            trace.context = &logContext;
            trace.callback = [](void* context, IoProgress progress) noexcept
            {
                const auto& log = *static_cast<WriteLogContext*>(context);
                const wchar_t* stage = nullptr;
                if (log.type == TtsIpcProtocol::MessageType::Speak)
                {
                    stage = progress == IoProgress::Pending
                        ? L"IPC Speak write pending"
                        : L"IPC Speak write completed";
                }
                else
                {
                    stage = progress == IoProgress::Pending
                        ? L"IPC Cancel write pending"
                        : L"IPC Cancel write completed";
                }
                log.state->QueueTimingLog(stage, log.requestId, log.startedAtTick);
            };
        }

        DWORD ioError = ERROR_SUCCESS;
        const bool sent = state->SendFrame(
            frame.type,
            frame.requestId,
            writeOperation,
            ioError,
            payload,
            trace.callback == nullptr ? nullptr : &trace);
        if (frame.type == TtsIpcProtocol::MessageType::Speak)
        {
            state->QueueTimingLog(
                L"IPC Speak write end",
                frame.requestId,
                frame.startedAtTick);
        }
        else if (frame.type == TtsIpcProtocol::MessageType::Cancel)
        {
            state->QueueTimingLog(
                L"IPC Cancel write end",
                frame.requestId,
                frame.startedAtTick);
        }
        if (!sent)
        {
            std::wostringstream stage;
            stage << (ioError == ERROR_BROKEN_PIPE
                ? L"Broken pipe while writing error_code="
                : L"IPC write failed error_code=")
                << ioError;
            state->QueueTimingLog(
                stage.str(),
                frame.requestId,
                frame.startedAtTick);
        }
        if (!sent && !state->stopping.load(std::memory_order_acquire))
        {
            std::ostringstream diagnostic;
            diagnostic << "Writing a queued TTS IPC frame failed; GetLastError="
                       << ioError << ".";
            state->QueueEvent(Event{
                EventType::Error,
                frame.requestId,
                {},
                diagnostic.str()});
            state->ForgetRequest(frame.requestId);
        }
    }
    state->QueueTimingLog(L"Sender thread exiting", 0);
}

void TtsWorkerClient::LogThreadMain(const std::shared_ptr<State>& state) noexcept
{
    HANDLE nativeLog = CreateFileW(
        state->nativeLogPath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (nativeLog != INVALID_HANDLE_VALUE)
    {
        WriteLogLine(nativeLog, L"AIFriendsNext native TTS debug\r\n");
        FlushFileBuffers(nativeLog);
    }
    else
    {
        LogError(L"CreateFileW for tts-native-debug.log", GetLastError());
    }

    while (true)
    {
        std::wstring debugLine;
        {
            std::unique_lock lock(state->logQueueMutex);
            state->logQueueChanged.wait(
                lock,
                [&]
                {
                    return state->logStopping.load(std::memory_order_acquire)
                        || !state->debugLogLines.empty();
                });
            if (state->debugLogLines.empty()
                && state->logStopping.load(std::memory_order_acquire))
            {
                break;
            }
            debugLine = std::move(state->debugLogLines.front());
            state->debugLogLines.pop_front();
        }

        WriteLogLine(nativeLog, debugLine);
        OutputDebugStringW(debugLine.c_str());
    }

    if (nativeLog != INVALID_HANDLE_VALUE)
    {
        FlushFileBuffers(nativeLog);
        CloseHandle(nativeLog);
    }
}

void TtsWorkerClient::WorkerThreadMain(
    const std::shared_ptr<State>& state,
    ApplicationPaths applicationPaths,
    TtsWorkerStartOptions options) noexcept
{
    try
    {
    const std::filesystem::path configuredPython =
        GetEnvironmentValue(PythonEnvironmentVariable);
    const TtsModelKind modelKind =
        TtsModelRegistry::GetModelKind(options.modelDir);
    const TtsRuntimePathCheck runtimePathCheck = CheckTtsRuntimePaths(
        applicationPaths,
        configuredPython,
        options.modelDir,
        options.benchmarkDir,
        options.voiceWav,
        modelKind == TtsModelKind::BaseVoiceClone);
    const std::filesystem::path& python = runtimePathCheck.pythonExecutable;
    const std::filesystem::path& workerDirectory =
        applicationPaths.ttsWorkerDirectory;
    const std::filesystem::path& script =
        applicationPaths.ttsWorkerScriptPath;
    const std::filesystem::path& logPath =
        applicationPaths.ttsWorkerDebugLogPath;

    LogResolvedStartupPaths(python, script, workerDirectory, logPath);

    SECURITY_ATTRIBUTES inheritableSecurity{};
    inheritableSecurity.nLength = sizeof(inheritableSecurity);
    inheritableSecurity.bInheritHandle = TRUE;
    HANDLE workerLog = CreateFileW(
        logPath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        &inheritableSecurity,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (workerLog != INVALID_HANDLE_VALUE)
    {
        std::wostringstream preamble;
        preamble << L"AIFriendsNext TTS worker startup\r\n"
                 << L"python=" << python.native() << L"\r\n"
                 << L"worker=" << script.native() << L"\r\n"
                 << L"working_directory=" << workerDirectory.native() << L"\r\n"
                 << L"pipe=" << state->pipeName << L"\r\n";
        WriteLogLine(workerLog, preamble.str());
    }
    else
    {
        LogError(L"CreateFileW for tts-worker-debug.log", GetLastError());
    }

    const auto failBeforeProcess = [&workerLog, &state](
        std::string diagnostic,
        const wchar_t* logMessage)
    {
        Log(logMessage);
        WriteLogLine(workerLog, std::wstring(logMessage) + L"\r\n");
        state->QueueEvent(Event{EventType::Error, 0, {}, std::move(diagnostic)});
        if (workerLog != INVALID_HANDLE_VALUE)
        {
            CloseHandle(workerLog);
            workerLog = INVALID_HANDLE_VALUE;
        }
    };

    if (!runtimePathCheck.IsAvailable())
    {
        const wchar_t* diagnostic =
            GetTtsRuntimePathDiagnostic(runtimePathCheck.status);
        failBeforeProcess(
            GetTtsRuntimePathDiagnosticUtf8(runtimePathCheck.status),
            diagnostic);
        return;
    }

    const auto modelValidation = TtsModelRegistry::ValidateDirectory(options.modelDir);
    if (!modelValidation.valid)
    {
        failBeforeProcess(MemoryJson::WideToUtf8(modelValidation.diagnostic), modelValidation.diagnostic.c_str());
        return;
    }

    HANDLE pipe = CreateNamedPipeW(
        state->pipeName.c_str(),
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        64U * 1024U,
        64U * 1024U,
        0,
        nullptr);
    if (pipe == INVALID_HANDLE_VALUE)
    {
        const DWORD error = GetLastError();
        LogError(L"CreateNamedPipeW", error);
        WriteLogLine(workerLog, L"CreateNamedPipeW failed.\r\n");
        state->QueueEvent(Event{EventType::Error, 0, {}, "CreateNamedPipeW failed."});
        if (workerLog != INVALID_HANDLE_VALUE)
        {
            CloseHandle(workerLog);
        }
        return;
    }
    state->QueueTimingLog(L"Pipe created: overlapped=true", 0);
    state->PublishPipe(pipe);

    OverlappedOperation connectOperation;
    OverlappedOperation readOperation;
    if (!connectOperation.IsValid() || !readOperation.IsValid())
    {
        const DWORD error = !connectOperation.IsValid()
            ? connectOperation.CreationError()
            : readOperation.CreationError();
        std::wostringstream stage;
        stage << L"Pipe OVERLAPPED event creation failed error_code=" << error;
        state->QueueTimingLog(stage.str(), 0);
        state->QueueEvent(Event{
            EventType::Error,
            0,
            {},
            "Creating TTS pipe overlapped events failed."});
        state->ClosePipe(pipe, false);
        if (workerLog != INVALID_HANDLE_VALUE)
        {
            CloseHandle(workerLog);
        }
        return;
    }

    std::wstring commandLine = QuoteCommandLineArgument(python.native())
        + L" " + QuoteCommandLineArgument(script.native())
        + L" --pipe " + QuoteCommandLineArgument(state->pipeName)
        + L" --model-dir " + QuoteCommandLineArgument(options.modelDir.native())
        + L" --benchmark-dir " + QuoteCommandLineArgument(options.benchmarkDir.native());
    if (TtsModelRegistry::GetModelKind(options.modelDir)
        == TtsModelKind::BaseVoiceClone)
    {
        commandLine +=
            L" --voice-wav " + QuoteCommandLineArgument(options.voiceWav.native())
            + L" --reference-text " + QuoteCommandLineArgument(options.referenceText);
    }
    std::vector<wchar_t> mutableCommand(commandLine.begin(), commandLine.end());
    mutableCommand.push_back(L'\0');

    STARTUPINFOEXW startupInfo{};
    startupInfo.StartupInfo.cb = sizeof(STARTUPINFOW);
    HANDLE nullInput = INVALID_HANDLE_VALUE;
    bool redirectWorkerOutput = false;
    std::vector<std::uint8_t> attributeStorage;
    if (workerLog != INVALID_HANDLE_VALUE)
    {
        nullInput = CreateFileW(
            L"NUL",
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE,
            &inheritableSecurity,
            OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL,
            nullptr);
        if (nullInput != INVALID_HANDLE_VALUE)
        {
            SIZE_T attributeBytes = 0;
            static_cast<void>(InitializeProcThreadAttributeList(
                nullptr,
                1,
                0,
                &attributeBytes));
            attributeStorage.resize(attributeBytes);
            startupInfo.lpAttributeList =
                reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());
            HANDLE inheritedHandles[] = {nullInput, workerLog};
            const bool attributeListInitialized = InitializeProcThreadAttributeList(
                    startupInfo.lpAttributeList,
                    1,
                    0,
                    &attributeBytes) != FALSE;
            if (attributeListInitialized
                && UpdateProcThreadAttribute(
                    startupInfo.lpAttributeList,
                    0,
                    PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                    inheritedHandles,
                    sizeof(inheritedHandles),
                    nullptr,
                    nullptr))
            {
                startupInfo.StartupInfo.cb = sizeof(STARTUPINFOEXW);
                startupInfo.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
                startupInfo.StartupInfo.hStdInput = nullInput;
                startupInfo.StartupInfo.hStdOutput = workerLog;
                startupInfo.StartupInfo.hStdError = workerLog;
                redirectWorkerOutput = true;
            }
            else
            {
                LogError(L"Configuring the worker stdio handle list", GetLastError());
                if (attributeListInitialized)
                {
                    DeleteProcThreadAttributeList(startupInfo.lpAttributeList);
                }
                startupInfo.lpAttributeList = nullptr;
                attributeStorage.clear();
            }
        }
        else
        {
            LogError(L"CreateFileW for worker NUL stdin", GetLastError());
        }
    }

    PROCESS_INFORMATION processInfo{};
    const BOOL processCreated = CreateProcessW(
            python.c_str(),
            mutableCommand.data(),
            nullptr,
            nullptr,
            redirectWorkerOutput ? TRUE : FALSE,
            CREATE_NO_WINDOW
                | (redirectWorkerOutput ? EXTENDED_STARTUPINFO_PRESENT : 0),
            nullptr,
            workerDirectory.c_str(),
            &startupInfo.StartupInfo,
            &processInfo);
    const DWORD createProcessError = processCreated ? ERROR_SUCCESS : GetLastError();
    if (startupInfo.lpAttributeList != nullptr)
    {
        DeleteProcThreadAttributeList(startupInfo.lpAttributeList);
        startupInfo.lpAttributeList = nullptr;
    }
    if (!processCreated)
    {
        const DWORD error = createProcessError;
        LogError(L"CreateProcessW for TTS worker", error);
        std::wostringstream failure;
        failure << L"CreateProcessW failed; GetLastError=" << error << L".\r\n"
                << L"python=" << python.native() << L"\r\n"
                << L"worker=" << script.native() << L"\r\n"
                << L"working_directory=" << workerDirectory.native() << L"\r\n";
        WriteLogLine(workerLog, failure.str());
        std::ostringstream diagnostic;
        diagnostic << "CreateProcessW for TTS worker failed; GetLastError=" << error << ".";
        state->QueueEvent(Event{EventType::Error, 0, {}, diagnostic.str()});
        if (nullInput != INVALID_HANDLE_VALUE)
        {
            CloseHandle(nullInput);
        }
        if (workerLog != INVALID_HANDLE_VALUE)
        {
            CloseHandle(workerLog);
        }
        state->ClosePipe(pipe, false);
        return;
    }
    WriteLogLine(workerLog, L"CreateProcessW succeeded.\r\n");
    if (nullInput != INVALID_HANDLE_VALUE)
    {
        CloseHandle(nullInput);
    }
    if (workerLog != INVALID_HANDLE_VALUE)
    {
        CloseHandle(workerLog);
    }
    CloseHandle(processInfo.hThread);
    {
        const std::scoped_lock lock(state->processMutex);
        state->process = processInfo.hProcess;
    }

    bool connected = false;
    bool connectionFailureReported = false;
    const ULONGLONG connectDeadline =
        GetTickCount64() + WorkerConnectTimeoutMilliseconds;
    DWORD connectError = ERROR_SUCCESS;
    OVERLAPPED* connectOverlapped = connectOperation.Reset(connectError);
    bool connectPending = false;
    if (connectOverlapped == nullptr)
    {
        LogError(L"ResetEvent for ConnectNamedPipe", connectError);
    }
    else if (ConnectNamedPipe(pipe, connectOverlapped))
    {
        connected = true;
    }
    else
    {
        connectError = GetLastError();
        if (connectError == ERROR_PIPE_CONNECTED)
        {
            connected = true;
        }
        else if (connectError == ERROR_IO_PENDING)
        {
            connectPending = true;
        }
        else
        {
            LogError(L"ConnectNamedPipe", connectError);
            std::ostringstream diagnostic;
            diagnostic << "TTS worker pipe connection failed; GetLastError="
                       << connectError << ".";
            state->QueueEvent(Event{EventType::Error, 0, {}, diagnostic.str()});
            connectionFailureReported = true;
        }
    }

    while (connectPending
        && !connected
        && !state->stopping.load(std::memory_order_acquire))
    {
        const ULONGLONG now = GetTickCount64();
        if (now >= connectDeadline)
        {
            Log(L"Worker pipe connection timed out.");
            AppendLogLine(logPath, L"Worker pipe connection timed out.\r\n");
            state->QueueEvent(Event{
                EventType::Error,
                0,
                {},
                "TTS worker pipe connection timed out."});
            connectionFailureReported = true;
            break;
        }

        const HANDLE waitHandles[] = {
            connectOperation.Event(),
            processInfo.hProcess};
        const DWORD remaining = static_cast<DWORD>((std::min)(
            connectDeadline - now,
            static_cast<ULONGLONG>(50)));
        const DWORD waitResult = WaitForMultipleObjects(
            2,
            waitHandles,
            FALSE,
            remaining);
        if (waitResult == WAIT_OBJECT_0)
        {
            DWORD ignored = 0;
            if (GetOverlappedResult(
                    pipe,
                    connectOperation.Get(),
                    &ignored,
                    FALSE))
            {
                connected = true;
            }
            else
            {
                connectError = GetLastError();
                LogError(L"GetOverlappedResult for ConnectNamedPipe", connectError);
            }
            connectPending = false;
            break;
        }
        if (waitResult == WAIT_OBJECT_0 + 1)
        {
            DWORD exitCode = 0;
            static_cast<void>(GetExitCodeProcess(processInfo.hProcess, &exitCode));
            std::wostringstream exitMessage;
            exitMessage << L"TTS Worker exited before pipe connection; exitCode="
                        << exitCode << L".\r\n";
            Log(exitMessage.str().c_str());
            AppendLogLine(logPath, exitMessage.str());
            std::ostringstream diagnostic;
            diagnostic << "TTS Worker exited before ready; exitCode=" << exitCode << ".";
            state->QueueEvent(Event{EventType::Error, 0, {}, diagnostic.str()});
            connectionFailureReported = true;
            break;
        }
        if (waitResult != WAIT_TIMEOUT)
        {
            connectError = GetLastError();
            LogError(L"WaitForMultipleObjects for ConnectNamedPipe", connectError);
            break;
        }
    }

    if (connectPending && !connected)
    {
        static_cast<void>(CancelIoEx(pipe, connectOperation.Get()));
        DWORD ignored = 0;
        static_cast<void>(GetOverlappedResult(
            pipe,
            connectOperation.Get(),
            &ignored,
            TRUE));
        connectPending = false;
    }
    if (!connected
        && !connectionFailureReported
        && !state->stopping.load(std::memory_order_acquire))
    {
        std::ostringstream diagnostic;
        diagnostic << "TTS worker pipe connection failed; GetLastError="
                   << connectError << ".";
        state->QueueEvent(Event{EventType::Error, 0, {}, diagnostic.str()});
    }

    bool workerReady = false;
    if (connected && !state->stopping.load(std::memory_order_acquire))
    {
        state->connected.store(true, std::memory_order_release);
        if (!state->QueueFrame(State::OutgoingFrame{
                TtsIpcProtocol::MessageType::Hello}))
        {
            state->QueueEvent(Event{
                EventType::Error,
                0,
                {},
                "Queueing the TTS hello frame failed."});
        }

        const ULONGLONG readyDeadline =
            GetTickCount64() + WorkerReadyTimeoutMilliseconds;
        while (!state->stopping.load(std::memory_order_acquire) && !workerReady)
        {
            DWORD available = 0;
            if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr))
            {
                break;
            }
            if (available >= sizeof(TtsIpcProtocol::FrameHeader))
            {
                Event event;
                std::string protocolError;
                DWORD ioError = ERROR_SUCCESS;
                if (!ReadWorkerEvent(
                        pipe,
                        readOperation,
                        event,
                        protocolError,
                        ioError))
                {
                    std::wostringstream stage;
                    stage << (ioError == ERROR_BROKEN_PIPE
                        ? L"Broken pipe while reading error_code="
                        : L"IPC read failed error_code=")
                        << ioError;
                    state->QueueTimingLog(stage.str(), 0);
                    state->QueueEvent(Event{EventType::Error, 0, {}, std::move(protocolError)});
                    break;
                }
                workerReady = event.type == EventType::Ready;
                if (workerReady)
                {
                    state->QueueTimingLog(L"Worker ready frame received", 0);
                }
                state->QueueEvent(std::move(event));
                continue;
            }

            DWORD exitCode = 0;
            if (TryGetExitedProcessCode(processInfo.hProcess, exitCode))
            {
                std::wostringstream exitMessage;
                exitMessage << L"TTS Worker exited before ready; exitCode="
                            << exitCode << L".\r\n";
                Log(exitMessage.str().c_str());
                AppendLogLine(logPath, exitMessage.str());
                std::ostringstream diagnostic;
                diagnostic << "TTS Worker exited before ready; exitCode=" << exitCode << ".";
                state->QueueEvent(Event{EventType::Error, 0, {}, diagnostic.str()});
                break;
            }
            if (GetTickCount64() >= readyDeadline)
            {
                Log(L"Worker ready timed out.");
                AppendLogLine(logPath, L"Worker ready timed out.\r\n");
                state->QueueEvent(Event{EventType::Error, 0, {}, "TTS worker ready timed out."});
                TerminateProcess(processInfo.hProcess, ERROR_TIMEOUT);
                break;
            }
            Sleep(50);
        }

        std::uint64_t firstPcmRequestId = 0;
        bool traceNextRead = true;
        while (workerReady && !state->stopping.load(std::memory_order_acquire))
        {
            Event event;
            std::string protocolError;
            struct ReadLogContext final
            {
                State* state = nullptr;
            };
            ReadLogContext logContext{state.get()};
            IoTrace trace;
            if (traceNextRead)
            {
                trace.context = &logContext;
                trace.callback = [](void* context, IoProgress progress) noexcept
                {
                    const auto& log = *static_cast<ReadLogContext*>(context);
                    log.state->QueueTimingLog(
                        progress == IoProgress::Pending
                            ? L"Read pending"
                            : L"Read completed",
                        0);
                };
            }
            DWORD ioError = ERROR_SUCCESS;
            const bool readSucceeded = ReadWorkerEvent(
                pipe,
                readOperation,
                event,
                protocolError,
                ioError,
                trace.callback == nullptr ? nullptr : &trace);
            traceNextRead = false;
            if (!readSucceeded)
            {
                std::wostringstream stage;
                stage << (ioError == ERROR_BROKEN_PIPE
                    ? L"Broken pipe while reading error_code="
                    : L"IPC read failed error_code=")
                    << ioError;
                state->QueueTimingLog(stage.str(), 0);
                if (!state->stopping.load(std::memory_order_acquire))
                {
                    DWORD exitCode = 0;
                    if (TryGetExitedProcessCode(processInfo.hProcess, exitCode))
                    {
                        std::wostringstream exitMessage;
                        exitMessage << L"TTS Worker exited after ready; exitCode="
                                    << exitCode << L".\r\n";
                        Log(exitMessage.str().c_str());
                        AppendLogLine(logPath, exitMessage.str());
                    }
                    else
                    {
                        state->QueueEvent(Event{EventType::Error, 0, {}, std::move(protocolError)});
                    }
                }
                break;
            }

            if (state->retired.load(std::memory_order_acquire))
            {
                // PCM and text cues bypass the UI event queue, so discard them
                // here as well once a model switch has retired this worker.
                continue;
            }

            if (event.type == EventType::GenerationStarted)
            {
                state->QueueTimingLog(
                    L"generation_started received",
                    event.requestId);
            }
            else if (event.type == EventType::SpeechText)
            {
                try
                {
                    if (state->speechTextCallback)
                    {
                        state->speechTextCallback(event.requestId, std::move(event.speechText));
                    }
                }
                catch (...)
                {
                    Log(L"Speech text callback failed.");
                }
                continue;
            }
            else if (event.type == EventType::Pcm)
            {
                const bool isFirstPcm = firstPcmRequestId != event.requestId;
                if (isFirstPcm)
                {
                    firstPcmRequestId = event.requestId;
                    state->QueueTimingLog(L"first PCM received", event.requestId);
                }
                try
                {
                    if (state->pcmCallback)
                    {
                        state->pcmCallback(event.requestId, std::move(event.payload));
                    }
                }
                catch (...)
                {
                    Log(L"PCM callback failed.");
                }
                if (isFirstPcm)
                {
                    state->QueueTimingLog(L"PCM submitted", event.requestId);
                }
                continue;
            }
            else if (event.type == EventType::Completed)
            {
                state->QueueTimingLog(L"completed received", event.requestId);
            }
            const std::uint64_t eventRequestId = event.requestId;
            const bool requestFinished =
                event.type == EventType::Completed
                || event.type == EventType::Cancelled
                || event.type == EventType::Error;
            state->QueueEvent(std::move(event));
            if (requestFinished && eventRequestId != 0)
            {
                state->ForgetRequest(eventRequestId);
            }
        }
    }

    state->connected.store(false, std::memory_order_release);
    state->ClosePipe(pipe, connected);
    state->QueueEvent(Event{EventType::WorkerStopped});
    }
    catch (const std::exception& exception)
    {
        OutputDebugStringA("TTS: Worker startup owner thread failed: ");
        OutputDebugStringA(exception.what());
        OutputDebugStringA("\n");
        state->connected.store(false, std::memory_order_release);
        state->QueueEvent(Event{
            EventType::Error,
            0,
            {},
            std::string("TTS worker startup failed: ") + exception.what()});
    }
    catch (...)
    {
        Log(L"Worker startup owner thread failed with an unknown exception.");
        state->connected.store(false, std::memory_order_release);
        state->QueueEvent(Event{
            EventType::Error,
            0,
            {},
            "TTS worker startup failed with an unknown exception."});
    }
}
