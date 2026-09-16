#include "diagnostics/DiagnosticSupportBundle.h"
#include "diagnostics/LocalProductEvents.h"
#include "diagnostics/RuntimeDiagnosticsService.h"
#include "memory/MemoryJson.h"
#include "Version.h"

#include <Windows.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace
{
struct Entry final { std::string name, data; };
struct CapturedPayload final { std::vector<Entry> entries; bool incomplete = false; };
constexpr std::array BundleNames{"manifest.json", "product-events.json", "diagnostics.json", "README.txt"};
constexpr std::array DiagnosticIds{"application", "config", "recovery", "assets", "data", "chat",
    "ollama", "tts", "history", "memory", "reminder", "presentation", "startup"};
static_assert(DiagnosticIds.size() == RuntimeDiagnosticsService::SupportBundleItemCount);
std::int64_t Now() noexcept
{ return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
void String(std::string& json, const char* key, std::string_view value)
{ json += ",\""; json += key; json += "\":"; MemoryJson::AppendEscapedString(json, value); }
void Number(std::string& json, const char* key, std::int64_t value)
{ json += ",\""; json += key; json += "\":"; json += std::to_string(value); }
void Boolean(std::string& json, const char* key, bool value)
{ json += ",\""; json += key; json += value ? "\":true" : "\":false"; }
const char* Phase(StartupPhase phase) noexcept
{
    switch (phase) { case StartupPhase::Starting: return "starting"; case StartupPhase::Healthy: return "healthy";
    case StartupPhase::Clean: return "clean"; default: return "unknown"; }
}
const char* LoadStatus(StartupStateLoadStatus status) noexcept
{
    switch (status) { case StartupStateLoadStatus::Missing: return "missing"; case StartupStateLoadStatus::Loaded: return "loaded";
    case StartupStateLoadStatus::Corrupt: return "corrupt"; case StartupStateLoadStatus::IoFailure: return "io_failure";
    default: return "unknown"; }
}
const char* RecoveryAction(RuntimeConfigRecoveryAction action) noexcept
{
    switch (action)
    {
    case RuntimeConfigRecoveryAction::UsePrimary: return "use_primary";
    case RuntimeConfigRecoveryAction::UseFreshDefaults: return "fresh_defaults";
    case RuntimeConfigRecoveryAction::RestoredLastKnownGood: return "restored_last_good";
    case RuntimeConfigRecoveryAction::PersistedSafeFallback: return "persisted_safe_fallback";
    case RuntimeConfigRecoveryAction::PersistedUserSafeSettings: return "persisted_user_safe_settings";
    case RuntimeConfigRecoveryAction::InMemorySafeFallback: return "in_memory_safe_fallback";
    default: return "unknown";
    }
}
const char* Severity(DiagnosticSeverity severity) noexcept
{
    switch (severity) { case DiagnosticSeverity::Normal: return "normal"; case DiagnosticSeverity::Warning: return "warning";
    case DiagnosticSeverity::Error: return "error"; default: return "unknown"; }
}
std::string Version()
{
    const std::string version = AIFRIENDS_VERSION_STRING;
    if (version.size() > 64 || !std::all_of(version.begin(), version.end(), [](unsigned char c)
        { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == '-' || c == '+'; }))
        return "unavailable";
    return version;
}
CapturedPayload Capture(const RuntimeDiagnosticsContext& context)
{
    const auto observedAt = Now();
    const auto events = LocalProductEvents::Instance().Snapshot();
    std::string manifest = "{\"schema\":1,\"product\":\"AI Friends Next\",\"bundle_type\":\"local_support\"";
    String(manifest, "app_version", Version());
    Number(manifest, "created_utc_seconds", observedAt);
    String(manifest, "event_storage_status", LocalProductEvents::StorageStatusName(events.status));
    if (events.recordingStartedUtcSeconds > 0) Number(manifest, "recording_started_utc_seconds", events.recordingStartedUtcSeconds);
    else manifest += ",\"recording_started_utc_seconds\":null";
    String(manifest, "first_launch_scope", "first_observed_local_recording_not_product_install");
    String(manifest, "session_time_basis", "observed_process_lifecycle_not_active_duration");
    String(manifest, "crash_coverage", "existing_main_fatal_exception_boundaries_only");
    String(manifest, "unknown_exit_policy", "previous_recorded_session_without_end_is_unknown_not_confirmed_crash");
    String(manifest, "proactive_suppression_unit", "eligible_gate_state_transition_or_discarded_opportunity_not_poll_count");
    Number(manifest, "retention_days", LocalProductEvents::RetentionDays);
    Number(manifest, "maximum_records", LocalProductEvents::MaximumRecords);
    Number(manifest, "maximum_store_bytes", LocalProductEvents::MaximumStoreBytes);
    Number(manifest, "merge_window_seconds", LocalProductEvents::MergeWindowSeconds);
    Number(manifest, "pending_events_not_in_snapshot", static_cast<std::int64_t>(events.pendingCount));
    Boolean(manifest, "event_write_in_progress", events.writeInProgress);
    Number(manifest, "dropped_this_run", static_cast<std::int64_t>(events.droppedThisRun));
    Number(manifest, "evicted_this_run", static_cast<std::int64_t>(events.evictedThisRun));
    manifest += ",\"files\":[\"manifest.json\",\"product-events.json\",\"diagnostics.json\",\"README.txt\"]}";

    std::string diagnostics = "{\"schema\":1";
    Number(diagnostics, "observed_utc_seconds", observedAt);
    diagnostics += ",\"checks\":[";
    for (std::size_t index = 0; index < DiagnosticIds.size(); ++index)
    {
        if (index) diagnostics += ',';
        std::string item = "{\"id\":"; MemoryJson::AppendEscapedString(item, DiagnosticIds[index]);
        const char* status = "collection_failed";
        try
        {
            // Reuse the existing checks without copying their descriptive text.
            // Export does not run the separate Ollama/network probe.
            const auto check = RuntimeDiagnosticsService::CollectItem(context, index);
            if (!check.snapshot.items.empty() && check.snapshot.items.front().id == DiagnosticIds[index])
                status = index == 6 ? (check.ollamaEndpoint ? "not_probed" : "not_used") : Severity(check.snapshot.items.front().severity);
        }
        catch (...) {}
        String(item, "status", status); item += '}'; diagnostics += item;
    }
    diagnostics += "],\"startup_recovery\":{\"available\":";
    diagnostics += context.recovery ? "true" : "false";
    if (context.recovery)
    {
        const auto& begin = context.recovery->GetBeginResult();
        String(diagnostics, "previous_state_load", LoadStatus(begin.previousStateStatus));
        String(diagnostics, "previous_phase", begin.previousStateStatus == StartupStateLoadStatus::Loaded ? Phase(begin.previousPhase) : "unknown");
        String(diagnostics, "current_phase", Phase(context.recovery->GetCurrentState().phase));
        Boolean(diagnostics, "previous_runtime_exit_unclean", begin.previousRuntimeExitWasUnclean);
        Boolean(diagnostics, "recovery_required", begin.recoveryRequired);
        Boolean(diagnostics, "tracking_enabled", context.recovery->IsTrackingEnabled());
        Boolean(diagnostics, "startup_state_persisted", begin.statePersisted);
        Number(diagnostics, "consecutive_startup_failures", begin.consecutiveStartupFailures);
    }
    String(diagnostics, "config_recovery_action", RecoveryAction(context.configRecovery.action));
    Boolean(diagnostics, "persistent_config_writes_allowed", context.configRecovery.persistentConfigWritesAllowed);
    diagnostics += "}}";
    CapturedPayload result;
    result.entries = {{"manifest.json", std::move(manifest)}, {"product-events.json", LocalProductEvents::SerializeEvents(events)},
        {"diagnostics.json", std::move(diagnostics)}, {"README.txt",
        "AI Friends Next - local diagnostic support bundle v1\n\n"
        "Manually exported by Native. No automatic upload.\n"
        "Contents are regenerated from a closed field whitelist, not copied from log/data directories.\n"
        "No business text, credentials, user names, personal paths, model names, URLs, raw requests/responses, screenshots or memory dumps.\n"
        "Session IDs are random per recorded launch, not installation/device/user identifiers.\n"
        "first_launch means first observed activation of local recording, never first product installation. No historical backfill.\n"
        "A previous recorded session without an end is observed as unknown on the next launch, not confirmed as a crash.\n"
        "crash covers only exceptions reaching the existing fatal main boundary; forced termination, power loss, native faults and failure before recording may be unobserved.\n"
        "The existing recovery system's failure count is not a crash count.\n"
        "Meaningful interaction records accepted manual chat, valid head touch and successful manual tool actions; not launch/drag/polls/automatic messages.\n"
        "Suppression records gate-state changes after an idle opportunity is due, or discarded return/generated opportunities, not poll ticks.\n"
        "Merged record count is the number of observed actions in that record, not users, sessions or retention.\n"
        "Retention/capacity/queue loss can make the event history incomplete; pending events may be absent. See manifest.\n"
        "No DAU, D1/D7 retention, meaningful-session threshold, active-duration or crash-rate definition is inferred.\n"
        "Diagnostic entries include only fixed check IDs/status codes and selected recovery flags. Ollama is not probed during export.\n"}};
    result.incomplete = events.status != ProductEventStorageStatus::Ready || events.pendingCount != 0
        || events.writeInProgress || events.droppedThisRun != 0 || events.evictedThisRun != 0;
    return result;
}

void U16(std::string& out, std::uint16_t value)
{ out.push_back(static_cast<char>(value)); out.push_back(static_cast<char>(value >> 8)); }
void U32(std::string& out, std::uint32_t value)
{ U16(out, static_cast<std::uint16_t>(value)); U16(out, static_cast<std::uint16_t>(value >> 16)); }
std::uint32_t Crc32(std::string_view data) noexcept
{
    std::uint32_t crc = 0xffffffff;
    for (const unsigned char byte : data)
    {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ (0xedb88320 & (0U - (crc & 1U)));
    }
    return ~crc;
}
std::string Zip(const std::vector<Entry>& entries)
{
    // Small, bounded ZIP/STORE archive. Four fixed ASCII entry names; no ZIP64,
    // compression dependency, directory walk, arbitrary filename or copied file.
    if (entries.size() != BundleNames.size()) throw std::runtime_error("Invalid support payload");
    std::string bytes, central;
    for (std::size_t index = 0; index < entries.size(); ++index)
    {
        const auto& entry = entries[index];
        if (entry.name != BundleNames[index]) throw std::runtime_error("Unsupported support entry");
        if (entry.data.size() > LocalProductEvents::MaximumStoreBytes || entry.name.size() > 64)
            throw std::runtime_error("Support payload exceeds its limit");
        const auto size = static_cast<std::uint32_t>(entry.data.size());
        const auto nameSize = static_cast<std::uint16_t>(entry.name.size());
        const auto offset = static_cast<std::uint32_t>(bytes.size());
        const auto crc = Crc32(entry.data);
        U32(bytes, 0x04034b50); U16(bytes, 20); U16(bytes, 0x0800); U16(bytes, 0); U16(bytes, 0); U16(bytes, 33);
        U32(bytes, crc); U32(bytes, size); U32(bytes, size); U16(bytes, nameSize); U16(bytes, 0);
        bytes += entry.name; bytes += entry.data;
        U32(central, 0x02014b50); U16(central, 20); U16(central, 20); U16(central, 0x0800); U16(central, 0);
        U16(central, 0); U16(central, 33); U32(central, crc); U32(central, size); U32(central, size);
        U16(central, nameSize); U16(central, 0); U16(central, 0); U16(central, 0); U16(central, 0); U32(central, 0); U32(central, offset);
        central += entry.name;
    }
    const auto centralOffset = static_cast<std::uint32_t>(bytes.size());
    bytes += central;
    U32(bytes, 0x06054b50); U16(bytes, 0); U16(bytes, 0); U16(bytes, 4); U16(bytes, 4);
    U32(bytes, static_cast<std::uint32_t>(central.size())); U32(bytes, centralOffset); U16(bytes, 0);
    if (bytes.size() > DiagnosticSupportBundle::MaximumBundleBytes) throw std::runtime_error("Support archive exceeds its limit");
    return bytes;
}
bool LocalDestination(const std::filesystem::path& path) noexcept
{
    try
    {
        if (!path.is_absolute()) return false;
        const auto drive = GetDriveTypeW(path.root_path().c_str());
        if (drive != DRIVE_FIXED && drive != DRIVE_REMOVABLE) return false;
        auto current = path.lexically_normal();
        while (!current.empty())
        {
            const auto attributes = GetFileAttributesW(current.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)
                || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
            const auto parent = current.parent_path();
            if (parent == current) break;
            current = parent;
        }
        return true;
    }
    catch (...) { return false; }
}
std::string NewId()
{
    GUID guid{}; if (FAILED(CoCreateGuid(&guid))) throw std::runtime_error("支持包标识生成失败，请重试。");
    const auto* bytes = reinterpret_cast<const unsigned char*>(&guid);
    constexpr char hex[] = "0123456789abcdef";
    std::string id;
    for (std::size_t i = 0; i < sizeof(guid); ++i) { id += hex[bytes[i] >> 4]; id += hex[bytes[i] & 15]; }
    return id;
}
}

struct DiagnosticSupportBundle::Job final
{
    mutable std::mutex mutex;
    std::atomic<bool> cancelled = false;
    std::string id, status = "running";
    std::filesystem::path path;
    bool eventHistoryIncomplete = false;
    void Write(std::vector<Entry> entries) noexcept
    {
        bool success = false;
        bool temporaryCreated = false;
        std::filesystem::path temporary;
        try
        {
            const auto bytes = Zip(entries);
            temporary = path; temporary += L".partial";
            if (cancelled || !LocalDestination(path.parent_path())) throw std::runtime_error("Export cancelled");
            const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Export unavailable");
            temporaryCreated = true;
            DWORD count = 0;
            const bool written = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr)
                && count == bytes.size() && FlushFileBuffers(file);
            CloseHandle(file);
            // No overwrite and no replacement of any user-selected existing file.
            success = written && !cancelled && LocalDestination(path.parent_path())
                && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH);
        }
        catch (...) {}
        if (!success && temporaryCreated) DeleteFileW(temporary.c_str());
        std::lock_guard lock(mutex);
        status = success ? "completed" : cancelled ? "cancelled" : "failed";
    }
};

