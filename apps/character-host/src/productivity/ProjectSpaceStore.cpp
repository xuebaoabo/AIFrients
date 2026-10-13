#include "productivity/ProjectSpaceStore.h"

#include "memory/MemoryJson.h"

#include <Windows.h>
#include <objbase.h>

#include <algorithm>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr std::size_t MaximumProjects = 64;
constexpr std::size_t MaximumSources = 128;
constexpr std::size_t MaximumDecisions = 128;
constexpr std::size_t MaximumIdCharacters = 128;
constexpr std::size_t MaximumNameCharacters = 160;
constexpr std::size_t MaximumTextCharacters = 4096;
constexpr std::size_t MaximumVersionCharacters = 256;
constexpr std::uintmax_t MaximumStoreBytes = 8 * 1024 * 1024;
constexpr auto MaximumNumber = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());

struct StoreFailure final { ProjectStoreError error; };

bool ValidText(std::wstring_view text, std::size_t maximum, bool requireContent = false) noexcept
{
    if (text.size() > maximum || (requireContent && text.empty())) return false;
    bool content = false;
    for (std::size_t index = 0; index < text.size(); ++index)
    {
        const auto character = static_cast<unsigned int>(text[index]);
        if (character == 0) return false;
        if (character >= 0xD800 && character <= 0xDBFF)
        {
            if (++index == text.size()) return false;
            const auto low = static_cast<unsigned int>(text[index]);
            if (low < 0xDC00 || low > 0xDFFF) return false;
            content = true;
        }
        else if (character >= 0xDC00 && character <= 0xDFFF) return false;
        else if (!std::iswspace(static_cast<wint_t>(character))) content = true;
    }
    return !requireContent || content;
}

bool ValidSource(const ProjectSourceReference& source) noexcept
{
    const auto kind = static_cast<int>(source.key.kind);
    return kind >= 0 && kind <= 2
        && ValidText(source.key.id, MaximumIdCharacters, true)
        && source.createdAt > 0 && source.createdAt <= MaximumNumber
        && ValidText(source.versionToken, MaximumVersionCharacters, true);
}

bool SameSourceIdentity(const ProjectSourceReference& left,
    const ProjectSourceReference& right) noexcept
{
    return left.key == right.key && left.createdAt == right.createdAt;
}

bool ValidProject(const ProjectSpaceRecord& project) noexcept
{
    const auto status = static_cast<int>(project.status);
    if (!ValidText(project.id, MaximumIdCharacters, true)
        || !ValidText(project.name, MaximumNameCharacters, true)
        || !ValidText(project.goal, MaximumTextCharacters)
        || status < 0 || status > 2 || project.revision == 0 || project.revision > MaximumNumber
        || project.sources.size() > MaximumSources || project.decisions.size() > MaximumDecisions)
        return false;
    for (std::size_t index = 0; index < project.sources.size(); ++index)
    {
        if (!ValidSource(project.sources[index])) return false;
        for (std::size_t previous = 0; previous < index; ++previous)
            if (SameSourceIdentity(project.sources[previous], project.sources[index])) return false;
    }
    for (std::size_t index = 0; index < project.decisions.size(); ++index)
    {
        const auto& decision = project.decisions[index];
        const auto decisionStatus = static_cast<int>(decision.status);
        if (!ValidText(decision.id, MaximumIdCharacters, true)
            || !ValidText(decision.text, MaximumTextCharacters, true)
            || decisionStatus < 0 || decisionStatus > 1
            || (decision.source && !ValidSource(*decision.source))) return false;
        for (std::size_t previous = 0; previous < index; ++previous)
            if (project.decisions[previous].id == decision.id) return false;
    }
    return true;
}

bool ValidProjects(const std::vector<ProjectSpaceRecord>& projects) noexcept
{
    if (projects.size() > MaximumProjects) return false;
    for (std::size_t index = 0; index < projects.size(); ++index)
    {
        if (!ValidProject(projects[index])) return false;
        for (std::size_t previous = 0; previous < index; ++previous)
            if (projects[previous].id == projects[index].id) return false;
    }
    return true;
}

