#include "skills/RestrictedSkillPackages.h"
#include "memory/MemoryJson.h"
#include "memo/LocalCreationStorage.h"
#include <Windows.h>
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <unordered_set>

namespace
{
struct Bytes { std::string text; bool exists = false; };
std::wstring FullPath(const std::filesystem::path& path)
{
    std::vector<wchar_t> out(32768);
    const DWORD n = GetFullPathNameW(path.c_str(), static_cast<DWORD>(out.size()), out.data(), nullptr);
    if (!n || n >= out.size()) throw std::runtime_error("Path unavailable");
    return std::wstring(out.data(), n);
}
void VerifyHandle(HANDLE h, const std::filesystem::path& path, bool directory)
{
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(h, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)
        || bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory)
        throw std::runtime_error("Linked or invalid path");
    std::vector<wchar_t> out(32768);
    const DWORD n = GetFinalPathNameByHandleW(h, out.data(), static_cast<DWORD>(out.size()), FILE_NAME_NORMALIZED);
    if (!n || n >= out.size()) throw std::runtime_error("Cannot verify path");
    std::wstring actual(out.data(), n);
    if (actual.starts_with(L"\\\\?\\")) actual.erase(0, 4);
    if (_wcsicmp(actual.c_str(), FullPath(path).c_str()) != 0)
        throw std::runtime_error("Path redirects outside expected location");
}
void VerifyDirectory(const std::filesystem::path& path)
{
    HANDLE h = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) throw std::runtime_error("Directory unavailable");
    try { VerifyHandle(h, path, true); CloseHandle(h); }
    catch (...) { CloseHandle(h); throw; }
}
Bytes ReadBytes(const std::filesystem::path& path, bool missing = false)
{
    VerifyDirectory(path.parent_path());
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE)
    {
        if (missing && GetLastError() == ERROR_FILE_NOT_FOUND) return {};
        throw std::runtime_error("File unavailable");
    }
    try
    {
        VerifyHandle(h, path, false); LARGE_INTEGER size{};
        if (!GetFileSizeEx(h, &size) || size.QuadPart < 0 || size.QuadPart > 32768)
            throw std::runtime_error("File too large");
        Bytes bytes; bytes.exists = true; bytes.text.resize(static_cast<std::size_t>(size.QuadPart));
        DWORD count = 0;
        if (!ReadFile(h, bytes.text.data(), static_cast<DWORD>(bytes.text.size()), &count, nullptr)
            || count != bytes.text.size()) throw std::runtime_error("Incomplete file");
        char extra = 0;
        if (!ReadFile(h, &extra, 1, &count, nullptr) || count) throw std::runtime_error("File changed");
        CloseHandle(h); return bytes;
    }
    catch (...) { CloseHandle(h); throw; }
}
std::string HashBytes(std::string_view bytes)
{
    return MemoryJson::WideToUtf8(LocalCreationStorage::Hash([&](const auto& feed)
    { feed(bytes.data(), bytes.size()); }));
}
const MemoryJson::Value& Field(const MemoryJson::Value& value, const char* name, MemoryJson::ValueType type)
{
    const auto* f = value.FindMember(name);
    if (!f || f->type != type) throw std::runtime_error("Missing or invalid declaration field");
    return *f;
}
std::string String(const MemoryJson::Value& v, const char* name)
{ return Field(v, name, MemoryJson::ValueType::String).stringValue; }
int Number(const MemoryJson::Value& v, const char* name)
{
    const auto n = Field(v, name, MemoryJson::ValueType::Integer).integerValue;
    if (n < 0 || n > 100) throw std::runtime_error("Invalid version or limit");
    return static_cast<int>(n);
}
void Require(bool ok) { if (!ok) throw std::runtime_error("Unsupported package declaration"); }
bool ValidInput(const RestrictedSkillInput& input)
{
    return input.object == "input.currentText" && LocalCreationStorage::ValidHash(input.version)
        && input.characters > 0 && input.characters <= 4096
        && (input.language.empty() || input.language == "en" || input.language == "ru");
}
std::vector<std::wstring> Lines(std::wstring_view text)
{
    std::vector<std::wstring> rows; std::size_t pos = 0;
    while (pos < text.size())
    {
        const auto end = text.find(L'\n', pos);
        auto line = text.substr(pos, end == std::wstring_view::npos ? text.size() - pos : end - pos);
        const auto first = line.find_first_not_of(L" \t\r");
        if (first != std::wstring_view::npos)
            rows.emplace_back(line.substr(first, line.find_last_not_of(L" \t\r") - first + 1));
        if (end == std::wstring_view::npos) break;
        pos = end + 1;
    }
    return rows;
}
}

