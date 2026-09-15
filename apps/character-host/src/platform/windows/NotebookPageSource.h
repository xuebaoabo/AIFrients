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
};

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
    [[nodiscard]] bool Save(std::wstring_view id, std::wstring_view text) noexcept;
    [[nodiscard]] bool Delete(std::wstring_view id) noexcept;
    [[nodiscard]] bool SetCompleted(std::wstring_view id, bool completed) noexcept;
    void StopAndClear() noexcept;
private:
    MemoService* memo_ = nullptr;
    TodoService* todo_ = nullptr;
};
