#include "controlcenter/ControlCenterManagement.h"

#include "chat/DeepSeekBalanceClient.h"
#include "chat/DialogueCredentialStore.h"
#include "usage/OnlineApiUsageService.h"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <iomanip>
#include <initializer_list>
#include <limits>
#include <locale>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <utility>

namespace
{
struct CredentialDraft final
{
    std::wstring key;
    std::optional<std::wstring> previousKey;
    ~CredentialDraft()
    {
        if (!key.empty()) SecureZeroMemory(key.data(), key.size() * sizeof(wchar_t));
        if (previousKey && !previousKey->empty())
            SecureZeroMemory(previousKey->data(), previousKey->size() * sizeof(wchar_t));
    }
};

class JsonObject final
{
public:
    void String(std::string_view name, std::string_view value)
    {
        Member(name);
        MemoryJson::AppendEscapedString(value_, value);
    }
    void String(std::string_view name, std::wstring_view value)
    {
        Member(name);
        MemoryJson::AppendEscapedString(value_, value);
    }
    void Boolean(std::string_view name, bool value)
    {
        Raw(name, value ? "true" : "false");
    }
    template<typename Number> void Integer(std::string_view name, Number value)
    {
        Raw(name, std::to_string(value));
    }
    void Raw(std::string_view name, std::string_view value)
    {
        Member(name);
        value_.append(value);
    }
    [[nodiscard]] std::string Finish() const { return value_ + '}'; }

private:
    void Member(std::string_view name)
    {
        if (value_.size() > 1) value_ += ',';
        MemoryJson::AppendEscapedString(value_, name);
        value_ += ':';
    }
    std::string value_ = "{";
};

std::string StringParameter(const MemoryJson::Value& parameters,
    std::string_view name, std::string fallback = {})
{
    const auto* value = parameters.FindMember(name);
    if (!value) return fallback;
    if (value->type != MemoryJson::ValueType::String)
        throw std::invalid_argument("Expected a string parameter.");
    return value->stringValue;
}

bool BooleanParameter(const MemoryJson::Value& parameters,
    std::string_view name, bool fallback = false)
{
    const auto* value = parameters.FindMember(name);
    if (!value) return fallback;
    if (value->type != MemoryJson::ValueType::Boolean)
        throw std::invalid_argument("Expected a boolean parameter.");
    return value->booleanValue;
}

void ValidateParameters(const MemoryJson::Value& parameters,
    std::initializer_list<std::string_view> allowed)
{
    if (parameters.type != MemoryJson::ValueType::Object)
        throw std::invalid_argument("操作参数必须是对象。");
    for (const auto& name : parameters.memberNames)
        if (std::find(allowed.begin(), allowed.end(), name) == allowed.end())
            throw std::invalid_argument("包含不支持的操作参数，请重新打开页面。");
}

std::size_t IntegerParameter(const MemoryJson::Value& parameters,
    std::string_view name, std::size_t fallback, std::size_t maximum)
{
    const auto* value = parameters.FindMember(name);
    if (!value) return fallback;
    if (value->type != MemoryJson::ValueType::Integer || value->integerValue < 0)
        throw std::invalid_argument("Expected a non-negative integer parameter.");
    return std::min(static_cast<std::size_t>(value->integerValue), maximum);
}

template<typename Enum, std::size_t Size>
Enum EnumParameter(const MemoryJson::Value& parameters, std::string_view name,
    Enum fallback, const std::array<std::pair<std::string_view, Enum>, Size>& values)
{
    if (!parameters.FindMember(name)) return fallback;
    const std::string text = StringParameter(parameters, name);
    for (const auto& [id, value] : values)
        if (text == id) return value;
    throw std::invalid_argument("Unsupported settings option.");
}

std::string SerializeSettings(const AIFriendsRuntimeConfig& config, bool canSave)
{
    const ConsumerSettings settings = ConsumerSettingsMapper::Read(config);
    JsonObject result;
    result.String("aiMode", settings.aiMode == ConsumerAiMode::Byok ? "byok" : "local");
    result.String("voiceMode", settings.voiceMode == ConsumerVoiceMode::Off ? "off"
        : settings.voiceMode == ConsumerVoiceMode::Default ? "default" : "custom");
    result.String("proactiveLevel", settings.proactiveLevel == ConsumerProactiveLevel::Quiet
        ? "quiet" : settings.proactiveLevel == ConsumerProactiveLevel::Normal ? "normal"
        : settings.proactiveLevel == ConsumerProactiveLevel::Active ? "active" : "custom");
    result.String("displayMode", settings.displayMode == ConsumerDisplayMode::Desktop
        ? "desktop" : "floating");
    result.Boolean("startupEnabled", settings.startupMode == ConsumerStartupMode::Enabled);
    result.Boolean("floatingAlwaysOnTop", settings.floatingAlwaysOnTop);
    result.Boolean("hasKey", DialogueCredentialStore::HasDeepSeekApiKey());
    result.Boolean("canSave", canSave);
    return result.Finish();
}

ConsumerSettings ParseSettings(const MemoryJson::Value& parameters,
    const AIFriendsRuntimeConfig& config)
{
    ConsumerSettings settings = ConsumerSettingsMapper::Read(config);
    settings.aiMode = EnumParameter(parameters, "aiMode", settings.aiMode,
        std::array<std::pair<std::string_view, ConsumerAiMode>, 2>{{
            {"local", ConsumerAiMode::Local}, {"byok", ConsumerAiMode::Byok}}});
    settings.voiceMode = EnumParameter(parameters, "voiceMode", settings.voiceMode,
        std::array<std::pair<std::string_view, ConsumerVoiceMode>, 3>{{
            {"off", ConsumerVoiceMode::Off}, {"default", ConsumerVoiceMode::Default},
            {"custom", ConsumerVoiceMode::Custom}}});
    settings.proactiveLevel = EnumParameter(parameters, "proactiveLevel", settings.proactiveLevel,
        std::array<std::pair<std::string_view, ConsumerProactiveLevel>, 4>{{
            {"quiet", ConsumerProactiveLevel::Quiet}, {"normal", ConsumerProactiveLevel::Normal},
            {"active", ConsumerProactiveLevel::Active}, {"custom", ConsumerProactiveLevel::Custom}}});
    settings.displayMode = EnumParameter(parameters, "displayMode", settings.displayMode,
        std::array<std::pair<std::string_view, ConsumerDisplayMode>, 2>{{
            {"floating", ConsumerDisplayMode::Floating}, {"desktop", ConsumerDisplayMode::Desktop}}});
    settings.startupMode = BooleanParameter(parameters, "startupEnabled",
        settings.startupMode == ConsumerStartupMode::Enabled)
        ? ConsumerStartupMode::Enabled : ConsumerStartupMode::Disabled;
    settings.floatingAlwaysOnTop = BooleanParameter(parameters, "floatingAlwaysOnTop",
        settings.floatingAlwaysOnTop);
    return settings;
}

std::string SerializeReport(const UserDataOperationReport& report,
    const std::filesystem::path& directory = {}, bool hostWillExit = false)
{
    JsonObject result;
    result.Boolean("success", report.Succeeded());
    result.Integer("completedFileCount", report.completedFileCount);
    result.Integer("skippedFileCount", report.skippedFileCount);
    result.Integer("failedFileCount", report.failedFileCount);
    result.String("directory", directory.wstring());
    result.Boolean("hostWillExit", hostWillExit);
    return result.Finish();
}

std::string SerializeData(const AIFriendsAppDataLayout& layout, bool busy)
{
    JsonObject result;
    result.String("rootDirectory", layout.rootDirectory.wstring());
    result.Boolean("busy", busy);
    const std::array files{
        std::pair{L"运行设置", layout.runtimeConfigPath},
        std::pair{L"最近对话", layout.conversationHistoryPath},
        std::pair{L"长期记忆", layout.longTermMemoryPath},
        std::pair{L"提醒", layout.remindersPath},
        std::pair{L"备忘录", layout.memosPath},
        std::pair{L"待办", layout.todosPath},
        std::pair{L"主动陪伴状态", layout.proactiveStatePath},
        std::pair{L"API 用量", layout.onlineApiUsagePath}};
    std::string entries = "[";
    for (const auto& [name, path] : files)
    {
        std::error_code error;
        const bool exists = std::filesystem::is_regular_file(path, error);
        const auto bytes = exists ? std::filesystem::file_size(path, error) : 0;
        JsonObject entry;
        entry.String("name", std::wstring_view(name));
        entry.String("path", path.wstring());
        entry.Boolean("exists", exists);
        entry.Integer("sizeBytes", error ? 0 : bytes);
        if (entries.size() > 1) entries += ',';
        entries += entry.Finish();
    }
    result.Raw("files", entries + ']');
    return result.Finish();
}

std::filesystem::path UniqueExportDirectory(const std::filesystem::path& parent)
{
    if (!parent.is_absolute() || !std::filesystem::is_directory(parent))
        throw std::invalid_argument("请选择一个存在的导出文件夹。");
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t name[80]{};
    swprintf_s(name, L"AI Friends Data %04u-%02u-%02u %02u%02u%02u",
        time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);
    std::filesystem::path candidate = parent / name;
    for (unsigned int suffix = 2; std::filesystem::exists(candidate); ++suffix)
        candidate = parent / (std::wstring(name) + L" (" + std::to_wstring(suffix) + L")");
    return candidate;
}

std::string Decimal(double value)
{
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(15) << value;
    return text.str();
}

std::string SerializeSummary(const OnlineApiUsageSummary& summary)
{
    JsonObject result;
    result.Integer("callCount", summary.callCount);
    result.Integer("successCount", summary.successCount);
    result.Integer("failureCount", summary.failureCount);
    result.Integer("promptTokens", summary.promptTokens);
    result.Integer("promptCacheHitTokens", summary.promptCacheHitTokens);
    result.Integer("promptCacheMissTokens", summary.promptCacheMissTokens);
    result.Integer("completionTokens", summary.completionTokens);
    result.Integer("totalTokens", summary.totalTokens);
    result.Integer("totalLatencyMilliseconds", summary.totalLatencyMilliseconds);
    result.String("estimatedCostUsd", Decimal(summary.estimatedCostUsd));
    result.Boolean("hasUnavailableEstimate", summary.hasUnavailableEstimate);
    return result.Finish();
}

std::string SerializeRecord(const OnlineApiUsageRecord& record)
{
    JsonObject result;
    result.Integer("timestampFileTimeUtc", record.timestampFileTimeUtc);
    result.String("provider", "deepseek");
    // Bound descriptive text in the DTO; the native persisted record remains intact.
    result.String("model", std::wstring_view(record.model).substr(0, 128));
    result.String("source", GetOnlineApiUsageSourceId(record.source));
    result.Boolean("success", record.success);
    result.Integer("httpStatus", record.httpStatus);
    result.Integer("latencyMilliseconds", record.latencyMilliseconds);
    result.Integer("promptTokens", record.promptTokens);
    result.Integer("promptCacheHitTokens", record.promptCacheHitTokens);
    result.Integer("promptCacheMissTokens", record.promptCacheMissTokens);
    result.Boolean("promptCacheDetailsAvailable", record.promptCacheDetailsAvailable);
    result.Integer("completionTokens", record.completionTokens);
    result.Integer("totalTokens", record.totalTokens);
    result.Boolean("hasEstimate", record.hasEstimate);
    result.String("estimatedCostUsd", Decimal(record.estimatedCostUsd));
    result.String("pricingProfileId", std::string_view(record.pricingProfileId).substr(0, 128));
    result.String("errorCategory", std::string_view(record.errorCategory).substr(0, 128));
    return result.Finish();
}

const char* BalanceStatus(const DeepSeekBalanceResult& result) noexcept
{
    switch (result.status)
    {
    case DeepSeekBalanceQueryStatus::Success: return "success";
    case DeepSeekBalanceQueryStatus::MissingCredential: return "missingCredential";
    case DeepSeekBalanceQueryStatus::HttpError: return "httpError";
    case DeepSeekBalanceQueryStatus::InvalidResponse: return "invalidResponse";
    case DeepSeekBalanceQueryStatus::NetworkError: return "networkError";
    }
    return "networkError";
}
}

