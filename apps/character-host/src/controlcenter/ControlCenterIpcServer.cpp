#include "controlcenter/ControlCenterIpcServer.h"

#include "chat/ChatClient.h"
#include "diagnostics/RuntimeDiagnosticsService.h"
#include "memory/MemoryJson.h"
#include "platform/windows/DesktopPresentationDebugLog.h"

#include <sddl.h>

#include <array>
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
constexpr std::uint32_t MaximumFrameBytes = 65536;
constexpr DWORD IoTimeoutMilliseconds = 15000;
constexpr DWORD CollectionTimeoutMilliseconds = 10000;
constexpr DWORD ResetReceiptTimeoutMilliseconds = 2000;

class Handle final
{
public:
    Handle() noexcept = default;
    explicit Handle(HANDLE value) noexcept : value_(value) {}
    ~Handle() { Reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    [[nodiscard]] HANDLE Get() const noexcept { return value_; }
    [[nodiscard]] explicit operator bool() const noexcept
    {
        return value_ != nullptr && value_ != INVALID_HANDLE_VALUE;
    }
    void Reset(HANDLE value = nullptr) noexcept
    {
        if (*this) CloseHandle(value_);
        value_ = value;
    }

private:
    HANDLE value_ = nullptr;
};

using LocalAllocation = std::unique_ptr<void, decltype(&LocalFree)>;

void EraseJsonText(MemoryJson::Value& value) noexcept
{
    if (!value.stringValue.empty())
        SecureZeroMemory(value.stringValue.data(), value.stringValue.size());
    for (auto& child : value.values) EraseJsonText(child);
}

struct JsonTextGuard final
{
    MemoryJson::Value& value;
    ~JsonTextGuard() { EraseJsonText(value); }
};

struct FrameTextGuard final
{
    std::string& value;
    ~FrameTextGuard()
    {
        if (!value.empty()) SecureZeroMemory(value.data(), value.size());
    }
};

std::wstring CurrentUserSid()
{
    HANDLE tokenValue = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tokenValue))
        throw std::runtime_error("Control Center user token is unavailable.");
    Handle token(tokenValue);
    DWORD size = 0;
    GetTokenInformation(token.Get(), TokenUser, nullptr, 0, &size);
    if (!size) throw std::runtime_error("Control Center user identity is unavailable.");
    std::vector<unsigned char> buffer(size);
    if (!GetTokenInformation(token.Get(), TokenUser, buffer.data(), size, &size))
        throw std::runtime_error("Control Center user identity could not be read.");
    LPWSTR sidText = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &sidText))
        throw std::runtime_error("Control Center user identity could not be encoded.");
    LocalAllocation allocation(sidText, &LocalFree);
    return sidText;
}

const char* SeverityName(DiagnosticSeverity severity) noexcept
{
    switch (severity)
    {
    case DiagnosticSeverity::Normal: return "normal";
    case DiagnosticSeverity::Warning: return "warning";
    case DiagnosticSeverity::Error: return "error";
    }
    return "error";
}

void AppendNumber(std::string& json, const char* name, std::size_t value)
{
    json += ",\"";
    json += name;
    json += "\":";
    json += std::to_string(value);
}

void AppendText(std::string& json, const char* name, std::wstring_view value)
{
    json += ",\"";
    json += name;
    json += "\":";
    MemoryJson::AppendEscapedString(json, value);
}

std::string Envelope(std::int32_t requestId, std::string_view method)
{
    std::string json = "{\"protocolVersion\":1,\"requestId\":" + std::to_string(requestId)
        + ",\"method\":";
    MemoryJson::AppendEscapedString(json, method);
    return json;
}

void AppendSummary(std::string& json, const DiagnosticsSnapshot& snapshot)
{
    std::size_t normal = 0, warning = 0, error = 0;
    for (const auto& item : snapshot.items)
    {
        switch (item.severity)
        {
        case DiagnosticSeverity::Normal: ++normal; break;
        case DiagnosticSeverity::Warning: ++warning; break;
        case DiagnosticSeverity::Error: ++error; break;
        }
    }
    json += ",\"summary\":{\"normal\":" + std::to_string(normal);
    AppendNumber(json, "warning", warning);
    AppendNumber(json, "error", error);
    json += ",\"overallStatus\":";
    MemoryJson::AppendEscapedString(json, SeverityName(snapshot.overallStatus));
    AppendText(json, "conclusion", snapshot.conclusion);
    json += '}';
}

