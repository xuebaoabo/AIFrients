#include "productivity/LocalPlanService.h"

#include "memory/MemoryJson.h"
#include <objbase.h>
#include <algorithm>
#include <cwctype>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <utility>

namespace
{
constexpr std::size_t MaximumPlans = 64, MaximumSources = 16, MaximumSteps = 8;
constexpr std::uintmax_t MaximumBytes = 8 * 1024 * 1024;
constexpr auto MaximumNumber = static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)());
struct Failure { bool conflict = false; bool corrupt = false; };
struct Busy final { bool& value; explicit Busy(bool& flag) : value(flag) { value = true; } ~Busy() { value = false; } };

bool Text(std::wstring_view value, std::size_t limit, bool required = false)
{
    if (value.size() > limit) return false;
    bool content = false;
    for (wchar_t ch : value)
    {
        if (ch == 0 || (ch < L' ' && ch != L'\n' && ch != L'\r' && ch != L'\t')) return false;
        if (!std::iswspace(ch)) content = true;
    }
    try { static_cast<void>(MemoryJson::WideToUtf8(value)); } catch (...) { return false; }
    return !required || content;
}

bool Guid(std::wstring_view value)
{
    if (value.size() != 38) return false;
    const std::wstring copy(value);
    GUID guid{}; wchar_t canonical[40]{};
    return SUCCEEDED(CLSIDFromString(copy.c_str(), &guid)) && StringFromGUID2(guid, canonical, 40)
        && value == canonical;
}

std::wstring NewId()
{
    GUID guid{}; wchar_t value[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, value, 40)) throw Failure{};
    return value;
}

bool Source(const ProjectSourceReference& source)
{
    const auto kind = static_cast<int>(source.key.kind);
    return kind >= 0 && kind <= 2 && Text(source.key.id, 128, true)
        && source.createdAt > 0 && source.createdAt <= MaximumNumber && Text(source.versionToken, 256, true);
}

bool Sources(const std::vector<ProjectSourceReference>& sources)
{
    if (sources.size() > MaximumSources) return false;
    for (std::size_t i = 0; i < sources.size(); ++i)
    {
        if (!Source(sources[i])) return false;
        for (std::size_t j = 0; j < i; ++j) if (sources[i].key == sources[j].key) return false;
    }
    return true;
}

std::vector<ProductivityKind> Actions(LocalPlanTemplate type)
{
    switch (type)
    {
    case LocalPlanTemplate::Meeting: return {ProductivityKind::Todo, ProductivityKind::Todo, ProductivityKind::Todo, ProductivityKind::Memo};
    case LocalPlanTemplate::Decision: return {ProductivityKind::Todo, ProductivityKind::Memo};
    case LocalPlanTemplate::Review: return {ProductivityKind::Memo, ProductivityKind::Todo};
    }
    return {};
}

bool Valid(const LocalPlanRecord& plan)
{
    const auto actions = Actions(plan.templateId);
    const auto state = static_cast<int>(plan.status);
    if (!Guid(plan.id) || plan.revision == 0 || plan.revision > MaximumNumber
        || !Text(plan.userGoal, MaximumLocalPlanGoalCharacters, true) || !Text(plan.projectId, 128, true)
        || plan.projectRevision == 0 || plan.projectRevision > MaximumNumber
        || !Text(plan.projectGoal, 4096) || !Sources(plan.sources) || actions.empty()
        || plan.steps.size() != actions.size() || plan.steps.size() > MaximumSteps
        || !Text(plan.approvalToken, 256) || state < 0 || state > 6
        || (plan.status == LocalPlanStatus::Confirmed && plan.approvalToken.empty())) return false;
    for (std::size_t i = 0; i < plan.steps.size(); ++i)
    {
        const auto& step = plan.steps[i]; const auto status = static_cast<int>(step.status);
        if (!Guid(step.id) || !Guid(step.operationId) || !Guid(step.resultId) || step.action != actions[i]
            || !Text(step.text, MaximumLocalPlanStepCharacters, true) || status < 0 || status > 5
            || !Text(step.receiptApprovalToken, 256) || !Sources(step.receiptSources)
            || !Text(step.receiptGoal, MaximumLocalPlanGoalCharacters) || !Text(step.message, 1024)
            || (step.result && (!Source(*step.result) || step.result->key != ProductivityKey{step.action, step.resultId}))
            || (step.status == LocalPlanStepStatus::Succeeded && (!step.result || step.receiptApprovalToken.empty()
                || !Text(step.receiptGoal, MaximumLocalPlanGoalCharacters, true)))
            || ((step.status == LocalPlanStepStatus::Pending || step.status == LocalPlanStepStatus::Failed
                || step.status == LocalPlanStepStatus::Skipped) && step.result)
            || ((step.status == LocalPlanStepStatus::Executing || step.status == LocalPlanStepStatus::Succeeded)
                && !step.selected) || (step.status == LocalPlanStepStatus::Skipped && step.selected)) return false;
        for (std::size_t j = 0; j < i; ++j)
            if (step.id == plan.steps[j].id || step.operationId == plan.steps[j].operationId
                || step.resultId == plan.steps[j].resultId) return false;
    }
    if (plan.status == LocalPlanStatus::Completed && std::any_of(plan.steps.begin(), plan.steps.end(), [](const auto& step)
        { return step.selected && step.status != LocalPlanStepStatus::Succeeded; })) return false;
    if ((plan.status == LocalPlanStatus::Completed || plan.status == LocalPlanStatus::Confirmed)
        && std::none_of(plan.steps.begin(), plan.steps.end(), [](const auto& step) { return step.selected; })) return false;
    return true;
}

