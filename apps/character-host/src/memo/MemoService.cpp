#include "memo/MemoService.h"

#include "memo/MemoStore.h"
#include "memory/LongTermMemoryItem.h"
#include "memory/MemoryJson.h"

#include <Windows.h>
#include <objbase.h>

#include <algorithm>
#include <cwctype>
#include <stdexcept>
#include <utility>

bool IsValidMemoText(std::wstring_view text) noexcept
{
    if (text.empty() || text.size() > MaximumMemoCharacters) return false;
    bool hasContent = false;
    for (wchar_t character : text)
    {
        if (character < L' ' && character != L'\r'
            && character != L'\n' && character != L'\t') return false;
        if (!std::iswspace(character) && character != L'\u3000') hasContent = true;
    }
    return hasContent;
}

void MemoService::Initialize(const std::filesystem::path& path) noexcept
{
    if (initialized_ || stopped_) return;
    initialized_ = true;
    try
    {
        path_ = path;
        items_ = MemoStore::Load(path_);
        writable_ = true;
    }
    catch (...)
    {
        writable_ = false;
        error_ = L"备忘录读取失败或格式不支持。原文件已保留，本次禁止写入；请备份并修复后重启。";
    }
}

bool MemoService::Save(std::wstring_view id, std::wstring_view text, std::wstring* savedId) noexcept
{
    if (!CanWrite()) return false;
    if (!IsValidMemoText(text))
    {
        error_ = L"请输入非空正文（最多 2000 字符），可换行，请去掉不可见控制字符。";
        return false;
    }
    try
    {
        // Validate surrogate pairs with the existing strict UTF-8 converter.
        static_cast<void>(MemoryJson::WideToUtf8(text));
        auto candidate = items_;
        std::wstring assignedId;
        const auto now = CreateLongTermMemoryUtcTimestamp();
        if (id.empty())
        {
            if (candidate.size() >= MaximumMemoItems)
            {
                error_ = L"已达到 1000 条上限，请先删除不再需要的备忘录。";
                return false;
            }
            GUID guid{};
            wchar_t buffer[40]{};
            if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, buffer, 40))
                throw std::runtime_error("Memo ID unavailable");
            candidate.insert(candidate.begin(), MemoItem{buffer, std::wstring(text), now, now});
            if (savedId) assignedId = buffer;
        }
        else
        {
            const auto found = std::find_if(candidate.begin(), candidate.end(),
                [id](const auto& item) { return item.id == id; });
            if (found == candidate.end())
            {
                error_ = L"该备忘录已不存在，输入仍保留，请重新选择。";
                return false;
            }
            found->text = text;
            found->updatedAtUtc = now;
            if (savedId) assignedId = found->id;
        }
        if (!MemoStore::Save(path_, candidate))
            throw std::runtime_error("Memo save failed");
        items_.swap(candidate);
        // Return the persisted ID without allocating after the commit. Existing
        // F1 callers omit this parameter and keep their original save behavior.
        if (savedId) savedId->swap(assignedId);
        error_.clear();
        return true;
    }
    catch (...)
    {
        error_ = L"保存失败，原数据和输入已保留。请检查目录权限、磁盘空间后重试。";
        return false;
    }
}

bool MemoService::Delete(std::wstring_view id) noexcept
{
    if (!CanWrite()) return false;
    try
    {
        auto candidate = items_;
        const auto count = std::erase_if(candidate, [id](const auto& item) { return item.id == id; });
        if (count == 0 || !MemoStore::Save(path_, candidate))
            throw std::runtime_error("Memo delete failed");
        items_.swap(candidate);
        error_.clear();
        return true;
    }
    catch (...)
    {
        error_ = L"删除失败，原数据和输入已保留。请检查目录权限、磁盘空间后重试。";
        return false;
    }
}

void MemoService::StopAndClear() noexcept
{
    stopped_ = true;
    writable_ = false;
    items_.clear();
    error_.clear();
}