std::int64_t Integer(const MemoryJson::Value& value, const char* name,
    std::int64_t minimum, std::int64_t maximum)
{
    const auto* member = value.FindMember(name);
    if (!member || member->type != MemoryJson::ValueType::Integer
        || member->integerValue < minimum || member->integerValue > maximum)
        throw StoreFailure{ProjectStoreError::CorruptData};
    return member->integerValue;
}

std::wstring WideString(const MemoryJson::Value& value, const char* name, std::size_t maximum)
{
    const auto* member = value.FindMember(name);
    if (!member || member->type != MemoryJson::ValueType::String
        || member->stringValue.size() > maximum * 4)
        throw StoreFailure{ProjectStoreError::CorruptData};
    auto result = MemoryJson::Utf8ToWide(member->stringValue);
    if (!ValidText(result, maximum)) throw StoreFailure{ProjectStoreError::CorruptData};
    return result;
}

std::string ReadDocument(const std::filesystem::path& path, bool& exists)
{
    exists = false;
    if (path.empty()) throw StoreFailure{ProjectStoreError::IoFailure};
    std::error_code error;
    exists = std::filesystem::exists(path, error);
    if (error) throw StoreFailure{ProjectStoreError::IoFailure};
    if (!exists) return {};
    const auto size = std::filesystem::file_size(path, error);
    if (error) throw StoreFailure{ProjectStoreError::IoFailure};
    if (size > MaximumStoreBytes) throw StoreFailure{ProjectStoreError::CorruptData};
    std::ifstream input(path, std::ios::binary);
    if (!input) throw StoreFailure{ProjectStoreError::IoFailure};
    std::string document(static_cast<std::size_t>(size), '\0');
    input.read(document.data(), static_cast<std::streamsize>(document.size()));
    if (input.gcount() != static_cast<std::streamsize>(document.size())
        || input.peek() != std::char_traits<char>::eof() || input.bad())
        throw StoreFailure{ProjectStoreError::IoFailure};
    return document;
}

ProjectSourceReference ParseSource(const MemoryJson::Value& value)
{
    if (!value.HasExactlyMembers({"kind", "id", "createdAt", "versionToken"}))
        throw StoreFailure{ProjectStoreError::CorruptData};
    ProjectSourceReference result;
    result.key.kind = static_cast<ProductivityKind>(Integer(value, "kind", 0, 2));
    result.key.id = WideString(value, "id", MaximumIdCharacters);
    result.createdAt = static_cast<std::uint64_t>(Integer(value, "createdAt", 1,
        std::numeric_limits<std::int64_t>::max()));
    result.versionToken = WideString(value, "versionToken", MaximumVersionCharacters);
    return result;
}

std::vector<ProjectSpaceRecord> LoadProjects(const std::filesystem::path& path,
    std::string& document, bool& exists)
{
    document = ReadDocument(path, exists);
    if (!exists) return {};
    try
    {
        const auto root = MemoryJson::Parse(document);
        const auto* entries = root.FindMember("projects");
        if (!root.HasExactlyMembers({"version", "projects"}) || Integer(root, "version", 1, 1) != 1
            || !entries || entries->type != MemoryJson::ValueType::Array
            || entries->values.size() > MaximumProjects)
            throw StoreFailure{ProjectStoreError::CorruptData};
        std::vector<ProjectSpaceRecord> result;
        result.reserve(entries->values.size());
        for (const auto& entry : entries->values)
        {
            if (!entry.HasExactlyMembers({"id", "name", "goal", "status", "revision", "sources", "decisions"}))
                throw StoreFailure{ProjectStoreError::CorruptData};
            const auto* sources = entry.FindMember("sources");
            const auto* decisions = entry.FindMember("decisions");
            if (!sources || sources->type != MemoryJson::ValueType::Array || sources->values.size() > MaximumSources
                || !decisions || decisions->type != MemoryJson::ValueType::Array
                || decisions->values.size() > MaximumDecisions)
                throw StoreFailure{ProjectStoreError::CorruptData};
            ProjectSpaceRecord project;
            project.id = WideString(entry, "id", MaximumIdCharacters);
            project.name = WideString(entry, "name", MaximumNameCharacters);
            project.goal = WideString(entry, "goal", MaximumTextCharacters);
            project.status = static_cast<ProjectStatus>(Integer(entry, "status", 0, 2));
            project.revision = static_cast<std::uint64_t>(Integer(entry, "revision", 1,
                std::numeric_limits<std::int64_t>::max()));
            for (const auto& source : sources->values) project.sources.push_back(ParseSource(source));
            for (const auto& value : decisions->values)
            {
                if (!value.HasExactlyMembers({"id", "text", "status", "source"}))
                    throw StoreFailure{ProjectStoreError::CorruptData};
                ProjectDecision decision;
                decision.id = WideString(value, "id", MaximumIdCharacters);
                decision.text = WideString(value, "text", MaximumTextCharacters);
                decision.status = static_cast<ProjectDecisionStatus>(Integer(value, "status", 0, 1));
                const auto* source = value.FindMember("source");
                if (!source) throw StoreFailure{ProjectStoreError::CorruptData};
                if (source->type != MemoryJson::ValueType::Null) decision.source = ParseSource(*source);
                project.decisions.push_back(std::move(decision));
            }
            result.push_back(std::move(project));
        }
        if (!ValidProjects(result)) throw StoreFailure{ProjectStoreError::CorruptData};
        return result;
    }
    catch (...) { throw StoreFailure{ProjectStoreError::CorruptData}; }
}

