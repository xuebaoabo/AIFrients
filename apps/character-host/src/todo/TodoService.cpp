#include "todo/TodoService.h"
#include "todo/TodoStore.h"
#include "memory/LongTermMemoryItem.h"
#include "memory/MemoryJson.h"

#include <Windows.h>
#include <objbase.h>
#include <algorithm>
#include <cwctype>
#include <stdexcept>

bool IsValidTodoText(std::wstring_view text) noexcept
{
    if (text.empty() || text.size() > MaximumTodoCharacters) return false;
    bool hasContent = false;
    for (const wchar_t character : text)
    {
        if (character < L' ' && character != L'\r' && character != L'\n' && character != L'\t') return false;
        if (!std::iswspace(character) && character != L'\u3000') hasContent = true;
    }
    return hasContent;
}

void TodoService::Initialize(const std::filesystem::path& path) noexcept
{
    if (initialized_ || stopped_) return;
    initialized_ = true;
    try { path_ = path; items_ = TodoStore::Load(path_); writable_ = true; }
    catch (...)
    {
        writable_ = false;
        error_ = L"待办读取失败或格式不支持。原文件已保留，本次禁止写入；请备份并修复后重启。";
    }
}

bool TodoService::ValidateText(std::wstring_view text) noexcept
{
    try
    {
        if (!IsValidTodoText(text)) throw std::runtime_error("Invalid todo text");
        static_cast<void>(MemoryJson::WideToUtf8(text));
        return true;
    }
    catch (...)
    {
        error_ = L"请输入非空正文（最多 2000 字符），可换行，请去掉无效字符。";
        return false;
    }
}

bool TodoService::Add(std::wstring_view text, std::wstring_view sourceMemoId) noexcept
{
    if (!CanWrite() || !ValidateText(text)) return false;
    if (items_.size() >= MaximumTodoItems)
    {
        error_ = L"已达到 1000 条上限，请先删除不再需要的待办。";
        return false;
    }
    try
    {
        GUID guid{}; wchar_t id[40]{};
        if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, id, 40))
            throw std::runtime_error("Todo ID unavailable");
        const auto now = CreateLongTermMemoryUtcTimestamp();
        auto candidate = items_;
        candidate.insert(candidate.begin(), TodoItem{id, std::wstring(text), now, now, false, {}, std::wstring(sourceMemoId)});
        if (!TodoStore::Save(path_, candidate)) throw std::runtime_error("Todo save failed");
        items_.swap(candidate); error_.clear(); return true;
    }
    catch (...)
    {
        error_ = L"待办保存失败，原数据和输入已保留。请检查目录权限、磁盘空间后重试。";
        return false;
    }
}

bool TodoService::Save(std::wstring_view id, std::wstring_view text) noexcept
{
    if (id.empty()) return Add(text, {});
    if (!CanWrite() || !ValidateText(text)) return false;
    try
    {
        auto candidate = items_;
        const auto found = std::find_if(candidate.begin(), candidate.end(), [id](const auto& item) { return item.id == id; });
        if (found == candidate.end())
        {
            error_ = L"该待办已不存在，输入仍保留，请重新选择。";
            return false;
        }
        found->text = text;
        found->updatedAtUtc = CreateLongTermMemoryUtcTimestamp();
        if (!TodoStore::Save(path_, candidate)) throw std::runtime_error("Todo save failed");
        items_.swap(candidate); error_.clear(); return true;
    }
    catch (...)
    {
        error_ = L"待办保存失败，原数据和输入已保留。请检查目录权限、磁盘空间后重试。";
        return false;
    }
}

bool TodoService::Delete(std::wstring_view id) noexcept
{
    if (!CanWrite()) return false;
    try
    {
        auto candidate = items_;
        if (!std::erase_if(candidate, [id](const auto& item) { return item.id == id; })
            || !TodoStore::Save(path_, candidate)) throw std::runtime_error("Todo delete failed");
        items_.swap(candidate); error_.clear(); return true;
    }
    catch (...)
    {
        error_ = L"待办删除失败，原数据和输入已保留，请检查目录权限、磁盘空间后重试。";
        return false;
    }
}

bool TodoService::SetCompleted(std::wstring_view id, bool completed) noexcept
{
    if (!CanWrite()) return false;
    try
    {
        auto candidate = items_;
        const auto found = std::find_if(candidate.begin(), candidate.end(), [id](const auto& item) { return item.id == id; });
        if (found == candidate.end()) throw std::runtime_error("Todo not found");
        if (found->completed == completed) { error_.clear(); return true; }
        found->completed = completed;
        found->updatedAtUtc = CreateLongTermMemoryUtcTimestamp();
        found->completedAtUtc = completed ? found->updatedAtUtc : std::string{};
        if (!TodoStore::Save(path_, candidate)) throw std::runtime_error("Todo completion save failed");
        // Stable row order prevents completion from moving the editor/scroll target.
        items_.swap(candidate); error_.clear(); return true;
    }
    catch (...)
    {
        error_ = L"状态保存失败，待办仍保留原状态，请检查目录权限、磁盘空间后重试。";
        return false;
    }
}

const TodoItem* TodoService::FindSourceMemo(std::wstring_view memoId) const noexcept
{
    if (memoId.empty()) return nullptr;
    const auto found = std::find_if(items_.begin(), items_.end(),
        [memoId](const auto& item) { return item.sourceMemoId == memoId; });
    return found == items_.end() ? nullptr : &*found;
}

TodoCopyOutcome TodoService::CopyFromMemo(std::wstring_view memoId, std::wstring_view text) noexcept
{
    if (!CanWrite() || memoId.empty()) return TodoCopyOutcome::Failed;
    if (FindSourceMemo(memoId)) { error_.clear(); return TodoCopyOutcome::AlreadyExists; }
    return Add(text, memoId) ? TodoCopyOutcome::Created : TodoCopyOutcome::Failed;
}

void TodoService::StopAndClear() noexcept
{
    stopped_ = true; writable_ = false; items_.clear(); error_.clear();
}