DiagnosticSupportBundle::~DiagnosticSupportBundle() { if (job_) job_->cancelled = true; }
std::string DiagnosticSupportBundle::Begin(const std::filesystem::path& parent, const RuntimeDiagnosticsContext& context)
{
    if (job_)
    {
        std::lock_guard lock(job_->mutex);
        if (job_->status == "running") throw std::runtime_error("支持包正在导出，请等待本次完成。");
    }
    if (!LocalDestination(parent)) throw std::invalid_argument("请选择本机可写的普通文件夹，不支持网络位置或目录链接。");
    try
    {
        auto payload = Capture(context);
        auto job = std::make_shared<Job>();
        job->id = NewId();
        job->path = parent / (L"AI-Friends-Support-" + MemoryJson::Utf8ToWide(job->id) + L".zip");
        job->eventHistoryIncomplete = payload.incomplete;
        std::thread([job, entries = std::move(payload.entries)]() mutable { job->Write(std::move(entries)); }).detach();
        job_ = std::move(job);
        return Status(job_->id);
    }
    catch (...) { throw std::runtime_error("支持包暂时无法导出，请选择其他本机位置后重试。"); }
}
std::string DiagnosticSupportBundle::Status(std::string_view jobId) const
{
    if (!job_ || job_->id != jobId) throw std::invalid_argument("未找到本次导出，请重新发起导出。");
    std::lock_guard lock(job_->mutex);
    std::string result = "{\"jobId\":"; MemoryJson::AppendEscapedString(result, job_->id);
    String(result, "status", job_->status);
    Boolean(result, "eventHistoryIncomplete", job_->eventHistoryIncomplete);
    result += ",\"path\":";
    MemoryJson::AppendEscapedString(result, job_->status == "completed" ? job_->path.wstring() : std::wstring{});
    result += '}';
    return result;
}