void AppendSource(std::string& document, const ProjectSourceReference& source)
{
    document += "{\"kind\":" + std::to_string(static_cast<int>(source.key.kind)) + ",\"id\":";
    MemoryJson::AppendEscapedString(document, source.key.id);
    document += ",\"createdAt\":" + std::to_string(source.createdAt) + ",\"versionToken\":";
    MemoryJson::AppendEscapedString(document, source.versionToken);
    document += '}';
}

std::string SerializeProjects(const std::vector<ProjectSpaceRecord>& projects)
{
    if (!ValidProjects(projects)) throw StoreFailure{ProjectStoreError::InvalidInput};
    std::string document = "{\"version\":1,\"projects\":[";
    for (const auto& project : projects)
    {
        if (document.back() != '[') document += ',';
        document += "{\"id\":";
        MemoryJson::AppendEscapedString(document, project.id);
        document += ",\"name\":";
        MemoryJson::AppendEscapedString(document, project.name);
        document += ",\"goal\":";
        MemoryJson::AppendEscapedString(document, project.goal);
        document += ",\"status\":" + std::to_string(static_cast<int>(project.status))
            + ",\"revision\":" + std::to_string(project.revision) + ",\"sources\":[";
        for (const auto& source : project.sources)
        {
            if (document.back() != '[') document += ',';
            AppendSource(document, source);
        }
        document += "],\"decisions\":[";
        for (const auto& decision : project.decisions)
        {
            if (document.back() != '[') document += ',';
            document += "{\"id\":";
            MemoryJson::AppendEscapedString(document, decision.id);
            document += ",\"text\":";
            MemoryJson::AppendEscapedString(document, decision.text);
            document += ",\"status\":" + std::to_string(static_cast<int>(decision.status)) + ",\"source\":";
            if (decision.source) AppendSource(document, *decision.source);
            else document += "null";
            document += '}';
        }
        document += "]}";
        if (document.size() > MaximumStoreBytes) throw StoreFailure{ProjectStoreError::InvalidInput};
    }
    document += "]}\n";
    if (document.size() > MaximumStoreBytes) throw StoreFailure{ProjectStoreError::InvalidInput};
    return document;
}

std::wstring GenerateId()
{
    GUID guid{};
    if (FAILED(CoCreateGuid(&guid))) throw StoreFailure{ProjectStoreError::IoFailure};
    wchar_t text[40]{};
    if (StringFromGUID2(guid, text, static_cast<int>(std::size(text))) == 0)
        throw StoreFailure{ProjectStoreError::IoFailure};
    return text;
}

}

