#include "todo/TodoService.h"
#include "todo/TodoStore.h"
#include "memo/LocalCreationStorage.h"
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
    try
    {
        path_ = path; auto document = TodoStore::LoadDocument(path_);
        items_.swap(document.items); creations_.swap(document.creations);
        baselineBytes_.swap(document.baselineBytes); baselineExists_ = document.baselineExists;
        writable_ = true;
    }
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

bool TodoService::Add(std::wstring_view text, std::wstring_view sourceMemoId,
    const std::vector<LocalAttachment>* attachments) noexcept
{
    if (attachments && !ValidLocalAttachments(*attachments)) { error_ = L"附件信息不支持，原记录保持。"; return false; }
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
        if (attachments) candidate.front().attachments = *attachments;
        if (!Persist(candidate)) throw std::runtime_error("Todo save failed");
        items_.swap(candidate); error_.clear(); return true;
    }
    catch (...)
    {
        error_ = L"待办保存失败，原数据和输入已保留。请检查目录权限、磁盘空间后重试。";
        return false;
    }
}

bool TodoService::Save(std::wstring_view id, std::wstring_view text,
    const std::vector<LocalAttachment>* attachments) noexcept
{
    if (attachments && !ValidLocalAttachments(*attachments)) { error_ = L"附件信息不支持，原记录保持。"; return false; }
    if (id.empty()) return Add(text, {}, attachments);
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
        if (attachments) found->attachments = *attachments;
        found->updatedAtUtc = CreateLongTermMemoryUtcTimestamp();
        if (!Persist(candidate)) throw std::runtime_error("Todo save failed");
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
            || !Persist(candidate)) throw std::runtime_error("Todo delete failed");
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
        if (!Persist(candidate)) throw std::runtime_error("Todo completion save failed");
        // Stable row order prevents completion from moving the editor/scroll target.
        items_.swap(candidate); error_.clear(); return true;
    }
    catch (...)
    {
        error_ = L"状态保存失败，待办仍保留原状态，请检查目录权限、磁盘空间后重试。";
        return false;
    }
}

TodoBatchOutcome TodoService::SetCompletedBatch(const std::vector<TodoItem>& expected,
    bool completed, std::vector<TodoItem>* savedSnapshot) noexcept
{
    const auto reject = [this](TodoBatchOutcome outcome, const wchar_t* message) noexcept
    {
        // Reporting an allocation failure must not throw from this boundary.
        try { error_ = message; } catch (...) {}
        return outcome;
    };
    if (!CanWrite() || stopped_)
    {
        if (error_.empty())
            return reject(TodoBatchOutcome::Failed, L"待办当前不可写，批量状态未改变。请修复存档后重试。");
        return TodoBatchOutcome::Failed;
    }
    if (expected.empty()) { error_.clear(); return TodoBatchOutcome::Empty; }
    constexpr const wchar_t* conflict = L"待办已在确认后修改、删除或改变状态，本次批量操作未执行。请查看最新列表后重试。";
    try
    {
        if (expected.size() > items_.size()) return reject(TodoBatchOutcome::Conflict, conflict);
        std::vector<std::size_t> indices;
        indices.reserve(expected.size());
        for (const auto& snapshot : expected)
        {
            const auto found = std::find_if(items_.begin(), items_.end(),
                [&snapshot](const auto& item) { return item.id == snapshot.id; });
            if (found == items_.end() || snapshot.completed == completed
                || found->text != snapshot.text || found->createdAtUtc != snapshot.createdAtUtc
                || found->updatedAtUtc != snapshot.updatedAtUtc || found->completed != snapshot.completed
                || found->completedAtUtc != snapshot.completedAtUtc || found->sourceMemoId != snapshot.sourceMemoId
                || found->attachments != snapshot.attachments)
                return reject(TodoBatchOutcome::Conflict, conflict);
            const auto index = static_cast<std::size_t>(found - items_.begin());
            if (std::find(indices.begin(), indices.end(), index) != indices.end())
                return reject(TodoBatchOutcome::Conflict, conflict);
            indices.push_back(index);
        }
        auto candidate = items_;
        const auto now = CreateLongTermMemoryUtcTimestamp();
        std::vector<TodoItem> postSnapshot;
        if (savedSnapshot) postSnapshot.reserve(indices.size());
        for (const auto index : indices)
        {
            auto& item = candidate[index];
            item.completed = completed;
            item.updatedAtUtc = now;
            item.completedAtUtc = completed ? now : std::string{};
            if (savedSnapshot) postSnapshot.push_back(item);
        }
        // Allocate the complete returned records before IO. Everything after a
        // successful save is nonthrowing, including an aliased output vector.
        if (!Persist(candidate))
            return reject(TodoBatchOutcome::Failed, L"批量状态保存失败，所有待办仍保留原状态。请检查目录权限、磁盘空间后重试。");
        items_.swap(candidate);
        if (savedSnapshot) savedSnapshot->swap(postSnapshot);
        error_.clear();
        return TodoBatchOutcome::Applied;
    }
    catch (...)
    {
        return reject(TodoBatchOutcome::Failed, L"批量操作未完成，所有待办仍保留原状态。请稍后重试。");
    }
}

