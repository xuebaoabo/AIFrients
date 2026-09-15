#pragma once

#include "todo/TodoItem.h"
#include <filesystem>
#include <vector>

enum class TodoCopyOutcome { Failed, Created, AlreadyExists };

// UI-thread service. All mutations persist a candidate before publishing it.
class TodoService final
{
public:
    void Initialize(const std::filesystem::path& path) noexcept;
    [[nodiscard]] bool Save(std::wstring_view id, std::wstring_view text) noexcept;
    [[nodiscard]] bool Delete(std::wstring_view id) noexcept;
    [[nodiscard]] bool SetCompleted(std::wstring_view id, bool completed) noexcept;
    [[nodiscard]] TodoCopyOutcome CopyFromMemo(std::wstring_view memoId, std::wstring_view text) noexcept;
    [[nodiscard]] const TodoItem* FindSourceMemo(std::wstring_view memoId) const noexcept;
    void StopAndClear() noexcept;
    [[nodiscard]] const std::vector<TodoItem>& Items() const noexcept { return items_; }
    [[nodiscard]] const std::wstring& Error() const noexcept { return error_; }
    [[nodiscard]] bool CanWrite() const noexcept { return initialized_ && writable_; }
    [[nodiscard]] bool IsStopped() const noexcept { return stopped_; }

private:
    [[nodiscard]] bool Add(std::wstring_view text, std::wstring_view sourceMemoId) noexcept;
    [[nodiscard]] bool ValidateText(std::wstring_view text) noexcept;
    std::filesystem::path path_;
    std::vector<TodoItem> items_;
    std::wstring error_;
    bool initialized_ = false, writable_ = false, stopped_ = false;
};
