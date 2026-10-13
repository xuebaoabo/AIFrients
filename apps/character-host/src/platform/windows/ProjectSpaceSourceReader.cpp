#include "platform/windows/ProjectSpaceSourceReader.h"

#include "memory/MemoryJson.h"
#include "memo/MemoStore.h"
#include "todo/TodoStore.h"
#include "reminder/ReminderStore.h"

#include <objbase.h>
#include <algorithm>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace
{
bool ValidId(const std::wstring& id) noexcept
{
    GUID guid{};
    wchar_t canonical[40]{};
    return id.size() == 38 && SUCCEEDED(CLSIDFromString(id.c_str(), &guid))
        && StringFromGUID2(guid, canonical, 40) && id == canonical;
}

std::uint64_t StrictTimestamp(std::string_view stamp)
{
    if (stamp.size() != 20) throw std::runtime_error("Invalid project source timestamp");
    for (std::size_t i = 0; i < stamp.size(); ++i)
    {
        const char separator = i == 4 || i == 7 ? '-' : i == 10 ? 'T'
            : i == 13 || i == 16 ? ':' : i == 19 ? 'Z' : '\0';
        if (separator ? stamp[i] != separator : stamp[i] < '0' || stamp[i] > '9')
            throw std::runtime_error("Invalid project source timestamp");
    }
    std::uint64_t value = 0;
    if (!TryParseReminderUtcTimestamp(stamp, value) || value == 0)
        throw std::runtime_error("Invalid project source timestamp");
    return value;
}

void RequireVersion(const std::wstring& version)
{
    if (version.empty()) throw std::runtime_error("Project source fingerprint unavailable");
}

// The legacy reminder wire format stores seconds, not FILETIME fractions.
// Project references and live-cache comparisons use that same precision.
ReminderItem WireReminder(const ReminderItem& item)
{
    if (item.id == 0 || item.id > static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)()))
        throw std::runtime_error("Invalid project reminder identity");
    ReminderItem result{item.id, TrimReminderText(item.text), 0, 0};
    if (!IsSafeReminderText(result.text)) throw std::runtime_error("Invalid project reminder text");
    result.createdAtFileTime = StrictTimestamp(FormatReminderUtcTimestamp(item.createdAtFileTime));
    result.dueAtFileTime = StrictTimestamp(FormatReminderUtcTimestamp(item.dueAtFileTime));
    if (result.dueAtFileTime <= result.createdAtFileTime)
        throw std::runtime_error("Invalid project reminder time");
    return result;
}

std::vector<ReminderItem> LoadReminders(const std::filesystem::path& path)
{
    if (path.empty()) throw std::runtime_error("Project reminder source path unavailable");
    StoreLoadStatus status = StoreLoadStatus::NotLoaded;
    auto items = ReminderStore::Load(path, status);
    if (status != StoreLoadStatus::Missing && status != StoreLoadStatus::Loaded)
        throw std::runtime_error("Project reminder source unreadable");
    return items;
}

template<class Item, class Same>
bool SameSnapshot(const std::vector<Item>& disk, const std::vector<Item>& snapshot, Same same)
{
    if (disk.size() != snapshot.size()) return false;
    using Id = decltype(Item{}.id);
    std::map<Id, const Item*> byId;
    for (const auto& item : disk)
    {
        static_cast<void>(MakeProjectSpaceSource(item));
        if (!byId.emplace(item.id, &item).second) return false;
    }
    std::map<Id, bool> seen;
    for (const auto& item : snapshot)
    {
        static_cast<void>(MakeProjectSpaceSource(item));
        const auto found = byId.find(item.id);
        if (!seen.emplace(item.id, true).second || found == byId.end() || !same(*found->second, item))
            return false;
    }
    return true;
}
}

ProjectSpaceSource MakeProjectSpaceSource(const MemoItem& item)
{
    if (!ValidId(item.id) || !IsValidMemoText(item.text))
        throw std::runtime_error("Invalid project memo source");
    static_cast<void>(MemoryJson::WideToUtf8(item.text));
    const auto created = StrictTimestamp(item.createdAtUtc);
    static_cast<void>(StrictTimestamp(item.updatedAtUtc));
    auto version = ComputeProjectSpaceSourceVersion(MemoryJson::Utf8ToWide(item.createdAtUtc),
        MemoryJson::Utf8ToWide(item.updatedAtUtc), item.text, false);
    RequireVersion(version);
    return {{{ProductivityKind::Memo, item.id}, created, std::move(version)}, item.text, false, L"备忘"};
}