void AppendItem(std::string& json, const DiagnosticItem& item)
{
    json += ",\"item\":{\"id\":";
    MemoryJson::AppendEscapedString(json, item.id);
    AppendText(json, "name", item.name);
    json += ",\"severity\":";
    MemoryJson::AppendEscapedString(json, SeverityName(item.severity));
    AppendText(json, "summary", item.summary);
    AppendText(json, "detail", item.detail);
    json += '}';
}

// Bound nested domain parameters before the reusable parser allocates a tree.
// No arrays are needed by commands: values are one flat object of scalar edits.
void ValidateRequestText(std::string_view text)
{
    (void)MemoryJson::Utf8ToWide(text);
    bool quoted = false;
    bool escaped = false;
    unsigned int depth = 0;
    unsigned int members = 0;
    for (const char character : text)
    {
        if (quoted)
        {
            if (escaped) escaped = false;
            else if (character == '\\') escaped = true;
            else if (character == '"') quoted = false;
            continue;
        }
        if (character == '"') quoted = true;
        else if (character == '[' || character == ']' || (character == '{' && ++depth > 4)
            || (character == ':' && ++members > 160))
        {
            throw std::runtime_error("Control Center request parameters exceed the structural limit.");
        }
        else if (character == '}')
        {
            if (!depth) throw std::runtime_error("Control Center request has unmatched braces.");
            --depth;
        }
    }
    if (quoted || depth) throw std::runtime_error("Control Center request is incomplete.");
}
}

struct ControlCenterIpcServer::State final
{
    struct Collection final
    {
        explicit Collection(std::size_t index) : itemIndex(index), ready(CreateEventW(nullptr, TRUE, FALSE, nullptr))
        {
            if (!ready) throw std::runtime_error("Control Center collection event could not be created.");
        }
        ~Collection() { EraseJsonText(parameters); }
        const std::size_t itemIndex;
        const ULONGLONG expiresAt = GetTickCount64() + CollectionTimeoutMilliseconds;
        Handle ready;
        DiagnosticsRun result;
        std::string method;
        MemoryJson::Value parameters;
        std::string commandResult;
        std::wstring error;
        bool exitAfterResponse = false;
        bool abandoned = false;
        int exitCode = EXIT_SUCCESS;
        bool succeeded = false;
    };

    HWND uiWindow = nullptr;
    UINT collectMessage = 0;
    DWORD sessionId = 0;
    Handle stopEvent;
    Handle ioEvent;
    Handle pipe;
    std::thread worker;
    std::mutex collectionMutex;
    std::shared_ptr<Collection> pendingCollection;
    CommandHandler commandHandler;
    std::wstring isolatedInstanceKey;

    [[nodiscard]] bool Stopping() const noexcept
    {
        return WaitForSingleObject(stopEvent.Get(), 0) != WAIT_TIMEOUT;
    }

    void Initialize(HWND window, UINT message)
    {
        uiWindow = window;
        collectMessage = message;
        if (!window || !IsWindow(window) || message < WM_APP
            || !ProcessIdToSessionId(GetCurrentProcessId(), &sessionId))
            throw std::runtime_error("Control Center IPC UI destination is unavailable.");
        stopEvent.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        ioEvent.Reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!stopEvent || !ioEvent)
            throw std::runtime_error("Control Center IPC events could not be created.");

