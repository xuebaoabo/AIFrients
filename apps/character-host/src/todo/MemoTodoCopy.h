#pragma once

#include "memo/MemoService.h"
#include "todo/TodoService.h"

struct MemoTodoCopyResult final
{
    bool success = false;
    bool memoSaved = false;
    std::wstring memoId;
    std::wstring message;
};

// Two explicit commits: preserve/save the memo first, then create its todo.
// A todo failure returns the durable memo ID so retry never creates another memo.
[[nodiscard]] MemoTodoCopyResult CopyMemoToTodo(MemoService& memos, TodoService& todos,
    std::wstring_view memoId, std::wstring_view text) noexcept;