bool ValidAll(const std::vector<LocalPlanRecord>& plans)
{
    if (plans.size() > MaximumPlans) return false;
    std::set<std::wstring> ids, operations, results;
    for (const auto& plan : plans)
    {
        if (!Valid(plan) || !ids.insert(plan.id).second) return false;
        for (const auto& step : plan.steps)
            if (!operations.insert(step.operationId).second || !results.insert(step.resultId).second) return false;
    }
    return true;
}

void String(std::string& json, const char* key, std::wstring_view value)
{ json += '"'; json += key; json += "\":"; MemoryJson::AppendEscapedString(json, value); }

void AppendSource(std::string& json, const ProjectSourceReference& source)
{
    json += "{\"kind\":" + std::to_string(static_cast<int>(source.key.kind)) + ',';
    String(json, "id", source.key.id);
    json += ",\"createdAt\":" + std::to_string(source.createdAt) + ',';
    String(json, "versionToken", source.versionToken); json += '}';
}

void AppendSources(std::string& json, const std::vector<ProjectSourceReference>& sources)
{
    json += '[';
    bool first = true;
    for (const auto& source : sources) { if (!first) json += ','; first = false; AppendSource(json, source); }
    json += ']';
}

std::string Intent(const LocalPlanRecord& plan)
{
    std::string json = "{"; String(json, "id", plan.id);
    json += ",\"templateId\":" + std::to_string(static_cast<int>(plan.templateId)) + ',';
    String(json, "userGoal", plan.userGoal); json += ','; String(json, "projectId", plan.projectId);
    json += ",\"projectRevision\":" + std::to_string(plan.projectRevision) + ',';
    String(json, "projectGoal", plan.projectGoal); json += ",\"sources\":"; AppendSources(json, plan.sources);
    json += ",\"steps\":[";
    for (const auto& step : plan.steps)
    {
        if (json.back() != '[') json += ',';
        json += '{'; String(json, "id", step.id);
        json += step.selected ? ",\"selected\":true" : ",\"selected\":false";
        json += ",\"action\":" + std::to_string(static_cast<int>(step.action)) + ',';
        String(json, "text", step.text); json += ','; String(json, "operationId", step.operationId);
        json += ','; String(json, "resultId", step.resultId); json += '}';
    }
    return json + "]}";
}

std::wstring Token(const LocalPlanRecord& plan)
{
    return ComputeProjectSpaceSourceVersion(L"xiaomian-local-plan-intent-v1", L"",
        MemoryJson::Utf8ToWide(Intent(plan)), false);
}

std::string Serialize(const std::vector<LocalPlanRecord>& plans)
{
    if (!ValidAll(plans)) throw Failure{false, true};
    std::string json = "{\"version\":1,\"plans\":[";
    for (const auto& plan : plans)
    {
        if (json.back() != '[') json += ',';
        json += Intent(plan);
        // The intent is embedded directly with the runtime fields appended.
        json.pop_back(); json += ",\"revision\":" + std::to_string(plan.revision) + ',';
        String(json, "approvalToken", plan.approvalToken);
        json += ",\"status\":" + std::to_string(static_cast<int>(plan.status)) + ",\"receipts\":[";
        for (const auto& step : plan.steps)
        {
            if (json.back() != '[') json += ',';
            json += "{\"status\":" + std::to_string(static_cast<int>(step.status)) + ",\"result\":";
            if (step.result) AppendSource(json, *step.result); else json += "null";
            json += ','; String(json, "receiptApprovalToken", step.receiptApprovalToken);
            json += ",\"receiptSources\":"; AppendSources(json, step.receiptSources); json += ',';
            String(json, "receiptGoal", step.receiptGoal); json += ','; String(json, "message", step.message); json += '}';
        }
        json += "]}";
    }
    json += "]}\n";
    if (json.size() > MaximumBytes) throw Failure{false, true};
    return json;
}

std::int64_t Integer(const MemoryJson::Value& value, const char* key, std::int64_t minimum, std::int64_t maximum)
{
    const auto* field = value.FindMember(key);
    if (!field || field->type != MemoryJson::ValueType::Integer
        || field->integerValue < minimum || field->integerValue > maximum) throw Failure{false, true};
    return field->integerValue;
}

