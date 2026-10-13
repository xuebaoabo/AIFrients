#pragma once

#include "todo/TodoItem.h"
#include "productivity/LocalCreateOperation.h"
#include <filesystem>
#include <vector>

enum class TodoCopyOutcome { Failed, Created, AlreadyExists };
enum class TodoBatchOutcome { Applied, Empty, Conflict, Failed };

// UI-thread service. All mutations persist a candidate before publishing it.
class TodoService final
{
public:
    void Initialize(const std::filesystem::path& path) noexcept;
    [[nodiscard]] bool Save(std::wstring_view id, std::wstring_view text,
        const std::vector<LocalAttachment>* attachments = nullptr) noexcept;
    [[nodiscard]] bool Delete(std::wstring_view id) noexcept;
    [[nodiscard]] LocalCreateResult CreateIdempotent(std::wstring_view operationId,
        std::wstring_view resultId, std::wstring_view text) noexcept;
    [[nodiscard]] LocalCreateResult QueryIdempotentCreate(std::wstring_view operationId,
        std::wstring_view resultId, std::wstring_view text) noexcept;
    [[nodiscard]] bool SetCompleted(std::wstring_view id, bool completed) noexcept;
    // Compare all fields of the exact confirmation snapshot, then save once.
    // The optional post-save snapshot supports one equally guarded reversal;
    // it is untouched for Empty, Conflict or Failed, and may alias expected.
    [[nodiscard]] TodoBatchOutcome SetCompletedBatch(const std::vector<TodoItem>& expected,
        bool completed, std::vector<TodoItem>* savedSnapshot = nullptr) noexcept;
    [[nodiscard]] TodoCopyOutcome CopyFromMemo(std::wstring_view memoId, std::wstring_view text,
        const std::vector<LocalAttachment>* attachments = nullptr) noexcept;
    [[nodiscard]] const TodoItem* FindSourceMemo(std::wstring_view memoId) const noexcept;
    void StopAndClear() noexcept;
    [[nodiscard]] const std::vector<TodoItem>& Items() const noexcept { return items_; }
    [[nodiscard]] const std::wstring& Error() const noexcept { return error_; }
    [[nodiscard]] bool CanWrite() const noexcept { return initialized_ && writable_; }
    [[nodiscard]] bool IsStopped() const noexcept { return stopped_; }

private:
    [[nodiscard]] bool Persist(const std::vector<TodoItem>& candidate,
        const LocalCreateReceipt* append = nullptr) noexcept;
    [[nodiscard]] bool Add(std::wstring_view text, std::wstring_view sourceMemoId,
        const std::vector<LocalAttachment>* attachments = nullptr) noexcept;
    [[nodiscard]] bool ValidateText(std::wstring_view text) noexcept;
    std::filesystem::path path_;
    std::vector<TodoItem> items_;
    std::wstring error_;
    std::vector<LocalCreateReceipt> creations_;
    std::string baselineBytes_;
    bool baselineExists_ = false;
    LocalStoreSaveOutcome lastSaveOutcome_ = LocalStoreSaveOutcome::Failed;
    bool initialized_ = false, writable_ = false, stopped_ = false;
};