ProjectSpaceSource MakeProjectSpaceSource(const TodoItem& item)
{
    if (!ValidId(item.id) || !IsValidTodoText(item.text)
        || (!item.sourceMemoId.empty() && !ValidId(item.sourceMemoId))
        || (!item.completed && !item.completedAtUtc.empty()))
        throw std::runtime_error("Invalid project todo source");
    static_cast<void>(MemoryJson::WideToUtf8(item.text));
    const auto created = StrictTimestamp(item.createdAtUtc);
    static_cast<void>(StrictTimestamp(item.updatedAtUtc));
    if (item.completed) static_cast<void>(StrictTimestamp(item.completedAtUtc));
    // JSON strings give each field an unambiguous boundary. Completion time
    // and memo provenance are part of the version even with unchanged text.
    std::string revision = "[";
    MemoryJson::AppendEscapedString(revision, item.updatedAtUtc);
    revision += ',';
    MemoryJson::AppendEscapedString(revision, item.completedAtUtc);
    revision += ',';
    MemoryJson::AppendEscapedString(revision, item.sourceMemoId);
    revision += ']';
    auto version = ComputeProjectSpaceSourceVersion(MemoryJson::Utf8ToWide(item.createdAtUtc),
        MemoryJson::Utf8ToWide(revision), item.text, item.completed);
    RequireVersion(version);
    return {{{ProductivityKind::Todo, item.id}, created, std::move(version)}, item.text,
        item.completed, item.completed ? L"已完成" : L"待办"};
}

ProjectSpaceSource MakeProjectSpaceSource(const ReminderItem& item)
{
    const auto wire = WireReminder(item);
    const auto created = MemoryJson::Utf8ToWide(FormatReminderUtcTimestamp(wire.createdAtFileTime));
    const auto due = MemoryJson::Utf8ToWide(FormatReminderUtcTimestamp(wire.dueAtFileTime));
    auto version = ComputeProjectSpaceSourceVersion(created, due, wire.text, false, wire.dueAtFileTime);
    RequireVersion(version);
    return {{{ProductivityKind::Reminder, std::to_wstring(wire.id)}, wire.createdAtFileTime,
        std::move(version)}, wire.text, false, L"待提醒"};
}

std::vector<ProjectSpaceSource> ReadProjectSpaceSources(const AIFriendsAppDataLayout& layout)
{
    const auto memos = MemoStore::Load(layout.memosPath);
    const auto todos = TodoStore::Load(layout.todosPath);
    const auto reminders = LoadReminders(layout.remindersPath);
    std::vector<ProjectSpaceSource> result;
    result.reserve(memos.size() + todos.size() + reminders.size());
    for (const auto& item : memos) result.push_back(MakeProjectSpaceSource(item));
    for (const auto& item : todos) result.push_back(MakeProjectSpaceSource(item));
    for (const auto& item : reminders) result.push_back(MakeProjectSpaceSource(item));
    return result;
}