std::wstring Wide(const MemoryJson::Value& value, const char* key, std::size_t maximum)
{
    const auto* field = value.FindMember(key);
    if (!field || field->type != MemoryJson::ValueType::String || field->stringValue.size() > maximum * 4)
        throw Failure{false, true};
    auto text = MemoryJson::Utf8ToWide(field->stringValue);
    if (!Text(text, maximum)) throw Failure{false, true};
    return text;
}

ProjectSourceReference ParseSource(const MemoryJson::Value& value)
{
    if (!value.HasExactlyMembers({"kind", "id", "createdAt", "versionToken"})) throw Failure{false, true};
    return {{static_cast<ProductivityKind>(Integer(value, "kind", 0, 2)), Wide(value, "id", 128)},
        static_cast<std::uint64_t>(Integer(value, "createdAt", 1, static_cast<std::int64_t>(MaximumNumber))),
        Wide(value, "versionToken", 256)};
}

const std::vector<MemoryJson::Value>& Array(const MemoryJson::Value& value, const char* key, std::size_t limit)
{
    const auto* field = value.FindMember(key);
    if (!field || field->type != MemoryJson::ValueType::Array || field->values.size() > limit) throw Failure{false, true};
    return field->values;
}

std::vector<ProjectSourceReference> ParseSources(const MemoryJson::Value& value, const char* key)
{
    std::vector<ProjectSourceReference> sources;
    for (const auto& source : Array(value, key, MaximumSources)) sources.push_back(ParseSource(source));
    return sources;
}

std::vector<LocalPlanRecord> Parse(std::string_view json)
{
    try
    {
        const auto root = MemoryJson::Parse(json);
        if (!root.HasExactlyMembers({"version", "plans"}) || Integer(root, "version", 1, 1) != 1) throw Failure{false, true};
        std::vector<LocalPlanRecord> plans;
        for (const auto& value : Array(root, "plans", MaximumPlans))
        {
            if (!value.HasExactlyMembers({"id", "templateId", "userGoal", "projectId", "projectRevision",
                "projectGoal", "sources", "steps", "revision", "approvalToken", "status", "receipts"})) throw Failure{false, true};
            LocalPlanRecord plan;
            plan.id = Wide(value, "id", 128); plan.revision = static_cast<std::uint64_t>(Integer(value, "revision", 1, static_cast<std::int64_t>(MaximumNumber)));
            plan.templateId = static_cast<LocalPlanTemplate>(Integer(value, "templateId", 0, 2));
            plan.userGoal = Wide(value, "userGoal", MaximumLocalPlanGoalCharacters); plan.projectId = Wide(value, "projectId", 128);
            plan.projectRevision = static_cast<std::uint64_t>(Integer(value, "projectRevision", 1, static_cast<std::int64_t>(MaximumNumber)));
            plan.projectGoal = Wide(value, "projectGoal", 4096); plan.sources = ParseSources(value, "sources");
            plan.approvalToken = Wide(value, "approvalToken", 256); plan.status = static_cast<LocalPlanStatus>(Integer(value, "status", 0, 6));
            const auto& steps = Array(value, "steps", MaximumSteps); const auto& receipts = Array(value, "receipts", MaximumSteps);
            if (steps.size() != receipts.size()) throw Failure{false, true};
            for (std::size_t i = 0; i < steps.size(); ++i)
            {
                const auto& step = steps[i]; const auto& receipt = receipts[i];
                if (!step.HasExactlyMembers({"id", "selected", "action", "text", "operationId", "resultId"})
                    || !receipt.HasExactlyMembers({"status", "result", "receiptApprovalToken", "receiptSources", "receiptGoal", "message"}))
                    throw Failure{false, true};
                const auto* selected = step.FindMember("selected"); const auto* result = receipt.FindMember("result");
                if (!selected || selected->type != MemoryJson::ValueType::Boolean || !result) throw Failure{false, true};
                LocalPlanStep entry;
                entry.id = Wide(step, "id", 128); entry.selected = selected->booleanValue;
                entry.action = static_cast<ProductivityKind>(Integer(step, "action", 0, 1));
                entry.text = Wide(step, "text", MaximumLocalPlanStepCharacters); entry.operationId = Wide(step, "operationId", 128);
                entry.resultId = Wide(step, "resultId", 128); entry.status = static_cast<LocalPlanStepStatus>(Integer(receipt, "status", 0, 5));
                if (result->type != MemoryJson::ValueType::Null) entry.result = ParseSource(*result);
                entry.receiptApprovalToken = Wide(receipt, "receiptApprovalToken", 256);
                entry.receiptSources = ParseSources(receipt, "receiptSources"); entry.receiptGoal = Wide(receipt, "receiptGoal", MaximumLocalPlanGoalCharacters);
                entry.message = Wide(receipt, "message", 1024); plan.steps.push_back(std::move(entry));
            }
            plans.push_back(std::move(plan));
        }
        if (!ValidAll(plans)) throw Failure{false, true};
        for (const auto& plan : plans)
            if (!plan.approvalToken.empty() && plan.approvalToken != Token(plan)) throw Failure{false, true};
        return plans;
    }
    catch (...) { throw Failure{false, true}; }
}