const TodoItem* TodoService::FindSourceMemo(std::wstring_view memoId) const noexcept
{
    if (memoId.empty()) return nullptr;
    const auto found = std::find_if(items_.begin(), items_.end(),
        [memoId](const auto& item) { return item.sourceMemoId == memoId; });
    return found == items_.end() ? nullptr : &*found;
}

TodoCopyOutcome TodoService::CopyFromMemo(std::wstring_view memoId, std::wstring_view text,
    const std::vector<LocalAttachment>* attachments) noexcept
{
    if (!CanWrite() || memoId.empty()) return TodoCopyOutcome::Failed;
    if (FindSourceMemo(memoId)) { error_.clear(); return TodoCopyOutcome::AlreadyExists; }
    return Add(text, memoId, attachments) ? TodoCopyOutcome::Created : TodoCopyOutcome::Failed;
}

void TodoService::StopAndClear() noexcept
{
    stopped_ = true; writable_ = false; items_.clear(); error_.clear();
    creations_.clear(); baselineBytes_.clear(); baselineExists_ = false;
}

bool TodoService::Persist(const std::vector<TodoItem>& candidate, const LocalCreateReceipt* append) noexcept
{
    lastSaveOutcome_ = LocalStoreSaveOutcome::Failed;
    try
    {
        auto receipts = creations_;
        if (append) receipts.push_back(*append);
        LocalCreationStorage::Reconcile(receipts, candidate);
        lastSaveOutcome_ = TodoStore::SaveDocument(path_, candidate, receipts,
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

LocalCreateResult TodoService::QueryIdempotentCreate(std::wstring_view operationId,
    std::wstring_view resultId, std::wstring_view text) noexcept
{
    try
    {
        LocalCreateResult result;
        if (!initialized_ || stopped_) { result.message = L"待办服务尚未可用或已经停止，结果未知。"; return result; }
        if (!LocalCreationStorage::ValidId(operationId) || !LocalCreationStorage::ValidId(resultId) || !IsValidTodoText(text))
        { result.outcome = LocalCreateOutcome::NotCreated; result.message = L"操作身份或待办内容无效，未创建。"; return result; }
        const auto document = TodoStore::LoadDocument(path_);
        return LocalCreationStorage::Query(document.creations, document.items, operationId, resultId, text);
    }
    catch (...) { return {}; }
}

LocalCreateResult TodoService::CreateIdempotent(std::wstring_view operationId,
    std::wstring_view resultId, std::wstring_view text) noexcept
{
    try
    {
        auto result = QueryIdempotentCreate(operationId, resultId, text);
        if (result.outcome != LocalCreateOutcome::NotCreated) return result;
        if (!CanWrite() || stopped_)
        { result.outcome = LocalCreateOutcome::Unknown; result.message = L"待办存档当前不可写，未自动重建或覆盖结果。"; return result; }
        if (!LocalCreationStorage::ValidId(operationId) || !LocalCreationStorage::ValidId(resultId)
            || !IsValidTodoText(text) || items_.size() >= MaximumTodoItems || creations_.size() >= MaximumLocalCreateOperations)
        { result.outcome = LocalCreateOutcome::NotCreated; result.message = L"待办内容、身份或数量超出范围，未创建。"; return result; }
        // A latest-disk query can find no receipt after external file loss.
        // Check the accepted baseline before duplicating any cached identity.
        const auto current = LocalCreationStorage::Read(path_);
        if (current.exists != baselineExists_ || current.bytes != baselineBytes_)
        {
            writable_ = false;
            result.outcome = LocalCreateOutcome::Conflict;
            result.message = L"待办存档已在外部改变或丢失，当前创建未执行；请核查原结果。";
            return result;
        }
        const auto now = CreateLongTermMemoryUtcTimestamp();
        LocalCreateReceipt receipt{std::wstring(operationId), std::wstring(resultId),
            LocalCreationStorage::ContentHash(text), now, LocalCreateReceiptState::Intact};
        auto candidate = items_;
        candidate.insert(candidate.begin(), TodoItem{std::wstring(resultId), std::wstring(text), now, now, false, {}, {}});
        result.resultId = resultId; result.createdAtUtc = now; result.updatedAtUtc = now;
        result.createdAtFileTime = LocalCreationStorage::FileTime(now);
        result.versionToken = LocalCreationStorage::SourceVersion(now, text, true);
        result.outcome = LocalCreateOutcome::Created; result.message = L"待办及其稳定创建登记已一并保存。";
        if (!Persist(candidate, &receipt))
        {
            result.outcome = lastSaveOutcome_ == LocalStoreSaveOutcome::Conflict
                ? LocalCreateOutcome::Conflict : LocalCreateOutcome::Unknown;
            result.message = L"待办保存未确认或存档已变更；请核查结果，未发布或自动重建。";
            return result;
        }
        items_.swap(candidate); error_.clear();
        return result;
    }
    catch (...) { return {}; }
}