        const auto sid = CurrentUserSid();
        if (!isolatedInstanceKey.empty() && (isolatedInstanceKey.size() != 42
            || !isolatedInstanceKey.starts_with(L"character-")
            || isolatedInstanceKey.substr(10).find_first_not_of(L"0123456789abcdef") != std::wstring::npos))
            throw std::invalid_argument("Invalid private character instance key.");
        const auto pipeName = L"\\\\.\\pipe\\AIFriendsNext.ControlCenter.v1."
            + (isolatedInstanceKey.empty() ? sid + L"." + std::to_wstring(sessionId) : isolatedInstanceKey);
        // A protected DACL grants pipe access only to the host's current user.
        const auto descriptorText = L"D:P(A;;GRGW;;;" + sid + L")";
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
                descriptorText.c_str(), SDDL_REVISION_1, &descriptor, nullptr))
            throw std::runtime_error("Control Center IPC permissions could not be created.");
        LocalAllocation descriptorAllocation(descriptor, &LocalFree);
        SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
        pipe.Reset(CreateNamedPipeW(pipeName.c_str(),
            PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            1, MaximumFrameBytes, MaximumFrameBytes, 0, &security));
        if (!pipe)
        {
            DesktopPresentationDebugLog::WriteWin32Failure(L"Control Center CreateNamedPipe", GetLastError());
            throw std::runtime_error("Control Center IPC pipe could not be created.");
        }
    }

    // Every pending operation is canceled and drained before its stack-owned
    // OVERLAPPED/event/buffer can disappear. The worker needs no UI dispatch here.
    bool FinishIo(OVERLAPPED& operation, DWORD timeout, DWORD& transferred) noexcept
    {
        const HANDLE events[]{stopEvent.Get(), ioEvent.Get()};
        if (WaitForMultipleObjects(2, events, FALSE, timeout) != WAIT_OBJECT_0 + 1)
        {
            CancelIoEx(pipe.Get(), &operation);
            GetOverlappedResult(pipe.Get(), &operation, &transferred, TRUE);
            return false;
        }
        return GetOverlappedResult(pipe.Get(), &operation, &transferred, FALSE) != FALSE;
    }

    bool Connect() noexcept
    {
        while (!Stopping())
        {
            ResetEvent(ioEvent.Get());
            OVERLAPPED operation{};
            operation.hEvent = ioEvent.Get();
            if (ConnectNamedPipe(pipe.Get(), &operation)) return true;
            DWORD error = GetLastError();
            if (error == ERROR_PIPE_CONNECTED) return true;
            if (error == ERROR_IO_PENDING)
            {
                DWORD transferred = 0;
                if (FinishIo(operation, INFINITE, transferred)) return true;
                error = GetLastError();
            }
            if (error != ERROR_NO_DATA && error != ERROR_BROKEN_PIPE
                && error != ERROR_PIPE_NOT_CONNECTED) return false;
            // A client can connect and exit before ConnectNamedPipe completes.
            // Reuse the listening instance instead of disabling the subsystem.
            DisconnectNamedPipe(pipe.Get());
        }
        return false;
    }

    bool Transfer(void* buffer, DWORD size, bool writing, ULONGLONG deadline) noexcept
    {
        DWORD offset = 0;
        while (offset < size)
        {
            const auto now = GetTickCount64();
            if (Stopping() || now >= deadline) return false;
            ResetEvent(ioEvent.Get());
            OVERLAPPED operation{};
            operation.hEvent = ioEvent.Get();
            DWORD transferred = 0;
            auto* position = static_cast<unsigned char*>(buffer) + offset;
            const BOOL finished = writing
                ? WriteFile(pipe.Get(), position, size - offset, &transferred, &operation)
                : ReadFile(pipe.Get(), position, size - offset, &transferred, &operation);
            if (!finished)
            {
                if (GetLastError() != ERROR_IO_PENDING) return false;
                if (!FinishIo(operation, static_cast<DWORD>(deadline - now), transferred)) return false;
            }
            else if (!GetOverlappedResult(pipe.Get(), &operation, &transferred, FALSE)) return false;
            if (!transferred) return false;
            offset += transferred;
        }
        return true;
    }

    bool WriteFrame(std::string json)
    {
        if (json.empty() || json.size() > MaximumFrameBytes)
            throw std::length_error("Control Center response exceeds the frame limit.");
        const auto size = static_cast<std::uint32_t>(json.size());
        std::array<unsigned char, 4> prefix{
            static_cast<unsigned char>(size), static_cast<unsigned char>(size >> 8),
            static_cast<unsigned char>(size >> 16), static_cast<unsigned char>(size >> 24)};
        const auto deadline = GetTickCount64() + IoTimeoutMilliseconds;
        return Transfer(prefix.data(), static_cast<DWORD>(prefix.size()), true, deadline)
            && Transfer(json.data(), size, true, deadline);
    }

    bool SendError(std::int32_t requestId, std::string_view code, std::wstring_view message)
    {
        auto json = Envelope(requestId, "error");
        json += ",\"code\":";
        MemoryJson::AppendEscapedString(json, code);
        AppendText(json, "message", message);
        json += '}';
        return WriteFrame(std::move(json));
    }

    bool ReadFrame(std::string& json, DWORD timeoutMilliseconds = IoTimeoutMilliseconds,
        bool reportInvalidFrame = true)
    {
        std::array<unsigned char, 4> prefix{};
        const auto deadline = GetTickCount64() + timeoutMilliseconds;
        if (!Transfer(prefix.data(), static_cast<DWORD>(prefix.size()), false, deadline)) return false;
        const std::uint32_t size = static_cast<std::uint32_t>(prefix[0])
            | (static_cast<std::uint32_t>(prefix[1]) << 8)
            | (static_cast<std::uint32_t>(prefix[2]) << 16)
            | (static_cast<std::uint32_t>(prefix[3]) << 24);
        if (!size || size > MaximumFrameBytes)
        {
            DesktopPresentationDebugLog::Write(L"Control Center IPC rejected an invalid frame length.");
            if (reportInvalidFrame)
                SendError(0, "invalid_frame", L"请求格式不正确，请重新打开控制中心。");
            return false;
        }
        json.resize(size);
        return Transfer(json.data(), size, false, deadline);
    }

    // A completed pipe write can still be unread in the kernel buffer. Only
    // reset waits for this small receipt; disconnects/malformed receipts/timeouts
    // never prevent the already-completed reset from closing the application.
    void WaitForResetReceipt(std::int32_t requestId) noexcept
    {
        try
        {
            std::string json;
            FrameTextGuard frameGuard{json};
            if (!ReadFrame(json, ResetReceiptTimeoutMilliseconds, false)) return;
            ValidateRequestText(json);
            auto receipt = MemoryJson::Parse(json);
            JsonTextGuard receiptGuard{receipt};
            if (!receipt.HasExactlyMembers({"protocolVersion", "requestId", "method"})) return;
            const auto* version = receipt.FindMember("protocolVersion");
            const auto* id = receipt.FindMember("requestId");
            const auto* method = receipt.FindMember("method");
            if (version->type != MemoryJson::ValueType::Integer || version->integerValue != 1
                || id->type != MemoryJson::ValueType::Integer || id->integerValue != requestId
                || method->type != MemoryJson::ValueType::String || method->stringValue != "data.reset.received")
                DesktopPresentationDebugLog::Write(L"Control Center reset receipt was invalid; reset shutdown continues.");
        }
        catch (...)
        {
            DesktopPresentationDebugLog::Write(L"Control Center reset receipt was unavailable; reset shutdown continues.");
        }
    }

    bool Collect(std::size_t index, DiagnosticsRun& result)
    {
        if (Stopping()) return false;
        auto request = std::make_shared<Collection>(index);
        {
            std::scoped_lock lock(collectionMutex);
            pendingCollection = request;
        }
        DWORD wait = WAIT_FAILED;
        if (PostMessageW(uiWindow, collectMessage, 0, 0))
        {
            const HANDLE events[]{stopEvent.Get(), request->ready.Get()};
            wait = WaitForMultipleObjects(2, events, FALSE, CollectionTimeoutMilliseconds);
        }
        std::scoped_lock lock(collectionMutex);
        if (pendingCollection == request) pendingCollection.reset();
        if (wait != WAIT_OBJECT_0 + 1 || !request->succeeded) return false;
        result = std::move(request->result);
        return true;
    }

    bool RunDiagnostics(std::int32_t requestId)
    {
        auto started = Envelope(requestId, "diagnostics.started");
        AppendNumber(started, "total", RuntimeDiagnosticsService::ItemCount);
        started += '}';
        if (!WriteFrame(std::move(started))) return false;
        DiagnosticsSnapshot snapshot;
        for (std::size_t index = 0; index < RuntimeDiagnosticsService::ItemCount; ++index)
        {
            if (Stopping()) return false;
            auto progress = Envelope(requestId, "diagnostics.progress");
            AppendNumber(progress, "completed", snapshot.items.size());
            AppendNumber(progress, "total", RuntimeDiagnosticsService::ItemCount);
            AppendText(progress, "currentItem", RuntimeDiagnosticsService::GetItemName(index));
            progress += '}';
            if (!WriteFrame(std::move(progress))) return false;

            DiagnosticsRun item;
            if (!Collect(index, item))
            {
                if (Stopping()) return false;
                throw std::runtime_error("Control Center UI collection did not complete.");
            }
            if (item.snapshot.items.size() != 1)
                throw std::runtime_error("Control Center expected one diagnostic item.");
            if (item.ollamaEndpoint)
            {
                // The existing loopback-only, headers-only probe uses 500 ms
                // network phase timeouts, no retries, credentials or inference.
                // It owns only copied endpoint text and cannot touch UI/runtime.
                if (Stopping()) return false;
                const auto status = ChatClient::ProbeLocalEndpoint(*item.ollamaEndpoint);
                if (Stopping()) return false;
                RuntimeDiagnosticsService::CompleteOllama(item.snapshot, status);
            }
            snapshot.version = std::move(item.snapshot.version);
            snapshot.items.push_back(std::move(item.snapshot.items.front()));
            RuntimeDiagnosticsService::Summarize(snapshot);

            auto completedItem = Envelope(requestId, "diagnostics.item");
            AppendNumber(completedItem, "completed", snapshot.items.size());
            AppendNumber(completedItem, "total", RuntimeDiagnosticsService::ItemCount);
            AppendItem(completedItem, snapshot.items.back());
            AppendSummary(completedItem, snapshot);
            completedItem += '}';
            if (!WriteFrame(std::move(completedItem))) return false;
        }
        auto completed = Envelope(requestId, "diagnostics.completed");
        AppendNumber(completed, "completed", snapshot.items.size());
        AppendNumber(completed, "total", RuntimeDiagnosticsService::ItemCount);
        AppendText(completed, "version", snapshot.version);
        AppendSummary(completed, snapshot);
        completed += '}';
        return WriteFrame(std::move(completed));
    }

    bool RunCommand(std::int32_t requestId, const std::string& method, const MemoryJson::Value& parameters)
    {
        if (!commandHandler)
            return SendError(requestId, "unavailable", L"控制中心操作暂时不可用，请稍后重试。");
        auto request = std::make_shared<Collection>(0);
        request->method = method;
        request->parameters = parameters;
        {
            std::scoped_lock lock(collectionMutex);
            pendingCollection = request;
        }
        DWORD wait = WAIT_FAILED;
        if (PostMessageW(uiWindow, collectMessage, 0, 0))
        {
            const HANDLE events[]{stopEvent.Get(), request->ready.Get()};
            wait = WaitForMultipleObjects(2, events, FALSE, CollectionTimeoutMilliseconds);
        }
        {
            std::scoped_lock lock(collectionMutex);
            if (pendingCollection == request) pendingCollection.reset();
            // Collection can finish between the wait timing out and this lock.
            // Treat that completion normally so reset always gets its exit path.
            if (wait != WAIT_OBJECT_0 + 1 && request->succeeded) wait = WAIT_OBJECT_0 + 1;
            if (wait != WAIT_OBJECT_0 + 1) request->abandoned = true;
        }
        if (Stopping()) return false;
        if (wait != WAIT_OBJECT_0 + 1)
            return SendError(requestId, "request_timeout", L"小棉未及时响应。操作可能仍在完成，请刷新状态后再继续。");
        if (!request->succeeded)
            return SendError(requestId, "operation_failed", request->error.empty()
                ? L"操作未能完成，请稍后重试。" : request->error);
        auto response = Envelope(requestId, method + ".result");
        response += ",\"result\":";
        response += request->commandResult;
        response += '}';
        const bool sent = WriteFrame(std::move(response));
        if (request->exitAfterResponse)
        {
            if (sent) WaitForResetReceipt(requestId);
            PostThreadMessageW(GetWindowThreadProcessId(uiWindow, nullptr), WM_QUIT, request->exitCode, 0);
        }
        return sent;
    }

    bool HandleRequest(std::string_view json)
    {
        MemoryJson::Value request;
        JsonTextGuard requestGuard{request};
        std::int32_t requestId = 0;
        try
        {
            ValidateRequestText(json);
            request = MemoryJson::Parse(json);
            const auto* id = request.FindMember("requestId");
            if (id && id->type == MemoryJson::ValueType::Integer && id->integerValue > 0
                && id->integerValue <= std::numeric_limits<std::int32_t>::max())
                requestId = static_cast<std::int32_t>(id->integerValue);
            if (!requestId || !(request.HasExactlyMembers({"protocolVersion", "requestId", "method"})
                    || request.HasExactlyMembers({"protocolVersion", "requestId", "method", "params"}))
                || request.FindMember("protocolVersion")->type != MemoryJson::ValueType::Integer
                || request.FindMember("method")->type != MemoryJson::ValueType::String)
                throw std::runtime_error("Control Center request envelope is invalid.");
            const auto* parameters = request.FindMember("params");
            if (parameters && parameters->type != MemoryJson::ValueType::Object)
                throw std::runtime_error("Control Center params must be an object.");
        }
        catch (...)
        {
            DesktopPresentationDebugLog::Write(L"Control Center IPC rejected a malformed request.");
            return SendError(requestId, "invalid_request", L"请求格式不正确，请重新打开控制中心。");
        }
        if (request.FindMember("protocolVersion")->integerValue != 1)
        {
            DesktopPresentationDebugLog::Write(L"Control Center IPC rejected an unsupported protocol version.");
            return SendError(requestId, "unsupported_version", L"控制中心与小棉的版本不兼容，请使用同一安装目录中的程序。");
        }
        const auto& method = request.FindMember("method")->stringValue;
        static constexpr std::string_view methods[]{
            "settings.get", "settings.save",
            "boundaries.get", "boundaries.pause", "boundaries.resume",
            "tuning.get", "tuning.preview", "tuning.save", "tuning.reload", "tuning.defaults",
            "tuning.models", "tuning.action", "data.get", "data.export", "data.reset",
            "data.open-folder", "data.clear", "usage.get", "usage.balance-refresh", "diagnostics.run",
            "diagnostics.export", "diagnostics.export-status",
            "character.capture", "character.open-settings", "character.open-interactions", "character.open-hub", "character.end-session"};
        if (std::find(std::begin(methods), std::end(methods), method) == std::end(methods))
        {
            DesktopPresentationDebugLog::Write(L"Control Center IPC rejected an unsupported method.");
            return SendError(requestId, "unknown_method", L"当前版本不支持此控制中心操作。");
        }
        if (isolatedInstanceKey.empty() && method.starts_with("character."))
            return SendError(requestId, "unknown_method", L"Private character command is unavailable.");
        if (!isolatedInstanceKey.empty() && method != "settings.get" && method != "tuning.get"
            && method != "tuning.preview" && method != "tuning.save" && method != "tuning.reload"
            && method != "tuning.action" && !method.starts_with("character."))
            return SendError(requestId, "isolated_scope", L"This session permits character settings only.");
        try
        {
            if (method == "diagnostics.run") return RunDiagnostics(requestId);
            MemoryJson::Value emptyParameters;
            emptyParameters.type = MemoryJson::ValueType::Object;
            const auto* parameters = request.FindMember("params");
            return RunCommand(requestId, method, parameters ? *parameters : emptyParameters);
        }
        catch (...)
        {
            DesktopPresentationDebugLog::Write(L"Control Center request could not be completed.");
            return !Stopping() && SendError(requestId, "operation_failed", L"控制中心操作未能完成，请刷新后重试。");
        }
    }

    void Serve() noexcept
    {
        try
        {
            while (!Stopping())
            {
                if (!Connect()) break;
                ULONG clientSession = 0;
                if (!GetNamedPipeClientSessionId(pipe.Get(), &clientSession) || clientSession != sessionId)
                {
                    DesktopPresentationDebugLog::Write(L"Control Center IPC rejected a client from another session.");
                    DisconnectNamedPipe(pipe.Get());
                    continue;
                }
                try
                {
                    std::string json;
                    FrameTextGuard frameGuard{json};
                    while (!Stopping() && ReadFrame(json))
                    {
                        const bool keepConnection = HandleRequest(json);
                        SecureZeroMemory(json.data(), json.size());
                        if (!keepConnection) break;
                    }
                }
                catch (...)
                {
                    DesktopPresentationDebugLog::Write(L"Control Center IPC client was disconnected after a request failure.");
                }
                // Never FlushFileBuffers: a client that stops reading must not
                // hold shutdown or the next connection hostage.
                DisconnectNamedPipe(pipe.Get());
            }
            if (!Stopping())
                DesktopPresentationDebugLog::Write(L"Control Center IPC stopped accepting clients; core runtime continues.");
        }
        catch (...)
        {
            DesktopPresentationDebugLog::Write(L"Control Center IPC worker stopped; core runtime continues.");
        }
    }
};