std::string Read(const std::filesystem::path& path, bool& exists)
{
    if (path.empty()) throw Failure{};
    std::error_code error; exists = std::filesystem::exists(path, error);
    if (error) throw Failure{};
    if (!exists) return {};
    const auto size = std::filesystem::file_size(path, error);
    if (error) throw Failure{};
    if (size > MaximumBytes) throw Failure{false, true};
    std::ifstream input(path, std::ios::binary);
    if (!input) throw Failure{};
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (input.gcount() != static_cast<std::streamsize>(bytes.size()) || input.peek() != std::char_traits<char>::eof() || input.bad()) throw Failure{};
    return bytes;
}

std::optional<ProjectSourceReference> Receipt(const LocalPlanStep& step, const ProductivityCreateResult& reply)
{
    ProjectSourceReference ref{reply.key, reply.createdAtFileTime, reply.versionToken};
    if (!reply.IsSuccess() || ref.key != ProductivityKey{step.action, step.resultId} || !Source(ref)) return std::nullopt;
    return ref;
}

bool Unresolved(const LocalPlanRecord& plan)
{
    return std::any_of(plan.steps.begin(), plan.steps.end(), [](const auto& step)
    { return step.status == LocalPlanStepStatus::Unknown || step.status == LocalPlanStepStatus::Executing; });
}

bool Finished(const LocalPlanRecord& plan)
{
    return std::none_of(plan.steps.begin(), plan.steps.end(), [](const auto& step)
    { return step.selected && step.status != LocalPlanStepStatus::Succeeded; });
}
}

void LocalPlanService::SetError(std::wstring_view text) noexcept
{ try { error_ = text; } catch (...) {} }

void LocalPlanService::Initialize(const std::filesystem::path& path) noexcept
{
    if (initialized_ || stopped_) return;
    initialized_ = true;
    try { path_ = path; } catch (...) { SetError(L"计划路径无法保存。"); return; }
    static_cast<void>(Reload());
}

const LocalPlanRecord* LocalPlanService::Find(std::wstring_view id) const noexcept
{
    const auto found = std::find_if(plans_.begin(), plans_.end(), [id](const auto& plan) { return plan.id == id; });
    return found == plans_.end() ? nullptr : &*found;
}

bool LocalPlanService::Reload() noexcept
{
    if (!initialized_ || stopped_ || busy_) { SetError(L"计划服务当前不能重新读取。"); return false; }
    Busy busy(busy_); armed_.clear();
    try
    {
        bool exists = false; auto bytes = Read(path_, exists); auto plans = exists ? Parse(bytes) : std::vector<LocalPlanRecord>{};
        for (auto& plan : plans)
        {
            bool unknown = false;
            for (auto& step : plan.steps) if (step.status == LocalPlanStepStatus::Executing)
            { step.status = LocalPlanStepStatus::Unknown; step.message = L"执行曾被中断；请先核对真实回执。"; unknown = true; }
            if (plan.status != LocalPlanStatus::Cancelled && (unknown || plan.status == LocalPlanStatus::Confirmed))
                plan.status = LocalPlanStatus::Paused;
        }
        plans_.swap(plans); baseline_.swap(bytes); baselineExists_ = exists; writable_ = true; SetError(L""); return true;
    }
    catch (const Failure& failure) { SetError(failure.corrupt ? L"计划存档损坏或版本不支持；原文件保留，禁止执行。" : L"计划存档无法读取；禁止执行。"); }
    catch (...) { SetError(L"计划存档读取失败；禁止执行。"); }
    writable_ = false; return false;
}

std::optional<LocalPlanContext> LocalPlanService::ReadContext(std::wstring_view projectId) noexcept
{
    const auto revoke = [&]() noexcept
    { for (const auto& plan : plans_) if (plan.projectId == projectId) armed_.erase(plan.id); };
    try
    {
        if (!onReadContext) { revoke(); SetError(L"项目资料读取接口不可用；请重新确认。"); return std::nullopt; }
        auto context = onReadContext(projectId);
        if (!context || context->project.id != projectId || context->project.revision == 0
            || context->project.status == ProjectStatus::Archived) { revoke(); SetError(L"项目已移除或归档，请重新选择并确认。"); return std::nullopt; }
        std::erase_if(context->sources, [&](const auto& source)
        { return !Source(source.reference) || std::find(context->project.sources.begin(), context->project.sources.end(), source.reference) == context->project.sources.end(); });
        for (const auto& plan : plans_) if (plan.projectId == projectId && armed_.contains(plan.id))
        {
            const bool changed = plan.projectRevision != context->project.revision || plan.projectGoal != context->project.goal
                || std::any_of(plan.sources.begin(), plan.sources.end(), [&](const auto& selected)
                { return std::none_of(context->sources.begin(), context->sources.end(), [&](const auto& live) { return live.reference == selected; }); });
            if (changed) { armed_.erase(plan.id); SetError(L"已观察到资料或项目变化，旧确认失效；请重新确认。"); }
        }
        return context;
    }
    catch (...) { revoke(); SetError(L"当前项目或原资料无法读取；旧确认已失效，请重新确认。"); return std::nullopt; }
}