void ProjectSpaceStore::SetError(ProjectStoreError error) noexcept
{
    errorCode_ = error;
    if (error == ProjectStoreError::None)
    {
        errorMessage_.clear();
        return;
    }
    const wchar_t* message = L"";
    switch (error)
    {
    case ProjectStoreError::NotInitialized: message = L"项目空间尚未初始化。"; break;
    case ProjectStoreError::Stopped: message = L"项目空间已经停止，当前操作未保存。"; break;
    case ProjectStoreError::InvalidInput: message = L"内容或数量超出项目空间范围，当前操作未保存。"; break;
    case ProjectStoreError::CorruptData: message = L"项目文件格式损坏或版本不受支持，已保护原文件；可重新加载。"; break;
    case ProjectStoreError::IoFailure: message = L"项目文件暂时无法读写，当前操作未保存；请保留输入后重试。"; break;
    case ProjectStoreError::Conflict: message = L"项目内容已被其他窗口或程序更改，当前操作未保存；请重新加载后核对。"; break;
    case ProjectStoreError::None: break;
    }
    try { errorMessage_ = message; } catch (...) {}
}

void ProjectSpaceStore::Initialize(const std::filesystem::path& path) noexcept
{
    if (initialized_ || stopped_) return;
    initialized_ = true;
    try { path_ = path; }
    catch (...) { SetError(ProjectStoreError::IoFailure); return; }
    static_cast<void>(Reload());
}

const ProjectSpaceRecord* ProjectSpaceStore::Find(std::wstring_view id) const noexcept
{
    const auto found = std::find_if(projects_.begin(), projects_.end(), [id](const auto& project)
        { return project.id == id; });
    return found == projects_.end() ? nullptr : &*found;
}

bool ProjectSpaceStore::Reload() noexcept
{
    if (!initialized_ || stopped_)
    {
        SetError(stopped_ ? ProjectStoreError::Stopped : ProjectStoreError::NotInitialized);
        return false;
    }
    undo_.reset();
    try
    {
        std::string document;
        bool exists = false;
        auto loaded = LoadProjects(path_, document, exists);
        projects_.swap(loaded);
        baselineBytes_.swap(document);
        baselineExists_ = exists;
        writable_ = true;
        SetError(ProjectStoreError::None);
        return true;
    }
    catch (const StoreFailure& failure) { SetError(failure.error); }
    catch (...) { SetError(ProjectStoreError::IoFailure); }
    writable_ = false;
    return false;
}

std::optional<std::wstring> ProjectSpaceStore::Create(std::wstring_view name, std::wstring_view goal) noexcept
{
    if (!CanWrite()) return std::nullopt;
    try
    {
        ProjectSpaceRecord project;
        project.id = GenerateId();
        project.name = name;
        project.goal = goal;
        if (!ValidProject(project) || projects_.size() >= MaximumProjects)
        {
            SetError(ProjectStoreError::InvalidInput);
            return std::nullopt;
        }
        std::optional<std::wstring> id = project.id; // Prepared before publication.
        auto candidate = projects_;
        candidate.push_back(std::move(project));
        if (!Publish(std::move(candidate), true)) return std::nullopt;
        return id;
    }
    catch (const StoreFailure& failure) { SetError(failure.error); }
    catch (...) { SetError(ProjectStoreError::IoFailure); }
    return std::nullopt;
}

bool ProjectSpaceStore::Commit(const ProjectSpaceRecord& incoming, const ProjectSpaceRecord& expected) noexcept
{
    if (!CanWrite()) return false;
    try
    {
        const auto* current = Find(expected.id);
        if (!current || *current != expected)
        {
            SetError(ProjectStoreError::Conflict);
            return false;
        }
        if (incoming.id != expected.id || incoming.revision != expected.revision
            || !ValidProject(incoming) || expected.revision == MaximumNumber)
        {
            SetError(ProjectStoreError::InvalidInput);
            return false;
        }
        auto candidate = projects_;
        auto found = std::find_if(candidate.begin(), candidate.end(), [&expected](const auto& project)
            { return project.id == expected.id; });
        *found = incoming;
        if (incoming != expected) ++found->revision;
        return Publish(std::move(candidate), incoming != expected);
    }
    catch (...) { SetError(ProjectStoreError::IoFailure); return false; }
}