const std::array<RestrictedSkillSource, 4>& RestrictedSkillPackages::Sources()
{
    static const std::array<RestrictedSkillSource, 4> sources{{
        {L"task-draft-v1.json", L"事项文本草稿", "task-draft", "337f9ef1fe28fe4277389f4453dabae5c5035954d151cf555411a36b0538fc26", 1},
        {L"task-draft-v2.json", L"事项文本草稿", "task-draft", "f5df68815db96b2ff63b9ea7c4b8847b7a28735d2d76b784d16dfa081a284ae3", 2},
        {L"language-outline-v1.json", L"英俄词句复习提纲", "language-outline", "9e91e86677f8f7e6deb808b4f3f566e4199dc22657731d49461df26915047049", 1},
        {L"language-outline-v2.json", L"英俄词句复习提纲", "language-outline", "bc35e03e0598f3723b1c4f9a21b20c509028b119451e3a308d3ddde13d056d9f", 2}
    }};
    return sources;
}
RestrictedSkillManifest RestrictedSkillPackages::ParseManifest(std::string_view json)
{
    Require(json.size() <= 32768);
    const auto v = MemoryJson::Parse(json);
    Require(v.HasExactlyMembers({"schemaVersion", "id", "version", "hostApi", "source", "name", "description",
        "reads", "writes", "connections", "program", "labels", "maxItems"}));
    Require(Number(v, "schemaVersion") == 1 && Number(v, "hostApi") == 1
        && String(v, "source") == "xiaomian.project-authored");
    RestrictedSkillManifest result; result.id = String(v, "id"); result.version = Number(v, "version");
    result.program = String(v, "program"); result.maxItems = Number(v, "maxItems");
    Require((result.id == "task-draft" && result.program == "taskChecklist")
        || (result.id == "language-outline" && result.program == "languageRecall"));
    Require((result.version == 1 || result.version == 2) && result.maxItems >= 1 && result.maxItems <= 8);
    const auto singleton = [&](const char* name, const char* allowed)
    {
        const auto& a = Field(v, name, MemoryJson::ValueType::Array);
        return a.values.size() == 1 && a.values[0].type == MemoryJson::ValueType::String
            && a.values[0].stringValue == allowed;
    };
    Require(singleton("reads", "input.currentText") && singleton("writes", "preview.currentDraft")
        && Field(v, "connections", MemoryJson::ValueType::Array).values.empty());
    result.name = MemoryJson::Utf8ToWide(String(v, "name"));
    result.description = MemoryJson::Utf8ToWide(String(v, "description"));
    Require(!result.name.empty() && result.name.size() <= 80 && result.description.size() <= 400);
    const auto& labels = Field(v, "labels", MemoryJson::ValueType::Array);
    Require(!labels.values.empty() && labels.values.size() <= 6);
    for (const auto& label : labels.values)
    {
        Require(label.type == MemoryJson::ValueType::String);
        auto text = MemoryJson::Utf8ToWide(label.stringValue);
        Require(!text.empty() && text.size() <= 160 && text.find_first_of(L"\r\n\t") == std::wstring::npos);
        result.labels.push_back(std::move(text));
    }
    return result;
}
std::string RestrictedSkillPackages::InputVersion(std::wstring_view text, std::string_view language)
{
    const auto utf8 = MemoryJson::WideToUtf8(text);
    return HashBytes(std::string(language) + '\0' + utf8);
}
const RestrictedSkillSource* RestrictedSkillPackages::Source(std::string_view id, int version) const noexcept
{
    for (const auto& s : Sources()) if (s.id == id && s.version == version) return &s;
    return nullptr;
}
const RestrictedSkillInstalled* RestrictedSkillPackages::Find(std::string_view id) const noexcept
{
    for (const auto& record : installed_) if (record.id == id) return &record;
    return nullptr;
}
RestrictedSkillManifest RestrictedSkillPackages::ReadSource(const RestrictedSkillSource& source) const
{
    const auto raw = ReadBytes(sourceRoot_ / source.filename).text;
    const auto manifest = ParseManifest(raw);
    Require(manifest.id == source.id && manifest.version == source.version);
    if (HashBytes(raw) != source.sha256) throw std::runtime_error("Unreviewed package bytes");
    return manifest;
}
void RestrictedSkillPackages::Fail(std::wstring_view message) noexcept { status_.assign(message); }
void RestrictedSkillPackages::Initialize(const std::filesystem::path& sourceRoot,
    const std::filesystem::path& statePath) noexcept
{
    sourceRoot_ = sourceRoot; statePath_ = statePath; initialized_ = true; stopped_ = false;
    static_cast<void>(Reload());
}
bool RestrictedSkillPackages::Reload() noexcept
{
    DisableAll(); import_.reset(); preview_.clear(); installed_.clear(); writable_ = false;
    if (!initialized_ || stopped_) { Fail(L"技能包管理尚不可用。"); return false; }
    try
    {
        VerifyDirectory(sourceRoot_);
        const auto raw = ReadBytes(statePath_, true);
        std::vector<RestrictedSkillInstalled> result;
        if (raw.exists)
        {
            const auto v = MemoryJson::Parse(raw.text);
            Require(v.HasExactlyMembers({"schemaVersion", "packages"}) && Number(v, "schemaVersion") == 1);
            const auto& records = Field(v, "packages", MemoryJson::ValueType::Array);
            Require(records.values.size() <= 2); std::unordered_set<std::string> ids;
            for (const auto& record : records.values)
            {
                Require(record.HasExactlyMembers({"id", "current", "previous"}));
                RestrictedSkillInstalled item{String(record, "id"), Number(record, "current"), Number(record, "previous")};
                Require(Source(item.id, item.current) && ids.insert(item.id).second
                    && (item.previous == 0 || (Source(item.id, item.previous) && item.previous != item.current)));
                result.push_back(std::move(item));
            }
        }
        installed_ = std::move(result); baseline_ = raw.text; baselineExists_ = raw.exists; writable_ = true;
        Fail(L"版本记录已读取；所有包均未授权。只处理本卡提供的文本。"); return true;
    }
    catch (...) { Fail(L"包目录或安装记录不可读、格式损坏或版本不兼容；未改写原件。修复后可重新读取。"); return false; }
}
bool RestrictedSkillPackages::StateCurrent() noexcept
{
    try
    {
        const auto raw = ReadBytes(statePath_, true);
        if (raw.exists == baselineExists_ && raw.text == baseline_) return true;
    }
    catch (...) {}
    writable_ = false; DisableAll(); import_.reset(); preview_.clear();
    Fail(L"安装记录已变化或不可读；旧确认已失效。请重新读取后再预检。"); return false;
}
bool RestrictedSkillPackages::Preflight(std::wstring_view filename) noexcept
{
    import_.reset(); permission_.reset(); preview_.clear(); output_.clear();
    if (!CanWrite() || !StateCurrent()) return false;
    try
    {
        const RestrictedSkillSource* source = nullptr;
        for (const auto& s : Sources()) if (s.filename == filename) source = &s;
        if (!source) { Fail(L"来源未登记；仅接受本项目已审查的声明式原件，不安装路径、脚本或未知来源。"); return false; }
        const auto manifest = ReadSource(*source);
        const auto* installed = Find(source->id);
        if (installed && source->version < installed->current)
        { Fail(L"旧版本不能直接覆盖；请使用回退预览，再单独确认。"); return false; }
        import_ = Import{*source, manifest, baseline_, baselineExists_, false};
        preview_ = manifest.name + L" · v" + std::to_wstring(manifest.version)
            + L"\r\n来源：项目内自制、SHA已登记；兼容：技能接口1。\r\n读取：本卡本次文本。输出：本次草稿预览。\r\n外部连接：无；现实工具写入：无；授权：仅本进程与具体输入。\r\n" + manifest.description
            + L"\r\n确认只安装版本元数据，不授权、不执行。";
        if (manifest.program == "taskChecklist") preview_ += L"\r\n清单上限：" + std::to_wstring(manifest.maxItems) + L"条非空行；超过上限不会截断。";
        Fail(installed ? L"升级预检完成；确认后旧授权失效，保留当前版供回退。" : L"导入预检完成；请查看声明再确认导入。"); return true;
    }
    catch (...) { DisableAll(); Fail(L"包缺失、损坏、不兼容或SHA不符；拒绝安装并撤销本次授权，已有版本保留。"); return false; }
}
bool RestrictedSkillPackages::PreviewRollback(std::string_view id) noexcept
{
    import_.reset(); permission_.reset(); preview_.clear(); output_.clear();
    if (!CanWrite() || !StateCurrent()) return false;
    try
    {
        const auto* item = Find(id);
        if (!item || !item->previous) { Fail(L"没有已安装的上一版本可回退。"); return false; }
        const auto* source = Source(id, item->previous); Require(source != nullptr);
        const auto manifest = ReadSource(*source);
        import_ = Import{*source, manifest, baseline_, baselineExists_, true};
        preview_ = manifest.name + L"：v" + std::to_wstring(item->current) + L" → v"
            + std::to_wstring(item->previous) + L"\r\n回退已审查原件；兼容：技能接口1。\r\n确认后仅版本记录变化，旧授权及草稿清除；须再次预览与授权。";
        Fail(L"回退预览完成；请确认回退。"); return true;
    }
    catch (...) { Fail(L"上一版本原件不可用或SHA不符；无法回退，当前安装记录保留。"); return false; }
}
bool RestrictedSkillPackages::Publish(std::vector<RestrictedSkillInstalled> next) noexcept
{
    try
    {
        VerifyDirectory(statePath_.parent_path()); if (!StateCurrent()) return false;
        std::string json = "{\"schemaVersion\":1,\"packages\":[";
        for (const auto& r : next)
        {
            if (json.back() != '[') json += ',';
            json += "{\"id\":"; MemoryJson::AppendEscapedString(json, r.id);
            json += ",\"current\":" + std::to_string(r.current) + ",\"previous\":" + std::to_string(r.previous) + '}';
        }
        json += "]}\n"; static unsigned int serial = 0;
        auto temp = statePath_; temp += L".new-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++serial);
        HANDLE h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot stage version record");
        try
        {
            VerifyHandle(h, temp, false); DWORD count = 0;
            if (!WriteFile(h, json.data(), static_cast<DWORD>(json.size()), &count, nullptr)
                || count != json.size() || !FlushFileBuffers(h)) throw std::runtime_error("Cannot write version record");
            CloseHandle(h);
        }
        catch (...) { CloseHandle(h); throw; }
        if (!StateCurrent()) return false;
        if (!MoveFileExW(temp.c_str(), statePath_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("Cannot replace version record");
        installed_ = std::move(next); baseline_ = std::move(json); baselineExists_ = true; return true;
    }
    catch (...) { Fail(L"版本记录保存失败；已有安装记录未由本次发布替换，预览保留供重试。未授权或执行。"); return false; }
}
bool RestrictedSkillPackages::ConfirmImport() noexcept
{
    if (!CanWrite() || !import_) { Fail(L"请先重新预检或预览回退。"); return false; }
    try
    {
        const auto pending = *import_;
        if (!StateCurrent() || pending.baseline != baseline_ || pending.baselineExists != baselineExists_) return false;
        static_cast<void>(ReadSource(pending.source));
        auto next = installed_; auto it = std::find_if(next.begin(), next.end(), [&](const auto& r) { return r.id == pending.source.id; });
        if (it == next.end()) next.push_back({pending.source.id, pending.source.version, 0});
        else if (it->current != pending.source.version) { it->previous = it->current; it->current = pending.source.version; }
        Disable(pending.source.id);
        if (!Publish(std::move(next))) return false;
        import_.reset(); preview_.clear();
        Fail(pending.rollback ? L"已回退；旧授权清除，请重新预览本次计划。" : L"版本已导入；尚未授权、尚未运行。请提供文本并预览本次计划。"); return true;
    }
    catch (...) { import_.reset(); preview_.clear(); Fail(L"预检后包原件变化或不可读；旧确认已失效，请重新预检。"); return false; }
}
void RestrictedSkillPackages::InputChanged(const RestrictedSkillInput& input) noexcept
{
    if (input_ == input) return;
    input_ = input; DisableAll();
    Fail(L"输入或语言已变化；旧授权与草稿清除，请重新预览本次计划。");
}
bool RestrictedSkillPackages::PreviewPermission(std::string_view id, const RestrictedSkillInput& input) noexcept
{
    InputChanged(input); import_.reset(); permission_.reset(); preview_.clear(); output_.clear();
    if (!CanWrite() || !StateCurrent()) return false;
    try
    {
        const auto* item = Find(id);
        if (!item || !ValidInput(input)) { Fail(L"请先导入包，并提供1至4096字的本次文本。"); return false; }
        const auto* source = Source(id, item->current); Require(source != nullptr);
        const auto m = ReadSource(*source);
        if (m.program == "languageRecall" && input.language != "en" && input.language != "ru")
        { Fail(L"复习提纲必须明确选择英语或俄语，不混用语言。"); return false; }
        permission_ = Grant{std::string(id), item->current, input};
        preview_ = m.name + L" · v" + std::to_wstring(item->current) + L"\r\n本次对象：本卡文本（"
            + std::to_wstring(input.characters) + L"字）。\r\n语言："
            + (input.language == "en" ? L"英语" : input.language == "ru" ? L"俄语" : L"不指定")
            + L"\r\n允许：只读这一版本文本；生成本次草稿预览。\r\n不允许：业务记录写入、文件访问、外部连接、模型或声音。\r\n计划：\r\n";
        for (const auto& label : m.labels) preview_ += L"· " + label + L"\r\n";
        preview_ += L"确认只授权本次版本；不会运行。运行仍需主动点击。";
        Fail(L"本次计划与权限已预览；确认启用后才允许读取该文本。"); return true;
    }
    catch (...) { Disable(id); Fail(L"当前包原件缺失、损坏或SHA不符；旧授权已撤销，不能授权。"); return false; }
}
bool RestrictedSkillPackages::ConfirmEnable() noexcept
{
    if (!permission_ || !CanWrite()) { Fail(L"请先预览本次计划和权限。"); return false; }
    try
    {
        const auto grant = *permission_; const auto* item = Find(grant.id);
        if (!StateCurrent()) return false;
        Require(item && item->current == grant.packageVersion && input_ == grant.input && ValidInput(input_));
        const auto* source = Source(grant.id, grant.packageVersion); Require(source != nullptr);
        static_cast<void>(ReadSource(*source));
        Disable(grant.id); grants_.push_back(grant); permission_.reset(); preview_.clear();
        Fail(L"已确认启用本次对象；尚未运行。文本/语言/包版本改变后授权失效。"); return true;
    }
    catch (...) { permission_.reset(); preview_.clear(); Fail(L"包或输入已变化；确认失效，请重新预览。"); return false; }
}
bool RestrictedSkillPackages::IsEnabled(std::string_view id) const noexcept
{
    return !stopped_ && std::any_of(grants_.begin(), grants_.end(), [&](const auto& grant)
    { return grant.id == id && grant.input == input_; });
}
bool RestrictedSkillPackages::Run(std::string_view id, const RestrictedSkillInput& input) noexcept
{
    InputChanged(input); output_.clear();
    if (!CanWrite() || !IsEnabled(id)) { Fail(L"此包未获本次授权；未读取文本。请先预览并确认启用。"); return false; }
    try
    {
        if (!StateCurrent()) return false;
        const auto* item = Find(id); Require(item != nullptr);
        const auto grant = std::find_if(grants_.begin(), grants_.end(), [&](const auto& g) { return g.id == id; });
        Require(grant != grants_.end() && grant->packageVersion == item->current && grant->input == input);
        const auto* source = Source(id, item->current); Require(source != nullptr);
        const auto m = ReadSource(*source);
        if (!onReadInput) throw std::runtime_error("Input reader unavailable");
        const auto text = onReadInput(input);
        Require(text && text->size() == input.characters && InputVersion(*text, input.language) == input.version);
        Require(std::none_of(text->begin(), text->end(), [](wchar_t c) { return c < 32 && c != L'\n' && c != L'\r' && c != L'\t'; }));
        const auto lines = Lines(*text); Require(!lines.empty());
        std::wstring result = m.name + L" · 本次草稿\r\n来源：用户在本卡明确提供的文本；未创建或修改业务记录。\r\n\r\n";
        if (m.program == "taskChecklist")
        {
            if (lines.size() > static_cast<std::size_t>(m.maxItems))
            { Fail(L"此版本最多" + std::to_wstring(m.maxItems) + L"条非空行；未截断或生成部分草稿。请减少行数，或预检升级版本。"); return false; }
            for (std::size_t i = 0; i < lines.size(); ++i) result += std::to_wstring(i + 1) + L". " + lines[i] + L"\r\n";
            result += L"\r\n确认清单后，请在原事项工具中手动处理；没有自动执行。\r\n";
        }
        else
        {
            result += input.language == "en" ? L"英语原文：\r\n" : L"俄语原文：\r\n";
            result += *text + L"\r\n\r\n不评分、不判掌握、不保存练习，不影响现实事项。\r\n";
        }
        for (const auto& label : m.labels) result += L"· " + label + L"\r\n";
        output_ = std::move(result); Fail(L"本次预览已生成；原文只作为资料，不会作为命令执行。"); return true;
    }
    catch (...) { Disable(id); Fail(L"包、输入版本或读取状态不匹配；草稿与授权已清除，请重新预览。未执行现实工具。"); return false; }
}
void RestrictedSkillPackages::Disable(std::string_view id) noexcept
{
    std::erase_if(grants_, [&](const auto& g) { return g.id == id; }); output_.clear();
    if (permission_ && permission_->id == id) { permission_.reset(); preview_.clear(); }
    Fail(L"已停用并撤销本次授权；此包不能再读取文本，派生草稿已清除。");
}
void RestrictedSkillPackages::DisableAll() noexcept
{ grants_.clear(); permission_.reset(); import_.reset(); output_.clear(); preview_.clear();
  Fail(L"本次所有授权与派生草稿已撤销；没有执行现实工具。"); }
void RestrictedSkillPackages::Stop() noexcept
{ DisableAll(); import_.reset(); onReadInput = {}; stopped_ = true; }