ControlCenterIpcServer::ControlCenterIpcServer() noexcept = default;

ControlCenterIpcServer::~ControlCenterIpcServer()
{
    Stop();
}

bool ControlCenterIpcServer::Start(HWND uiWindow, UINT collectMessage, CommandHandler handler, std::wstring_view isolatedInstanceKey) noexcept
{
    if (state_) return true;
    try
    {
        auto state = std::make_unique<State>();
        state->commandHandler = std::move(handler);
        state->isolatedInstanceKey = isolatedInstanceKey;
        state->Initialize(uiWindow, collectMessage);
        state->worker = std::thread([workerState = state.get()] { workerState->Serve(); });
        state_ = std::move(state);
        return true;
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(L"Control Center IPC is unavailable; core runtime continues.");
        return false;
    }
}

void ControlCenterIpcServer::Stop() noexcept
{
    if (!state_) return;
    SetEvent(state_->stopEvent.Get());
    CancelIoEx(state_->pipe.Get(), nullptr);
    // The worker cannot wait for this UI thread after stopEvent is signaled.
    // Only an already-started, bounded ChatClient probe may finish first.
    if (state_->worker.joinable()) state_->worker.join();
    state_.reset();
}

void ControlCenterIpcServer::ProcessPendingCollection(const RuntimeDiagnosticsContext& context) noexcept
{
    if (!state_ || state_->Stopping()) return;
    std::shared_ptr<State::Collection> request;
    try
    {
        {
            std::scoped_lock lock(state_->collectionMutex);
            request = std::exchange(state_->pendingCollection, {});
        }
        if (!request) return;
        // A timeout or a disconnected client cannot leave a queued mutation
        // behind. An operation already accepted by the UI completes normally.
        if (GetTickCount64() >= request->expiresAt
            || !PeekNamedPipe(state_->pipe.Get(), nullptr, 0, nullptr, nullptr, nullptr))
        {
            SetEvent(request->ready.Get());
            return;
        }
        if (request->method.empty())
        {
            auto result = RuntimeDiagnosticsService::CollectItem(context, request->itemIndex);
            std::scoped_lock lock(state_->collectionMutex);
            request->result = std::move(result);
            request->succeeded = true;
        }
        else
        {
            auto result = state_->commandHandler(request->method, request->parameters);
            if (result.empty() || result.front() != '{' || result.back() != '}'
                || result.size() > MaximumFrameBytes - 256)
                throw std::length_error("操作结果过大，请缩小查询范围后重试。");
            bool exitAfterResponse = false;
            int exitCode = EXIT_SUCCESS;
            if (request->method == "data.reset" || request->method == "character.end-session")
            {
                const auto resetResult = MemoryJson::Parse(result);
                const auto* exit = resetResult.FindMember("hostWillExit");
                exitAfterResponse = exit && exit->type == MemoryJson::ValueType::Boolean && exit->booleanValue;
                const auto* success = resetResult.FindMember("success");
                exitCode = success && success->type == MemoryJson::ValueType::Boolean && success->booleanValue
                    ? EXIT_SUCCESS : EXIT_FAILURE;
            }
            std::scoped_lock lock(state_->collectionMutex);
            request->exitAfterResponse = exitAfterResponse;
            request->exitCode = exitCode;
            request->commandResult = std::move(result);
            request->succeeded = true;
            if (exitAfterResponse && request->abandoned) PostQuitMessage(exitCode);
        }
    }
    catch (const std::exception& error)
    {
        if (request)
        {
            try
            {
                const auto message = MemoryJson::Utf8ToWide(error.what());
                std::scoped_lock lock(state_->collectionMutex);
                request->error = message.substr(0, 1024);
            }
            catch (...) {}
        }
        DesktopPresentationDebugLog::Write(L"Control Center request collection failed.");
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(L"Control Center diagnostics item collection failed.");
    }
    if (request) SetEvent(request->ready.Get());
}