std::vector<ProjectSpaceSource> ReadProjectSpaceSources(const AIFriendsAppDataLayout& layout,
    std::span<const ProjectSourceReference> references)
{
    if (references.size() > 128) throw std::runtime_error("Too many explicitly associated project sources");
    bool needMemos = false, needTodos = false, needReminders = false;
    for (const auto& reference : references)
    {
        if (reference.key.id.empty() || reference.createdAt == 0 || reference.versionToken.empty())
            throw std::runtime_error("Invalid explicit project source reference");
        switch (reference.key.kind)
        {
        case ProductivityKind::Memo: needMemos = true; break;
        case ProductivityKind::Todo: needTodos = true; break;
        case ProductivityKind::Reminder: needReminders = true; break;
        default: throw std::runtime_error("Invalid explicit project source kind");
        }
    }
    const auto selected = [&](ProductivityKind kind, std::wstring_view id) noexcept
    { return std::any_of(references.begin(), references.end(), [&](const auto& reference)
        { return reference.key.kind == kind && reference.key.id == id; }); };
    const auto sameBirth = [&](ProductivityKind kind, std::wstring_view id, std::uint64_t created) noexcept
    { return std::any_of(references.begin(), references.end(), [&](const auto& reference)
        { return reference.key.kind == kind && reference.key.id == id && reference.createdAt == created; }); };
    const auto replaced = [](ProductivityKind kind, std::wstring id, std::uint64_t created)
    { return ProjectSpaceSource{{{kind, std::move(id)}, created, {}}, {}, false, L"身份已变化"}; };
    std::vector<ProjectSpaceSource> result;
    // Existing stores perform bounded whole-document schema validation. Body
    // projection happens only after the requested key and birth are selected.
    if (needMemos)
        for (const auto& item : MemoStore::Load(layout.memosPath))
        {
            if (!selected(ProductivityKind::Memo, item.id)) continue;
            const auto created = StrictTimestamp(item.createdAtUtc);
            result.push_back(sameBirth(ProductivityKind::Memo, item.id, created) ? MakeProjectSpaceSource(item)
                : replaced(ProductivityKind::Memo, item.id, created));
        }
    if (needTodos)
        for (const auto& item : TodoStore::Load(layout.todosPath))
        {
            if (!selected(ProductivityKind::Todo, item.id)) continue;
            const auto created = StrictTimestamp(item.createdAtUtc);
            result.push_back(sameBirth(ProductivityKind::Todo, item.id, created) ? MakeProjectSpaceSource(item)
                : replaced(ProductivityKind::Todo, item.id, created));
        }
    if (needReminders)
        for (const auto& item : LoadReminders(layout.remindersPath))
        {
            const auto id = std::to_wstring(item.id);
            if (!selected(ProductivityKind::Reminder, id)) continue;
            const auto created = StrictTimestamp(FormatReminderUtcTimestamp(item.createdAtFileTime));
            result.push_back(sameBirth(ProductivityKind::Reminder, id, created) ? MakeProjectSpaceSource(item)
                : replaced(ProductivityKind::Reminder, id, created));
        }
    return result;
}

bool ProjectSourceSnapshotMatches(const std::filesystem::path& path,
    const std::vector<MemoItem>& snapshot) noexcept
{
    try
    {
        if (snapshot.size() > MaximumMemoItems) return false;
        return SameSnapshot(MemoStore::Load(path), snapshot, [](const auto& left, const auto& right)
        {
            return left.id == right.id && left.text == right.text && left.createdAtUtc == right.createdAtUtc
                && left.updatedAtUtc == right.updatedAtUtc;
        });
    }
    catch (...) { return false; }
}

bool ProjectSourceSnapshotMatches(const std::filesystem::path& path,
    const std::vector<TodoItem>& snapshot) noexcept
{
    try
    {
        if (snapshot.size() > MaximumTodoItems) return false;
        std::map<std::wstring, bool> sources;
        for (const auto& item : snapshot)
            if (!item.sourceMemoId.empty() && !sources.emplace(item.sourceMemoId, true).second) return false;
        return SameSnapshot(TodoStore::Load(path), snapshot, [](const auto& left, const auto& right)
        {
            return left.id == right.id && left.text == right.text && left.createdAtUtc == right.createdAtUtc
                && left.updatedAtUtc == right.updatedAtUtc && left.completed == right.completed
                && left.completedAtUtc == right.completedAtUtc && left.sourceMemoId == right.sourceMemoId;
        });
    }
    catch (...) { return false; }
}

bool ProjectSourceSnapshotMatches(const std::filesystem::path& path,
    const std::vector<ReminderItem>& snapshot) noexcept
{
    try
    {
        if (snapshot.size() > MaximumPendingReminders) return false;
        return SameSnapshot(LoadReminders(path), snapshot, [](const auto& left, const auto& right)
        {
            const auto a = WireReminder(left), b = WireReminder(right);
            return a.id == b.id && a.text == b.text && a.createdAtFileTime == b.createdAtFileTime
                && a.dueAtFileTime == b.dueAtFileTime;
        });
    }
    catch (...) { return false; }
}