struct ControlCenterManagement::BalanceState final
{
    std::mutex mutex;
    std::optional<DeepSeekBalanceResult> result;
    bool inFlight = false;
    bool active = true;
};

ControlCenterManagement::ControlCenterManagement()
    : balanceState_(std::make_shared<BalanceState>())
{
}

ControlCenterManagement::~ControlCenterManagement()
{
    std::lock_guard lock(balanceState_->mutex);
    balanceState_->active = false;
}

std::string ControlCenterManagement::Handle(std::string_view method,
    const MemoryJson::Value& parameters, const AIFriendsRuntimeConfig& config,
    const AIFriendsAppDataLayout& layout, bool canSave, bool busy,
    const ControlCenterManagementCallbacks& callbacks)
{
    if (method == "settings.get") return SerializeSettings(config, canSave);
    if (method == "settings.save")
    {
        ValidateParameters(parameters, {"aiMode", "voiceMode", "proactiveLevel", "displayMode",
            "startupEnabled", "floatingAlwaysOnTop", "apiKey", "clearApiKey"});
        if (!canSave) throw std::runtime_error("当前设置受到恢复保护，暂时无法保存。");
        const ConsumerSettings settings = ParseSettings(parameters, config);
        const bool clearKey = BooleanParameter(parameters, "clearApiKey");
        CredentialDraft credential;
        if (const auto* value = parameters.FindMember("apiKey"))
        {
            if (value->type != MemoryJson::ValueType::String)
                throw std::invalid_argument("API key must be a string.");
            credential.key = MemoryJson::Utf8ToWide(value->stringValue);
        }
        const bool changeKey = clearKey || !credential.key.empty();
        if (clearKey && !credential.key.empty())
            throw std::invalid_argument("清除密钥时不能同时填写新密钥。");
        if (changeKey) credential.previousKey = DialogueCredentialStore::ReadDeepSeekApiKey();
        const bool credentialSaved = !changeKey || (clearKey
            ? DialogueCredentialStore::DeleteDeepSeekApiKey()
            : DialogueCredentialStore::WriteDeepSeekApiKey(credential.key));
        if (!credentialSaved)
        {
            throw std::runtime_error("Windows 凭据管理器未能保存密钥。");
        }
        const bool saved = callbacks.saveSettings(settings);
        if (!saved && changeKey)
        {
            if (credential.previousKey)
                static_cast<void>(DialogueCredentialStore::WriteDeepSeekApiKey(*credential.previousKey));
            else static_cast<void>(DialogueCredentialStore::DeleteDeepSeekApiKey());
        }
        if (!saved) throw std::runtime_error("设置保存失败，请检查本机存储或 Windows 启动项权限。");
        return SerializeSettings(config, canSave);
    }
    if (method == "data.get") return SerializeData(layout, busy);
    if (method == "data.open-folder")
    {
        if (!callbacks.openDataFolder()) throw std::runtime_error("暂时无法打开用户数据文件夹。");
        return "{\"success\":true}";
    }
    if (method == "data.export")
    {
        ValidateParameters(parameters, {"parentDirectory"});
        const auto directory = UniqueExportDirectory(MemoryJson::Utf8ToWide(
            StringParameter(parameters, "parentDirectory")));
        return SerializeReport(callbacks.exportData(directory), directory);
    }
    if (method == "data.clear" || method == "data.reset")
    {
        if (method == "data.clear") ValidateParameters(parameters, {"target", "confirmed"});
        else ValidateParameters(parameters, {"confirmed"});
        if (!BooleanParameter(parameters, "confirmed"))
            throw std::invalid_argument("请先确认数据操作。");
        if (method == "data.clear")
        {
            const std::string target = StringParameter(parameters, "target");
            if (target != "conversation" && target != "memory")
                throw std::invalid_argument("不支持的数据清除目标。");
            const bool success = target == "conversation"
                ? callbacks.clearConversation() : callbacks.clearMemory();
            if (!success) throw std::runtime_error("数据未能清除，请等待当前消息处理完成后重试。");
            return "{\"success\":true}";
        }
        const auto report = callbacks.resetData();
        if (!report) throw std::runtime_error("正在处理消息，请等待当前操作完成后再重置。");
        // The IPC server closes the host only after delivering this result frame.
        return SerializeReport(*report, {}, true);
    }
    if (method == "usage.get" || method == "usage.balance-refresh")
    {
        ValidateParameters(parameters, {"offset", "limit"});
        // Reject malformed pagination before starting a network operation.
        static_cast<void>(IntegerParameter(parameters, "offset", 0,
            std::numeric_limits<std::size_t>::max()));
        static_cast<void>(IntegerParameter(parameters, "limit", 20, 20));
        if (method == "usage.balance-refresh") RefreshBalance();
        return SerializeUsage(config.dialogue, parameters);
    }
    throw std::invalid_argument("Unsupported management method.");
}