bool LocalPlanService::InputsCurrent(const LocalPlanRecord& plan) noexcept
{
    failedReceipt_ = -1;
    const auto context = ReadContext(plan.projectId);
    if (!context) return false;
    if (context->project.revision != plan.projectRevision || context->project.goal != plan.projectGoal)
    { SetError(L"项目目标或关联已经改变，请重新绑定当前输入并确认。"); return false; }
    for (const auto& source : plan.sources)
        if (std::none_of(context->sources.begin(), context->sources.end(), [&](const auto& live) { return live.reference == source; }))
        { SetError(L"选中的原资料已修改、移除或失效；旧确认已失效。"); return false; }
    return true;
}

bool LocalPlanService::ReceiptsCurrent(const LocalPlanRecord& plan) noexcept
{
    failedReceipt_ = -1;
    try
    {
        for (std::size_t i = 0; i < plan.steps.size(); ++i)
        {
            const auto& step = plan.steps[i];
            if (step.status != LocalPlanStepStatus::Succeeded) continue;
            failedReceipt_ = static_cast<int>(i);
            if (!onQueryCreate) { armed_.erase(plan.id); SetError(L"无法核对已完成步骤的真实回执。"); return false; }
            const auto current = Receipt(step, onQueryCreate(step.action, step.operationId, step.resultId, step.text));
            if (!current || current != step.result) { armed_.erase(plan.id); SetError(L"已有结果被修改、删除或无法核实，旧确认失效；不会重新创建。"); return false; }
        }
        failedReceipt_ = -1; return true;
    }
    catch (...) { armed_.erase(plan.id); SetError(L"已有结果查询失败，旧确认失效；不会重复创建。"); return false; }
}

bool LocalPlanService::Publish(std::vector<LocalPlanRecord> candidate) noexcept
{
    if (!CanWrite()) return false;
    std::filesystem::path temporary; bool owned = false;
    try
    {
        auto bytes = Serialize(candidate);
        const auto baseline = [&]() { bool exists = false; if (Read(path_, exists) != baseline_ || exists != baselineExists_) throw Failure{true}; };
        baseline();
        if (candidate == plans_) { SetError(L""); return true; }
        if (!path_.parent_path().empty()) std::filesystem::create_directories(path_.parent_path());
        temporary = path_; temporary += L"." + NewId() + L".tmp";
        const HANDLE handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) throw Failure{};
        owned = true; DWORD written = 0;
        const bool saved = WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)
            && written == bytes.size() && FlushFileBuffers(handle);
        const bool closed = CloseHandle(handle) != FALSE;
        if (!saved || !closed) throw Failure{};
        baseline();
        if (!MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) throw Failure{};
        owned = false; plans_.swap(candidate); baseline_.swap(bytes); baselineExists_ = true; SetError(L""); return true;
    }
    catch (const Failure& failure)
    {
        if (failure.conflict || failure.corrupt) { writable_ = false; armed_.clear(); }
        SetError(failure.conflict ? L"计划存档已被其他窗口更改；当前输入保留，请重新读取核对。"
            : failure.corrupt ? L"计划输入或存档结构无效，未执行。" : L"计划回执未能保存；输入保留，请先核对真实结果。");
    }
    catch (...) { SetError(L"计划保存失败；输入保留，执行已停止。"); }
    if (owned) DeleteFileW(temporary.c_str());
    return false;
}

bool LocalPlanService::CheckExpected(std::wstring_view id, const LocalPlanRecord& expected) noexcept
{
    const auto* current = Find(id);
    if (!CanWrite() || id != expected.id || !current || *current != expected)
    { SetError(L"计划版本已变化或当前只读，请重新读取核对。"); return false; }
    return true;
}

bool LocalPlanService::Replace(LocalPlanRecord candidate, const LocalPlanRecord& expected) noexcept
{
    try
    {
        if (!CheckExpected(expected.id, expected) || expected.revision == MaximumNumber) return false;
        auto plans = plans_;
        auto found = std::find_if(plans.begin(), plans.end(), [&](const auto& value) { return value.id == expected.id; });
        if (candidate != expected) candidate.revision = expected.revision + 1;
        *found = std::move(candidate); return Publish(std::move(plans));
    }
    catch (...) { SetError(L"计划更改无法保存。"); return false; }
}

bool LocalPlanService::Invalidate(LocalPlanRecord plan, std::wstring_view message) noexcept
{
    try
    {
        const auto expected = plan; plan.approvalToken.clear(); plan.status = LocalPlanStatus::NeedsReview;
        if (failedReceipt_ >= 0 && static_cast<std::size_t>(failedReceipt_) < plan.steps.size())
            plan.steps[static_cast<std::size_t>(failedReceipt_)].status = LocalPlanStepStatus::Unknown;
        armed_.erase(plan.id);
        const bool saved = Replace(std::move(plan), expected); SetError(message); return saved;
    }
    catch (...) { SetError(L"计划确认失效，已停止。"); return false; }
}

