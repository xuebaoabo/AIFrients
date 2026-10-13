#include "memo/MemoService.h"

#include "memo/MemoStore.h"
#include "memo/LocalCreationStorage.h"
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
        auto document = MemoStore::LoadDocument(path_);
        items_.swap(document.items); creations_.swap(document.creations);
        baselineBytes_.swap(document.baselineBytes); baselineExists_ = document.baselineExists;
        writable_ = true;
    }
    catch (...)
    {
        writable_ = false;
        error_ = L"备忘录读取失败或格式不支持。原文件已保留，本次禁止写入；请备份并修复后重启。";
    }
}

bool MemoService::Save(std::wstring_view id, std::wstring_view text, std::wstring* savedId,
    const std::vector<LocalAttachment>* attachments) noexcept
{
    if (!CanWrite()) return false;
    if (attachments && !ValidLocalAttachments(*attachments))
    { error_ = L"附件信息不支持，原记录和草稿保持。"; return false; }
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
            if (attachments) candidate.front().attachments = *attachments;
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
            if (attachments) found->attachments = *attachments;
            found->updatedAtUtc = now;
            if (savedId) assignedId = found->id;
        }
        if (!Persist(candidate))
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
        if (count == 0 || !Persist(candidate))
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
    creations_.clear(); baselineBytes_.clear(); baselineExists_ = false;
    error_.clear();
}

bool MemoService::Persist(const std::vector<MemoItem>& candidate, const LocalCreateReceipt* append) noexcept
{
    lastSaveOutcome_ = LocalStoreSaveOutcome::Failed;
    try
    {
        auto receipts = creations_;
        if (append) receipts.push_back(*append);
        LocalCreationStorage::Reconcile(receipts, candidate);
        lastSaveOutcome_ = MemoStore::SaveDocument(path_, candidate, receipts,
            baselineBytes_, baselineExists_, &baselineBytes_);
        if (lastSaveOutcome_ != LocalStoreSaveOutcome::Saved)
        {
            if (lastSaveOutcome_ == LocalStoreSaveOutcome::Conflict) writable_ = false;
            return false;
        }
        creations_.swap(receipts); baselineExists_ = true;
        return true;
    }
    catch (...) { return false; }
}

LocalCreateResult MemoService::QueryIdempotentCreate(std::wstring_view operationId,
    std::wstring_view resultId, std::wstring_view text) noexcept
{
    try
    {
        LocalCreateResult result;
        if (!initialized_ || stopped_) { result.message = L"备忘服务尚未可用或已经停止，结果未知。"; return result; }
        if (!LocalCreationStorage::ValidId(operationId) || !LocalCreationStorage::ValidId(resultId) || !IsValidMemoText(text))
        { result.outcome = LocalCreateOutcome::NotCreated; result.message = L"操作身份或备忘内容无效，未创建。"; return result; }
        const auto document = MemoStore::LoadDocument(path_);
        return LocalCreationStorage::Query(document.creations, document.items, operationId, resultId, text);
    }
    catch (...) { return {}; }
}

LocalCreateResult MemoService::CreateIdempotent(std::wstring_view operationId,
    std::wstring_view resultId, std::wstring_view text) noexcept
{
    try
    {
        auto result = QueryIdempotentCreate(operationId, resultId, text);
        if (result.outcome != LocalCreateOutcome::NotCreated) return result;
        if (!CanWrite() || stopped_)
        { result.outcome = LocalCreateOutcome::Unknown; result.message = L"备忘存档当前不可写，未自动重建或覆盖结果。"; return result; }
        if (!LocalCreationStorage::ValidId(operationId) || !LocalCreationStorage::ValidId(resultId)
            || !IsValidMemoText(text) || items_.size() >= MaximumMemoItems || creations_.size() >= MaximumLocalCreateOperations)
        { result.outcome = LocalCreateOutcome::NotCreated; result.message = L"备忘内容、身份或数量超出范围，未创建。"; return result; }
        // A latest-disk query can find no receipt after external file loss.
        // Check the accepted baseline before duplicating any cached identity.
        const auto current = LocalCreationStorage::Read(path_);
        if (current.exists != baselineExists_ || current.bytes != baselineBytes_)
        {
            writable_ = false;
            result.outcome = LocalCreateOutcome::Conflict;
            result.message = L"备忘存档已在外部改变或丢失，当前创建未执行；请核查原结果。";
            return result;
        }
        const auto now = CreateLongTermMemoryUtcTimestamp();
        LocalCreateReceipt receipt{std::wstring(operationId), std::wstring(resultId),
            LocalCreationStorage::ContentHash(text), now, LocalCreateReceiptState::Intact};
        auto candidate = items_;
        candidate.insert(candidate.begin(), MemoItem{std::wstring(resultId), std::wstring(text), now, now});
        result.resultId = resultId; result.createdAtUtc = now; result.updatedAtUtc = now;
        result.createdAtFileTime = LocalCreationStorage::FileTime(now);
        result.versionToken = LocalCreationStorage::SourceVersion(now, text);
        result.outcome = LocalCreateOutcome::Created; result.message = L"备忘及其稳定创建登记已一并保存。";
        if (!Persist(candidate, &receipt))
        {
            result.outcome = lastSaveOutcome_ == LocalStoreSaveOutcome::Conflict
                ? LocalCreateOutcome::Conflict : LocalCreateOutcome::Unknown;
            result.message = L"备忘保存未确认或存档已变更；请核查结果，未发布或自动重建。";
            return result;
        }
        items_.swap(candidate); error_.clear();
        return result;
    }
    catch (...) { return {}; }
}