void ControlCenterManagement::RefreshBalance()
{
    const auto state = balanceState_;
    {
        std::lock_guard lock(state->mutex);
        if (state->inFlight) return;
        if (!DialogueCredentialStore::HasDeepSeekApiKey())
        {
            state->result = DeepSeekBalanceResult{};
            state->result->status = DeepSeekBalanceQueryStatus::MissingCredential;
            return;
        }
        state->inFlight = true;
    }
    try
    {
        std::thread([state]
        {
            auto result = DeepSeekBalanceClient::Query();
            std::lock_guard lock(state->mutex);
            if (!state->active) return;
            state->result = std::move(result);
            state->inFlight = false;
        }).detach();
    }
    catch (...)
    {
        std::lock_guard lock(state->mutex);
        state->inFlight = false;
        state->result = DeepSeekBalanceResult{};
    }
}

std::string ControlCenterManagement::SerializeUsage(
    const DialogueRuntimeConfig& dialogue, const MemoryJson::Value& parameters) const
{
    const OnlineApiUsageSnapshot snapshot = OnlineApiUsageService::Instance().CreateSnapshot();
    const std::size_t offset = IntegerParameter(parameters, "offset", 0, snapshot.recentCalls.size());
    const std::size_t limit = std::max<std::size_t>(1, IntegerParameter(parameters, "limit", 20, 20));
    JsonObject result;
    result.String("provider", dialogue.provider == ChatProvider::DeepSeek ? "deepseek" : "ollama");
    result.String("model", std::wstring_view(dialogue.provider == ChatProvider::DeepSeek
        ? dialogue.deepSeek.model : dialogue.ollama.model).substr(0, 256));
    result.Boolean("onlineEnabled", dialogue.provider == ChatProvider::DeepSeek);
    result.Raw("today", SerializeSummary(snapshot.today));
    result.Raw("currentMonth", SerializeSummary(snapshot.currentMonth));
    std::string sources = "[";
    for (const auto& source : snapshot.currentMonthBySource)
    {
        JsonObject entry;
        entry.String("source", GetOnlineApiUsageSourceId(source.source));
        entry.Integer("callCount", source.callCount);
        if (sources.size() > 1) sources += ',';
        sources += entry.Finish();
    }
    result.Raw("currentMonthBySource", sources + ']');
    std::string calls = "[";
    std::size_t end = offset;
    while (end < snapshot.recentCalls.size() && end - offset < limit)
    {
        const std::string record = SerializeRecord(snapshot.recentCalls[end]);
        if (calls.size() + record.size() > 40 * 1024) break;
        if (calls.size() > 1) calls += ',';
        calls += record;
        ++end;
    }
    result.Raw("recentCalls", calls + ']');
    result.Integer("offset", offset);
    result.Integer("limit", limit);
    result.Integer("nextOffset", end);
    result.Integer("totalRecentCalls", snapshot.recentCalls.size());
    result.Boolean("hasMore", end < snapshot.recentCalls.size());
    JsonObject balance;
    std::lock_guard lock(balanceState_->mutex);
    const auto& query = balanceState_->result;
    balance.String("state", balanceState_->inFlight ? "loading"
        : query ? BalanceStatus(*query) : "notRequested");
    balance.Boolean("isAvailable", query && query->isAvailable);
    balance.Integer("httpStatus", query ? query->httpStatus : 0);
    std::string currencies = "[";
    if (query)
    {
        for (const auto& item : query->balances)
        {
            if (item.currency != L"CNY" && item.currency != L"USD") continue;
            JsonObject entry;
            entry.String("currency", item.currency);
            entry.String("totalBalance", std::wstring_view(item.totalBalance).substr(0, 80));
            entry.String("grantedBalance", std::wstring_view(item.grantedBalance).substr(0, 80));
            entry.String("toppedUpBalance", std::wstring_view(item.toppedUpBalance).substr(0, 80));
            if (currencies.size() > 1) currencies += ',';
            currencies += entry.Finish();
            if (currencies.size() > 2048) break;
        }
    }
    balance.Raw("balances", currencies + ']');
    result.Raw("balance", balance.Finish());
    return result.Finish();
}