std::optional<std::wstring> LocalPlanService::Create(LocalPlanTemplate type, std::wstring_view projectId,
    const std::vector<ProjectSourceReference>& sources, std::wstring_view goal) noexcept
{
    if (!CanWrite() || busy_) return std::nullopt;
    Busy busy(busy_);
    try
    {
        const auto context = ReadContext(projectId);
        if (!context || !Sources(sources) || !Text(goal, MaximumLocalPlanGoalCharacters, true) || plans_.size() >= MaximumPlans) return std::nullopt;
        if (std::any_of(plans_.begin(), plans_.end(), [projectId](const auto& existing)
            { return existing.projectId == projectId && existing.status != LocalPlanStatus::Cancelled && Unresolved(existing); }))
        { SetError(L"此项目仍有未知执行结果；请先核对或明确取消旧计划，再手动建立新的计划。"); return std::nullopt; }
        LocalPlanRecord plan; plan.id = NewId(); plan.templateId = type; plan.userGoal = goal;
        plan.projectId = projectId; plan.projectRevision = context->project.revision; plan.projectGoal = context->project.goal; plan.sources = sources;
        const std::vector<std::wstring_view> prefixes = type == LocalPlanTemplate::Meeting
            ? std::vector<std::wstring_view>{L"会议行动一：", L"会议行动二：", L"会议行动三：", L"会议纪要："}
            : type == LocalPlanTemplate::Decision ? std::vector<std::wstring_view>{L"决定的下一行动：", L"决定说明："}
            : std::vector<std::wstring_view>{L"本次回顾：", L"下一项待办："};
        const auto actions = Actions(type);
        for (std::size_t i = 0; i < actions.size(); ++i)
        {
            LocalPlanStep step; step.id = NewId(); step.operationId = NewId(); step.resultId = NewId(); step.action = actions[i];
            step.text = std::wstring(prefixes[i]) + std::wstring(goal); plan.steps.push_back(std::move(step));
        }
        if (!Valid(plan) || !InputsCurrent(plan)) return std::nullopt;
        const auto id = plan.id; auto plans = plans_; plans.push_back(std::move(plan));
        if (!Publish(std::move(plans))) return std::nullopt;
        return id;
    }
    catch (...) { SetError(L"计划草稿创建失败；没有创建任何业务事项。"); return std::nullopt; }
}

bool LocalPlanService::Save(const LocalPlanRecord& candidate, const LocalPlanRecord& expected) noexcept
{
    if (busy_) return false;
    Busy busy(busy_);
    try
    {
        if (!CheckExpected(expected.id, expected) || Unresolved(expected)
            || expected.status == LocalPlanStatus::Cancelled || expected.status == LocalPlanStatus::Completed) return false;
        auto allowed = expected; allowed.userGoal = candidate.userGoal;
        if (candidate.steps.size() != allowed.steps.size()) return false;
        for (std::size_t i = 0; i < allowed.steps.size(); ++i)
            if (CanEditStep(allowed.steps[i])) { allowed.steps[i].text = candidate.steps[i].text; allowed.steps[i].selected = candidate.steps[i].selected; }
        if (allowed != candidate || !Valid(candidate)) { SetError(L"只能修改未完成步骤的正文和勾选项，真实回执与动作不能改写。"); return false; }
        if (allowed == expected) return Replace(std::move(allowed), expected);
        allowed.approvalToken.clear(); allowed.status = LocalPlanStatus::Draft; armed_.erase(expected.id);
        return Replace(std::move(allowed), expected);
    }
    catch (...) { SetError(L"草稿更改未能保存。"); return false; }
}

bool LocalPlanService::Rebind(std::wstring_view id, const LocalPlanRecord& expected,
    const std::vector<ProjectSourceReference>& sources, std::wstring_view goal) noexcept
{
    if (busy_) return false;
    Busy busy(busy_);
    try
    {
        if (!CheckExpected(id, expected) || Unresolved(expected) || expected.status == LocalPlanStatus::Cancelled
            || expected.status == LocalPlanStatus::Completed || !Sources(sources) || !Text(goal, MaximumLocalPlanGoalCharacters, true)) return false;
        const auto context = ReadContext(expected.projectId); if (!context) return false;
        auto plan = expected; plan.projectRevision = context->project.revision; plan.projectGoal = context->project.goal;
        plan.sources = sources; plan.userGoal = goal; plan.approvalToken.clear(); plan.status = LocalPlanStatus::Draft;
        if (!InputsCurrent(plan)) return false;
        armed_.erase(plan.id); return Replace(std::move(plan), expected);
    }
    catch (...) { SetError(L"当前输入重新绑定失败；旧确认不能继续。"); return false; }
}

