#pragma once

#include "memo/MemoService.h"
#include "todo/TodoService.h"

static_assert(MaximumTodoCharacters == MaximumMemoCharacters,
    "The shared native editor requires matching text limits");

struct NotebookRowView final
{
    const std::wstring& id;
    const std::wstring& text;
    const std::string& updatedAtUtc;
    bool completed = false;
    const std::string& createdAtUtc = updatedAtUtc;
    const std::vector<LocalAttachment>* attachments = nullptr;
};

enum class NotebookFilter { All, Pending, Completed };
enum class NotebookSort { RecentlyUpdated, OldestUpdated, RecentlyCreated, OldestCreated };
// Shared by local notebook and reminder search. Space-separated terms must all
// match, independent of case; searching never changes the stored body.
[[nodiscard]] bool MatchesNotebookQuery(std::wstring_view text, std::wstring_view query) noexcept;
[[nodiscard]] std::wstring ToNotebookEditorText(std::wstring_view text);
// Native EDIT displays CRLF. Store each displayed line break once, preserving
// the existing 2000 UTF-16-unit service limit rather than counting its CR twice.
[[nodiscard]] std::wstring ToNotebookStorageText(std::wstring_view text);
[[nodiscard]] std::size_t NotebookEditorStorageLength(std::wstring_view text) noexcept;
[[nodiscard]] bool IsValidNotebookEditorText(std::wstring_view text) noexcept;

// Presentation adapter for the two notebook pages only. The memo and todo
// services retain independent records, persistence and write-failure behavior.
class NotebookPageSource final
{
public:
    explicit NotebookPageSource(MemoService& service) noexcept : memo_(&service) {}
    explicit NotebookPageSource(TodoService& service) noexcept : todo_(&service) {}
    [[nodiscard]] bool IsTodo() const noexcept { return todo_ != nullptr; }
    [[nodiscard]] bool CanWrite() const noexcept;
    [[nodiscard]] const std::wstring& Error() const noexcept;
    [[nodiscard]] std::size_t Count() const noexcept;
    [[nodiscard]] NotebookRowView At(std::size_t index) const noexcept;
    [[nodiscard]] int Find(std::wstring_view id) const noexcept;
    [[nodiscard]] std::vector<std::wstring> View(std::wstring_view query, NotebookFilter filter,
        NotebookSort sort = NotebookSort::RecentlyUpdated) const;
    [[nodiscard]] bool Save(std::wstring_view id, std::wstring_view text, std::wstring* savedId = nullptr,
        const std::vector<LocalAttachment>* attachments = nullptr) noexcept;
    [[nodiscard]] bool Delete(std::wstring_view id) noexcept;
    [[nodiscard]] bool SetCompleted(std::wstring_view id, bool completed) noexcept;
    [[nodiscard]] std::vector<TodoItem> PendingSnapshot(const std::vector<std::wstring>& visibleIds) const;
    [[nodiscard]] TodoBatchOutcome SetCompletedBatch(const std::vector<TodoItem>& expected,
        bool completed, std::vector<TodoItem>* savedSnapshot = nullptr) noexcept;
    void StopAndClear() noexcept;
private:
    MemoService* memo_ = nullptr;
    TodoService* todo_ = nullptr;
};