bool ProjectSpaceStore::Remove(std::wstring_view id, const ProjectSpaceRecord& expected) noexcept
{
    if (!CanWrite()) return false;
    try
    {
        const auto* current = Find(id);
        if (id != expected.id || !current || *current != expected)
        {
            SetError(ProjectStoreError::Conflict);
            return false;
        }
        auto candidate = projects_;
        std::erase_if(candidate, [id](const auto& project) { return project.id == id; });
        return Publish(std::move(candidate), true);
    }
    catch (...) { SetError(ProjectStoreError::IoFailure); return false; }
}

bool ProjectSpaceStore::Publish(std::vector<ProjectSpaceRecord> candidate, bool recordUndo) noexcept
{
    if (!CanWrite()) return false;
    std::filesystem::path temporary;
    bool temporaryOwned = false;
    try
    {
        auto document = SerializeProjects(candidate);
        std::optional<UndoState> preparedUndo;
        if (recordUndo) preparedUndo = UndoState{projects_, candidate};
        auto requireBaseline = [this]()
        {
            bool exists = false;
            const auto bytes = ReadDocument(path_, exists);
            if (exists != baselineExists_ || bytes != baselineBytes_)
                throw StoreFailure{ProjectStoreError::Conflict};
        };
        requireBaseline();
        if (candidate == projects_)
        {
            SetError(ProjectStoreError::None);
            return true;
        }
        if (!path_.parent_path().empty()) std::filesystem::create_directories(path_.parent_path());
        temporary = path_;
        temporary += L"." + GenerateId() + L".tmp";
        // The GUID path is created exclusively, so failure cleanup owns only
        // the temporary file opened by this operation, never another writer.
        const HANDLE reserved = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
            CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (reserved == INVALID_HANDLE_VALUE) throw StoreFailure{ProjectStoreError::IoFailure};
        temporaryOwned = true;
        DWORD written = 0;
        const bool saved = document.size() <= std::numeric_limits<DWORD>::max()
            && WriteFile(reserved, document.data(), static_cast<DWORD>(document.size()), &written, nullptr)
            && written == document.size() && FlushFileBuffers(reserved);
        const bool closed = CloseHandle(reserved) != FALSE;
        if (!saved || !closed) throw StoreFailure{ProjectStoreError::IoFailure};
        requireBaseline();
        if (!MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw StoreFailure{ProjectStoreError::IoFailure};
        temporaryOwned = false;
        // Only non-throwing ownership swaps follow the durable replacement.
        projects_.swap(candidate);
        baselineBytes_.swap(document);
        baselineExists_ = true;
        if (recordUndo) undo_.swap(preparedUndo);
        else undo_.reset();
        SetError(ProjectStoreError::None);
        return true;
    }
    catch (const StoreFailure& failure)
    {
        SetError(failure.error);
        if (failure.error == ProjectStoreError::Conflict || failure.error == ProjectStoreError::CorruptData)
        {
            writable_ = false;
            undo_.reset();
        }
    }
    catch (...) { SetError(ProjectStoreError::IoFailure); }
    if (temporaryOwned) DeleteFileW(temporary.c_str());
    return false;
}

bool ProjectSpaceStore::Undo() noexcept
{
    if (!CanUndo()) return false;
    try
    {
        if (projects_ != undo_->after)
        {
            SetError(ProjectStoreError::Conflict);
            undo_.reset();
            return false;
        }
        auto candidate = undo_->before;
        for (auto& restored : candidate)
        {
            const auto after = std::find_if(undo_->after.begin(), undo_->after.end(), [&restored](const auto& project)
                { return project.id == restored.id; });
            if (after == undo_->after.end() || *after != restored)
            {
                const auto revision = after == undo_->after.end() ? restored.revision
                    : std::max(restored.revision, after->revision);
                if (revision == MaximumNumber)
                {
                    SetError(ProjectStoreError::InvalidInput);
                    return false;
                }
                restored.revision = revision + 1;
            }
        }
        return Publish(std::move(candidate), false);
    }
    catch (...) { SetError(ProjectStoreError::IoFailure); return false; }
}

void ProjectSpaceStore::Stop() noexcept
{
    stopped_ = true;
    writable_ = false;
    undo_.reset();
    SetError(ProjectStoreError::Stopped);
}

std::wstring ProjectSpaceStore::NewDecisionId() noexcept
{
    try { return GenerateId(); } catch (...) { return {}; }
}