bool LocalPlanService::Confirm(std::wstring_view id, const LocalPlanRecord& expected) noexcept
{
    if (busy_) return false;
    Busy busy(busy_);
    try
    {
        if (!CheckExpected(id, expected) || Unresolved(expected) || expected.status == LocalPlanStatus::Cancelled
            || expected.status == LocalPlanStatus::Completed || Finished(expected)) { SetError(L"计划已停止、完成或含未知步骤，请先核对回执。"); return false; }
        if (!InputsCurrent(expected) || !ReceiptsCurrent(expected)) { const auto message = error_; static_cast<void>(Invalidate(expected, message)); return false; }
        auto plan = expected; plan.approvalToken = Token(plan); plan.status = LocalPlanStatus::Confirmed;
        if (plan.approvalToken.empty()) { SetError(L"无法绑定精确计划输入，未确认。"); return false; }
        const auto key = plan.id;
        // Prepare the session grant before durable publication; erase on failure.
        armed_.insert(key);
        if (!Replace(std::move(plan), expected)) { armed_.erase(key); return false; }
        return true;
    }
    catch (...) { armed_.clear(); SetError(L"计划未能确认。"); return false; }
}

bool LocalPlanService::CanExecute(std::wstring_view id) noexcept
{
    try
    {
        const auto* plan = Find(id);
        if (!CanWrite() || busy_ || !plan || plan->status != LocalPlanStatus::Confirmed
            || Unresolved(*plan) || plan->approvalToken.empty() || plan->approvalToken != Token(*plan)) return false;
        if (!armed_.contains(plan->id)) { SetError(L"旧确认已失效或会话已重启，请再次明确确认当前计划。"); return false; }
        return InputsCurrent(*plan) && ReceiptsCurrent(*plan);
    }
    catch (...) { SetError(L"执行前核对失败，已停止。"); return false; }
}

bool LocalPlanService::ExecuteNext(std::wstring_view id, const LocalPlanRecord& expected) noexcept
{
    if (busy_) return false;
    Busy busy(busy_);
    try
    {
        if (!CheckExpected(id, expected) || expected.status != LocalPlanStatus::Confirmed
            || Unresolved(expected) || expected.approvalToken.empty() || expected.approvalToken != Token(expected))
        { SetError(L"请先确认当前版本计划；未知步骤必须先查询回执。"); return false; }
        if (!InputsCurrent(expected) || !ReceiptsCurrent(expected)) { const auto message = error_; static_cast<void>(Invalidate(expected, message)); return false; }
        if (!armed_.contains(expected.id)) { SetError(L"旧确认已失效，请再次明确确认当前计划。"); return false; }
        auto plan = expected;
        const auto next = std::find_if(plan.steps.begin(), plan.steps.end(), [](const auto& step)
        { return step.selected && (step.status == LocalPlanStepStatus::Pending || step.status == LocalPlanStepStatus::Failed); });
        if (next == plan.steps.end()) { plan.status = LocalPlanStatus::Completed; armed_.erase(plan.id); return Replace(std::move(plan), expected); }
        const auto index = static_cast<std::size_t>(next - plan.steps.begin());
        next->status = LocalPlanStepStatus::Executing; next->receiptApprovalToken = plan.approvalToken;
        next->receiptSources = plan.sources; next->receiptGoal = plan.userGoal; next->message = L"执行中；尚未确认结果。";
        if (!Replace(plan, expected)) return false; // No business call before durable Executing.
        plan = *Find(id); const auto executing = plan; auto& step = plan.steps[index];
        ProductivityCreateResult reply;
        bool createEntered = false;
        bool preCallStopped = false;
        try
        {
            if (!InputsCurrent(plan)) throw std::runtime_error("Inputs changed after intent persistence");
            if (!onQueryCreate) throw std::runtime_error("Query interface unavailable");
            reply = onQueryCreate(step.action, step.operationId, step.resultId, step.text);
            if (reply.outcome == LocalCreateOutcome::NotCreated)
            {
                if (!InputsCurrent(plan)) throw std::runtime_error("Inputs changed before business call");
                bool exists = false;
                if (Read(path_, exists) != baseline_ || exists != baselineExists_)
                { writable_ = false; armed_.clear(); throw std::runtime_error("Plan changed before business call"); }
                if (!onCreate) throw std::runtime_error("Create interface unavailable");
                createEntered = true;
                reply = onCreate(step.action, step.operationId, step.resultId, step.text);
            }
        }
        catch (...)
        {
            preCallStopped = !createEntered;
            reply.outcome = preCallStopped ? LocalCreateOutcome::NotCreated : LocalCreateOutcome::Unknown;
            reply.message = preCallStopped ? L"本次尚未调用创建接口；输入保留，请重新核对并确认。"
                : L"执行结果无法确定，请先查询真实回执。";
        }
        const auto result = Receipt(step, reply);
        if (result)
        {
            step.result = result; step.status = LocalPlanStepStatus::Succeeded; step.message = L"已创建，真实回执已核对。";
            if (Finished(plan))
            {
                plan.status = LocalPlanStatus::Completed;
                for (auto& skipped : plan.steps) if (!skipped.selected && skipped.status == LocalPlanStepStatus::Pending) skipped.status = LocalPlanStepStatus::Skipped;
                armed_.erase(plan.id);
            }
        }
        else
        {
            step.status = reply.outcome == LocalCreateOutcome::NotCreated ? LocalPlanStepStatus::Failed : LocalPlanStepStatus::Unknown;
            step.message = reply.message.empty() ? L"此步未完成，请先核对后再继续。" : reply.message.substr(0, 1024);
            plan.status = preCallStopped ? LocalPlanStatus::NeedsReview
                : step.status == LocalPlanStepStatus::Failed ? LocalPlanStatus::Failed : LocalPlanStatus::Paused;
            if (preCallStopped) plan.approvalToken.clear();
            armed_.erase(plan.id);
        }
        if (!Replace(std::move(plan), executing))
        {
            // A tool may have committed even though the plan receipt did not.
            // Display Unknown now; the durable Executing record remains intact.
            for (auto& current : plans_) if (current.id == id)
            { current.steps[index].status = LocalPlanStepStatus::Unknown; current.steps[index].message = L"回执未能保存，请查询真实结果。"; current.status = LocalPlanStatus::Paused; }
            armed_.erase(std::wstring(id)); return false;
        }
        const auto* current = Find(id);
        return current && current->steps[index].status == LocalPlanStepStatus::Succeeded;
    }
    catch (...) { armed_.clear(); SetError(L"本步停止；请核对真实回执，不会自动重复执行。"); return false; }
}

