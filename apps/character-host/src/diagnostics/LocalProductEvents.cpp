#include "diagnostics/LocalProductEvents.h"
#include "memory/MemoryJson.h"

#include <Windows.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace
{
constexpr std::array KindNames{"first_launch", "session", "meaningful_interaction", "proactive_shown",
    "proactive_suppressed", "pause_or_mute", "crash", "runtime_error"};
constexpr std::array SourceNames{"recorder", "host", "chat", "character", "memo", "todo", "focus", "reminder",
    "proactive_idle", "proactive_return", "companion_boundary", "voice_settings", "proactive_settings"};
constexpr std::array ActionNames{"recording_enabled", "started", "healthy", "clean_end", "controlled_end",
    "fatal_end", "previous_unclean_unknown", "accepted", "saved", "deleted", "completed", "restored", "copied", "paused",
    "resumed", "ended", "created", "rescheduled", "cancelled", "shown", "suppressed", "muted", "unmuted",
    "disabled", "enabled", "fatal_exception", "optional_failure"};
constexpr std::array ReasonNames{"none", "recorder_first_observed", "recovery_clean", "recovery_starting",
    "recovery_healthy", "recovery_unavailable", "main_std_exception", "main_unknown_exception",
    "focus_active", "companion_paused", "service_unavailable", "disabled", "runtime_not_ready", "ui_busy",
    "inflight", "backoff", "quiet_hours", "daily_limit", "presence", "windows_notifications", "cooldown",
    "stale_interaction", "no_output", "show_failed", "preparation_failed", "consumed", "expired",
    "eligibility", "duration", "today", "tonight", "setting_changed", "optional_startup_failure", "queue_rejected"};
static_assert(KindNames.size() == static_cast<std::size_t>(ProductEventKind::Count));
static_assert(SourceNames.size() == static_cast<std::size_t>(ProductEventSource::Count));
static_assert(ActionNames.size() == static_cast<std::size_t>(ProductEventAction::Count));
static_assert(ReasonNames.size() == static_cast<std::size_t>(ProductEventReason::Count));

std::int64_t Now() noexcept
{
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
bool ValidId(std::string_view value) noexcept
{
    return value.size() == 32 && std::all_of(value.begin(), value.end(), [](char c)
        { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
std::string NewSessionId()
{
    GUID id{};
    if (FAILED(CoCreateGuid(&id))) throw std::runtime_error("Session identifier unavailable");
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    const auto* bytes = reinterpret_cast<const unsigned char*>(&id);
    for (std::size_t i = 0; i < sizeof(id); ++i)
    { result += digits[bytes[i] >> 4]; result += digits[bytes[i] & 15]; }
    return result;
}
template<class Enum, std::size_t N> bool InRange(Enum value, const std::array<const char*, N>&) noexcept
{ return static_cast<std::size_t>(value) < N; }
bool Valid(const LocalProductEvent& event) noexcept
{
    if (!(InRange(event.kind, KindNames) && InRange(event.source, SourceNames)
        && InRange(event.action, ActionNames) && InRange(event.reason, ReasonNames)
        && ValidId(event.sessionId) && event.firstUtcSeconds > 0
        && event.lastUtcSeconds >= event.firstUtcSeconds && event.lastUtcSeconds <= 253402300799LL
        && event.count > 0 && event.count <= 1000000)) return false;
    const bool fatal = event.reason == ProductEventReason::MainStdException || event.reason == ProductEventReason::MainUnknownException;
    const bool recovery = event.reason == ProductEventReason::RecoveryClean || event.reason == ProductEventReason::RecoveryStarting
        || event.reason == ProductEventReason::RecoveryHealthy || event.reason == ProductEventReason::RecoveryUnavailable;
    const bool proactive = event.source == ProductEventSource::ProactiveIdle || event.source == ProductEventSource::ProactiveReturn;
    switch (event.kind)
    {
    case ProductEventKind::FirstLaunch:
        return event.source == ProductEventSource::Recorder && event.action == ProductEventAction::RecordingEnabled
            && event.reason == ProductEventReason::RecorderFirstObserved && event.count == 1;
    case ProductEventKind::Crash:
        return event.source == ProductEventSource::Host && event.action == ProductEventAction::FatalException && fatal && event.count == 1;
    case ProductEventKind::Session:
        if (event.count != 1) return false;
        if (event.action == ProductEventAction::PreviousUncleanUnknown) return event.source == ProductEventSource::Recorder && recovery;
        if (event.source != ProductEventSource::Host) return false;
        if (event.action == ProductEventAction::Started) return recovery;
        if (event.action == ProductEventAction::FatalEnd) return fatal;
        return event.reason == ProductEventReason::None && (event.action == ProductEventAction::Healthy
            || event.action == ProductEventAction::CleanEnd || event.action == ProductEventAction::ControlledEnd);
    case ProductEventKind::MeaningfulInteraction:
        if (event.reason != ProductEventReason::None) return false;
        switch (event.source)
        {
        case ProductEventSource::Chat:
        case ProductEventSource::Character: return event.action == ProductEventAction::Accepted;
        case ProductEventSource::Memo: return event.action == ProductEventAction::Saved || event.action == ProductEventAction::Deleted;
        case ProductEventSource::Todo: return event.action == ProductEventAction::Saved || event.action == ProductEventAction::Deleted
            || event.action == ProductEventAction::Completed || event.action == ProductEventAction::Restored || event.action == ProductEventAction::Copied;
        case ProductEventSource::Focus: return event.action == ProductEventAction::Started || event.action == ProductEventAction::Paused
            || event.action == ProductEventAction::Resumed || event.action == ProductEventAction::Ended;
        case ProductEventSource::Reminder: return event.action == ProductEventAction::Created
            || event.action == ProductEventAction::Rescheduled || event.action == ProductEventAction::Cancelled;
        default: return false;
        }
    case ProductEventKind::ProactiveShown: return proactive && event.action == ProductEventAction::Shown && event.reason == ProductEventReason::None;
    case ProductEventKind::ProactiveSuppressed:
        return proactive && event.action == ProductEventAction::Suppressed
            && ((event.reason >= ProductEventReason::FocusActive && event.reason <= ProductEventReason::Eligibility)
                || event.reason == ProductEventReason::QueueRejected);
    case ProductEventKind::PauseOrMute:
        if (event.source == ProductEventSource::CompanionBoundary)
            return (event.action == ProductEventAction::Resumed && event.reason == ProductEventReason::None)
                || (event.action == ProductEventAction::Paused && (event.reason == ProductEventReason::Duration
                    || event.reason == ProductEventReason::Today || event.reason == ProductEventReason::Tonight));
        if (event.reason != ProductEventReason::SettingChanged) return false;
        return (event.source == ProductEventSource::VoiceSettings
                && (event.action == ProductEventAction::Muted || event.action == ProductEventAction::Unmuted))
            || (event.source == ProductEventSource::ProactiveSettings
                && (event.action == ProductEventAction::Disabled || event.action == ProductEventAction::Enabled));
    case ProductEventKind::RuntimeError:
        return event.action == ProductEventAction::OptionalFailure
            && ((event.source == ProductEventSource::Host && event.reason == ProductEventReason::OptionalStartupFailure)
                || (proactive && event.reason == ProductEventReason::ShowFailed));
    default: return false;
    }
}
void Field(std::string& json, const char* name, std::string_view value)
{
    json += ",\""; json += name; json += "\":"; MemoryJson::AppendEscapedString(json, value);
}
void Number(std::string& json, const char* name, std::int64_t value)
{ json += ",\""; json += name; json += "\":"; json += std::to_string(value); }
std::string Encode(const LocalProductEvent& event)
{
    std::string json = "{\"schema\":1";
    Field(json, "event", KindNames[static_cast<std::size_t>(event.kind)]);
    Field(json, "source", SourceNames[static_cast<std::size_t>(event.source)]);
    Field(json, "action", ActionNames[static_cast<std::size_t>(event.action)]);
    Field(json, "reason", ReasonNames[static_cast<std::size_t>(event.reason)]);
    Field(json, "session_id", event.sessionId);
    Number(json, "first_utc_seconds", event.firstUtcSeconds);
    Number(json, "last_utc_seconds", event.lastUtcSeconds);
    Number(json, "count", event.count);
    json += '}';
    return json;
}
const MemoryJson::Value& Member(const MemoryJson::Value& object, const char* name, MemoryJson::ValueType type)
{
    const auto* value = object.FindMember(name);
    if (!value || value->type != type) throw std::runtime_error("Invalid event store field");
    return *value;
}
template<class Enum, std::size_t N> Enum ReadEnum(const MemoryJson::Value& object, const char* name,
    const std::array<const char*, N>& names)
{
    const auto& text = Member(object, name, MemoryJson::ValueType::String).stringValue;
    const auto found = std::find_if(names.begin(), names.end(), [&](const char* known) { return text == known; });
    if (found == names.end()) throw std::runtime_error("Unknown event field");
    return static_cast<Enum>(found - names.begin());
}
LocalProductEvent Decode(const MemoryJson::Value& value)
{
    if (!value.HasExactlyMembers({"schema", "event", "source", "action", "reason", "session_id", "first_utc_seconds", "last_utc_seconds", "count"})
        || Member(value, "schema", MemoryJson::ValueType::Integer).integerValue != 1)
        throw std::runtime_error("Unsupported event schema");
    LocalProductEvent event;
    event.kind = ReadEnum<ProductEventKind>(value, "event", KindNames);
    event.source = ReadEnum<ProductEventSource>(value, "source", SourceNames);
    event.action = ReadEnum<ProductEventAction>(value, "action", ActionNames);
    event.reason = ReadEnum<ProductEventReason>(value, "reason", ReasonNames);
    event.sessionId = Member(value, "session_id", MemoryJson::ValueType::String).stringValue;
    event.firstUtcSeconds = Member(value, "first_utc_seconds", MemoryJson::ValueType::Integer).integerValue;
    event.lastUtcSeconds = Member(value, "last_utc_seconds", MemoryJson::ValueType::Integer).integerValue;
    const auto count = Member(value, "count", MemoryJson::ValueType::Integer).integerValue;
    if (count < 1 || count > 1000000) throw std::runtime_error("Invalid event count");
    event.count = static_cast<std::uint32_t>(count);
    if (!Valid(event)) throw std::runtime_error("Invalid event record");
    return event;
}
bool SafePath(std::filesystem::path path) noexcept
{
    try
    {
        if (!path.is_absolute()) return false;
        while (!path.empty())
        {
            const auto attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES)
            {
                const auto error = GetLastError();
                if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return false;
            }
            else if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) return false;
            const auto parent = path.parent_path();
            if (parent == path) break;
            path = parent;
        }
        return true;
    }
    catch (...) { return false; }
}
struct Handle final
{
    HANDLE value = INVALID_HANDLE_VALUE;
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};
std::string ReadStore(const std::filesystem::path& path, bool& missing)
{
    if (!SafePath(path)) throw std::runtime_error("Event path unavailable");
    Handle file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE)
    {
        if (GetLastError() == ERROR_FILE_NOT_FOUND) { missing = true; return {}; }
        throw std::runtime_error("Event store unavailable");
    }
    BY_HANDLE_FILE_INFORMATION info{};
    LARGE_INTEGER length{};
    if (!GetFileInformationByHandle(file.value, &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
        || !GetFileSizeEx(file.value, &length) || length.QuadPart <= 0
        || length.QuadPart > LocalProductEvents::MaximumStoreBytes)
        throw std::runtime_error("Invalid event store size");
    std::string text(static_cast<std::size_t>(length.QuadPart), '\0');
    DWORD read = 0;
    if (!ReadFile(file.value, text.data(), static_cast<DWORD>(text.size()), &read, nullptr) || read != text.size())
        throw std::runtime_error("Event store read failed");
    return text;
}
bool WriteStore(const std::filesystem::path& path, const std::string& text) noexcept
{
    try
    {
        auto temporary = path; temporary += L".tmp";
        if (text.size() > LocalProductEvents::MaximumStoreBytes || !SafePath(path) || !SafePath(temporary)) return false;
        // Only remove our fixed temporary link; never truncate a pre-existing
        // temporary file/hard link that might refer to another file.
        if (!DeleteFileW(temporary.c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) return false;
        bool written = false;
        {
            Handle file{CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
            if (file.value == INVALID_HANDLE_VALUE) return false;
            DWORD count = 0;
            written = WriteFile(file.value, text.data(), static_cast<DWORD>(text.size()), &count, nullptr)
                && count == text.size() && FlushFileBuffers(file.value);
        }
        if (written && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        DeleteFileW(temporary.c_str());
    }
    catch (...) {}
    return false;
}
ProductEventReason RecoveryReason(const StartupBeginResult& recovery) noexcept
{
    if (recovery.previousStateStatus != StartupStateLoadStatus::Loaded) return ProductEventReason::RecoveryUnavailable;
    if (recovery.previousPhase == StartupPhase::Starting) return ProductEventReason::RecoveryStarting;
    if (recovery.previousPhase == StartupPhase::Healthy) return ProductEventReason::RecoveryHealthy;
    return ProductEventReason::RecoveryClean;
}
}

struct LocalProductEvents::State final
{
    mutable std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
    std::filesystem::path directory, path;
    std::string sessionId, lastSessionId, sessionState = "active";
    std::int64_t startedUtcSeconds = 0;
    StartupBeginResult recovery;
    std::deque<LocalProductEvent> pending;
    LocalProductEventSnapshot snapshot;
    bool stopping = false, finished = false, workerFinished = false;

    void Add(LocalProductEvent event)
    {
        auto& events = snapshot.events;
        const bool merge = event.kind != ProductEventKind::Session && event.kind != ProductEventKind::FirstLaunch
            && event.kind != ProductEventKind::Crash;
        if (merge)
        {
            const auto found = std::find_if(events.rbegin(), events.rend(), [&](const LocalProductEvent& old)
            {
                return old.kind == event.kind && old.source == event.source && old.action == event.action
                    && old.reason == event.reason && old.sessionId == event.sessionId && old.count < 1000000
                    && event.firstUtcSeconds >= old.lastUtcSeconds
                    && event.firstUtcSeconds - old.firstUtcSeconds < MergeWindowSeconds;
            });
            if (found != events.rend()) { ++found->count; found->lastUtcSeconds = event.lastUtcSeconds; return; }
        }
        events.push_back(std::move(event));
    }
    void Trim()
    {
        auto& events = snapshot.events;
        const auto previousSize = events.size();
        const auto cutoff = Now() - static_cast<std::int64_t>(RetentionDays) * 86400;
        std::erase_if(events, [cutoff](const LocalProductEvent& event) { return event.lastUtcSeconds < cutoff; });
        if (events.size() > MaximumRecords) events.erase(events.begin(), events.end() - MaximumRecords);
        snapshot.evictedThisRun += previousSize - events.size();
    }
    std::string EncodeStore()
    {
        std::string json = "{\"schema\":1";
        Number(json, "recording_started_utc_seconds", snapshot.recordingStartedUtcSeconds);
        Field(json, "last_session_id", lastSessionId);
        Field(json, "session_state", sessionState);
        json += ",\"events\":";
        json += LocalProductEvents::SerializeEvents(snapshot);
        json += '}';
        return json;
    }
    void Main() noexcept
    {
        try
        {
            if (!SafePath(directory)) throw std::runtime_error("Event directory unavailable");
            std::filesystem::create_directories(directory);
            const auto lockPath = directory / L"writer.lock";
            if (!SafePath(lockPath)) throw std::runtime_error("Event lock path unavailable");
            Handle writer{CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
            if (writer.value == INVALID_HANDLE_VALUE)
            {
                const auto error = GetLastError();
                std::lock_guard lock(mutex);
                snapshot.status = error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION
                    ? ProductEventStorageStatus::Busy : ProductEventStorageStatus::Unavailable;
                pending.clear(); return;
            }
            bool missing = false;
            const auto text = ReadStore(path, missing);
            {
                std::lock_guard lock(mutex);
                if (missing)
                {
                    snapshot.recordingStartedUtcSeconds = startedUtcSeconds;
                    Add({ProductEventKind::FirstLaunch, ProductEventSource::Recorder, ProductEventAction::RecordingEnabled,
                        ProductEventReason::RecorderFirstObserved, sessionId, startedUtcSeconds, startedUtcSeconds});
                }
                else
                {
                    const auto root = MemoryJson::Parse(text);
                    if (!root.HasExactlyMembers({"schema", "recording_started_utc_seconds", "last_session_id", "session_state", "events"})
                        || Member(root, "schema", MemoryJson::ValueType::Integer).integerValue != 1)
                        throw std::runtime_error("Unsupported event store");
                    snapshot.recordingStartedUtcSeconds = Member(root, "recording_started_utc_seconds", MemoryJson::ValueType::Integer).integerValue;
                    lastSessionId = Member(root, "last_session_id", MemoryJson::ValueType::String).stringValue;
                    const auto previousState = Member(root, "session_state", MemoryJson::ValueType::String).stringValue;
                    if (!ValidId(lastSessionId) || snapshot.recordingStartedUtcSeconds <= 0
                        || snapshot.recordingStartedUtcSeconds > 253402300799LL
                        || (previousState != "active" && previousState != "clean" && previousState != "controlled" && previousState != "fatal"))
                        throw std::runtime_error("Invalid recording state");
                    const auto& events = Member(root, "events", MemoryJson::ValueType::Array).values;
                    if (events.size() > MaximumRecords) throw std::runtime_error("Event capacity exceeded");
                    for (const auto& value : events) snapshot.events.push_back(Decode(value));
                    // This is an observation now, only about a session this recorder saw.
                    // Recovery metadata alone never manufactures historical events/crashes.
                    if (previousState == "active")
                    {
                        const auto observedAt = Now();
                        Add({ProductEventKind::Session, ProductEventSource::Recorder, ProductEventAction::PreviousUncleanUnknown,
                            RecoveryReason(recovery), lastSessionId, observedAt, observedAt});
                    }
                }
                lastSessionId = sessionId;
                Add({ProductEventKind::Session, ProductEventSource::Host, ProductEventAction::Started,
                    RecoveryReason(recovery), sessionId, startedUtcSeconds, startedUtcSeconds});
                Trim();
                snapshot.status = ProductEventStorageStatus::Ready;
                snapshot.writeInProgress = true;
            }
            bool first = true;
            for (;;)
            {
                std::string output;
                bool done = false;
                {
                    std::unique_lock lock(mutex);
                    if (!first) wake.wait_for(lock, std::chrono::seconds(60), [&] { return stopping || !pending.empty(); });
                    if (!first && !stopping && !pending.empty())
                        wake.wait_for(lock, std::chrono::milliseconds(250), [&] { return stopping; });
                    bool changed = first || !pending.empty() || snapshot.status == ProductEventStorageStatus::WriteFailed;
                    first = false;
                    while (!pending.empty()) { Add(std::move(pending.front())); pending.pop_front(); }
                    const auto evictedBefore = snapshot.evictedThisRun;
                    Trim();
                    changed = changed || snapshot.evictedThisRun != evictedBefore;
                    done = stopping;
                    if (!changed) { if (done) return; continue; }
                    snapshot.writeInProgress = true;
                    output = EncodeStore();
                    while (output.size() > MaximumStoreBytes && !snapshot.events.empty())
                    {
                        snapshot.events.erase(snapshot.events.begin()); ++snapshot.evictedThisRun;
                        output = EncodeStore();
                    }
                }
                const bool saved = WriteStore(path, output);
                {
                    std::lock_guard lock(mutex);
                    snapshot.status = saved ? ProductEventStorageStatus::Ready : ProductEventStorageStatus::WriteFailed;
                    snapshot.writeInProgress = false;
                }
                if (done) return;
            }
        }
        catch (...)
        {
            std::lock_guard lock(mutex);
            snapshot.status = ProductEventStorageStatus::ReadFailed;
            snapshot.writeInProgress = false;
            snapshot.recordingStartedUtcSeconds = 0;
            snapshot.events.clear(); pending.clear();
        }
    }
};

LocalProductEvents& LocalProductEvents::Instance() noexcept { static LocalProductEvents instance; return instance; }
LocalProductEvents::~LocalProductEvents() { Shutdown(); }
void LocalProductEvents::Start(const AIFriendsAppDataLayout& layout, const StartupBeginResult& recovery) noexcept
{
    if (state_) return;
    try
    {
        if (layout.logsDirectory.lexically_normal() != (layout.rootDirectory / L"logs").lexically_normal()) return;
        auto state = std::make_shared<State>();
        state->directory = layout.logsDirectory / L"product-events";
        state->path = state->directory / L"events-v1.json";
        state->sessionId = NewSessionId(); state->recovery = recovery;
        state->startedUtcSeconds = Now();
        state->snapshot.status = ProductEventStorageStatus::Starting;
        state_ = state;
        state->worker = std::thread([state]
        {
            state->Main();
            { std::lock_guard lock(state->mutex); state->workerFinished = true; }
            state->wake.notify_all();
        });
    }
    catch (...) { state_.reset(); }
}
void LocalProductEvents::Record(ProductEventKind kind, ProductEventSource source, ProductEventAction action,
    ProductEventReason reason) noexcept
{
    try
    {
        const auto state = state_;
        if (!state) return;
        const auto now = Now();
        LocalProductEvent event{kind, source, action, reason, state->sessionId, now, now};
        if (!Valid(event)) return;
        std::lock_guard lock(state->mutex);
        if (state->finished || state->stopping || (state->snapshot.status != ProductEventStorageStatus::Starting
            && state->snapshot.status != ProductEventStorageStatus::Ready && state->snapshot.status != ProductEventStorageStatus::WriteFailed)) return;
        if (state->pending.size() >= MaximumPending) { ++state->snapshot.droppedThisRun; return; }
        state->pending.push_back(std::move(event));
        state->wake.notify_one();
    }
    catch (...) {}
}
void LocalProductEvents::Finish(bool clean, ProductEventReason fatal) noexcept
{
    try
    {
        const auto state = state_;
        if (!state) return;
        std::lock_guard lock(state->mutex);
        if (state->finished) return;
        state->finished = true;
        const bool confirmedFatal = fatal == ProductEventReason::MainStdException || fatal == ProductEventReason::MainUnknownException;
        state->sessionState = confirmedFatal ? "fatal" : clean ? "clean" : "controlled";
        while (state->pending.size() >= MaximumPending - 1) { state->pending.pop_front(); ++state->snapshot.droppedThisRun; }
        const auto now = Now();
        if (confirmedFatal) state->pending.push_back({ProductEventKind::Crash, ProductEventSource::Host,
            ProductEventAction::FatalException, fatal, state->sessionId, now, now});
        state->pending.push_back({ProductEventKind::Session, ProductEventSource::Host,
            confirmedFatal ? ProductEventAction::FatalEnd : clean ? ProductEventAction::CleanEnd : ProductEventAction::ControlledEnd,
            confirmedFatal ? fatal : ProductEventReason::None, state->sessionId, now, now});
        state->wake.notify_one();
    }
    catch (...) {}
}
void LocalProductEvents::Shutdown() noexcept
{
    const auto state = state_;
    if (!state) return;
    bool completed = false;
    {
        std::unique_lock lock(state->mutex);
        state->stopping = true; state->wake.notify_one();
        if (!state->worker.joinable()) return;
        completed = state->wake.wait_for(lock, std::chrono::seconds(2), [&] { return state->workerFinished; });
    }
    if (completed) state->worker.join();
    else state->worker.detach(); // Owns only its State; slow storage must not hold the host open.
}
LocalProductEventSnapshot LocalProductEvents::Snapshot() const noexcept
{
    try
    {
        const auto state = state_;
        if (!state) return {};
        std::lock_guard lock(state->mutex);
        auto result = state->snapshot; result.pendingCount = state->pending.size();
        return result;
    }
    catch (...) { LocalProductEventSnapshot result; result.status = ProductEventStorageStatus::ReadFailed; return result; }
}
std::string LocalProductEvents::SerializeEvents(const LocalProductEventSnapshot& snapshot)
{
    std::string json = "[";
    bool first = true;
    const auto cutoff = Now() - static_cast<std::int64_t>(RetentionDays) * 86400;
    std::size_t count = 0;
    for (const auto& event : snapshot.events)
    {
        if (!Valid(event) || event.lastUtcSeconds < cutoff || count >= MaximumRecords) continue;
        if (!first) json += ',';
        first = false; json += Encode(event); ++count;
    }
    json += ']';
    return json;
}
const char* LocalProductEvents::StorageStatusName(ProductEventStorageStatus status) noexcept
{
    switch (status)
    {
    case ProductEventStorageStatus::Starting: return "starting";
    case ProductEventStorageStatus::Ready: return "ready";
    case ProductEventStorageStatus::WriteFailed: return "write_failed";
    case ProductEventStorageStatus::ReadFailed: return "read_failed";
    case ProductEventStorageStatus::Busy: return "writer_busy";
    case ProductEventStorageStatus::Unavailable: return "unavailable";
    default: return "not_started";
    }
}