bool LocalPlanService::Pause(std::wstring_view id, const LocalPlanRecord& expected) noexcept
{
    if (busy_) return false; Busy busy(busy_);
    try
    {
        if (!CheckExpected(id, expected) || expected.status == LocalPlanStatus::Cancelled || expected.status == LocalPlanStatus::Completed) return false;
        auto plan = expected; plan.status = LocalPlanStatus::Paused; armed_.erase(plan.id); return Replace(std::move(plan), expected);
    }
    catch (...) { SetError(L"暂停未能保存；请保持停止并核对计划。"); return false; }
}

bool LocalPlanService::Resume(std::wstring_view id, const LocalPlanRecord& expected) noexcept
{
    if (expected.status != LocalPlanStatus::Paused && expected.status != LocalPlanStatus::Failed && expected.status != LocalPlanStatus::NeedsReview) return false;
    return Confirm(id, expected);
}

bool LocalPlanService::Cancel(std::wstring_view id, const LocalPlanRecord& expected) noexcept
{
    if (busy_) return false; Busy busy(busy_);
    try
    {
        if (!CheckExpected(id, expected) || expected.status == LocalPlanStatus::Completed) return false;
        auto plan = expected; plan.status = LocalPlanStatus::Cancelled; plan.approvalToken.clear(); armed_.erase(plan.id);
        return Replace(std::move(plan), expected);
    }
    catch (...) { SetError(L"取消状态未能保存；已创建结果保留，执行保持停止。"); return false; }
}

bool LocalPlanService::Reconcile(std::wstring_view id, const LocalPlanRecord& expected) noexcept
{
    if (busy_) return false; Busy busy(busy_);
    try
    {
        if (!CheckExpected(id, expected) || !onQueryCreate) return false;
        auto plan = expected; bool changed = false;
        for (auto& step : plan.steps)
        {
            if (step.status != LocalPlanStepStatus::Unknown && step.status != LocalPlanStepStatus::Executing
                && step.status != LocalPlanStepStatus::Succeeded) continue;
            const auto reply = onQueryCreate(step.action, step.operationId, step.resultId, step.text);
            const auto result = Receipt(step, reply);
            if (result && (!step.result || step.result == result))
            { step.result = result; step.status = LocalPlanStepStatus::Succeeded; step.message = L"已找到实际创建回执；没有重复执行。"; changed = true; }
            else if (reply.outcome == LocalCreateOutcome::NotCreated)
            { step.status = LocalPlanStepStatus::Unknown; step.message = L"现有存档没有此回执，但不能证明从未执行；保持停止，不会重新创建。"; changed = true; }
            else { step.status = LocalPlanStepStatus::Unknown; step.message = L"结果仍无法核实或已改变，保持停止；不会重新创建。"; changed = true; }
        }
        if (!changed) return Replace(std::move(plan), expected);
        if (plan.status != LocalPlanStatus::Cancelled) plan.status = Finished(plan) ? LocalPlanStatus::Completed : LocalPlanStatus::Paused;
        armed_.erase(plan.id); return Replace(std::move(plan), expected);
    }
    catch (...) { SetError(L"回执查询失败，保持停止；没有执行新操作。"); return false; }
}

void LocalPlanService::Stop() noexcept
{
    stopped_ = true; writable_ = false; armed_.clear();
    onReadContext = nullptr; onQueryCreate = nullptr; onCreate = nullptr;
    SetError(L"计划服务已停止。");
}
