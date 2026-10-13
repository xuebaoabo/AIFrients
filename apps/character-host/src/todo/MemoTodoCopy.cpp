#include "todo/MemoTodoCopy.h"
#include <algorithm>

MemoTodoCopyResult CopyMemoToTodo(MemoService& memos, TodoService& todos,
    std::wstring_view memoId, std::wstring_view text) noexcept
{
    MemoTodoCopyResult result;
    try
    {
        result.memoId = memoId;
        // A broken/disabled destination never causes an implicit memo write.
        if (!todos.CanWrite())
        {
            result.message = todos.Error().empty() ? L"待办暂时不可写，备忘录和输入保持原样。" : todos.Error();
            return result;
        }
        if (!memos.CanWrite())
        {
            result.message = memos.Error().empty() ? L"备忘录暂时不可写，输入仍保留。" : memos.Error();
            return result;
        }
        if (todos.FindSourceMemo(memoId))
        {
            result.success = true;
            result.message = L"已有关联待办，未重复创建或覆盖。备忘录草稿仍保留；可从菜单打开待办。";
            return result;
        }
        if (todos.Items().size() >= MaximumTodoItems)
        {
            result.message = L"待办已达到 1000 条上限。请先删除不再需要的待办；备忘录和输入保持原样。";
            return result;
        }
        // Callers may pass a view into a memo item; retain the text before a
        // successful save replaces that service's vector.
        const std::wstring copiedText(text);
        const auto& items = memos.Items();
        const auto saved = std::find_if(items.begin(), items.end(),
            [memoId](const auto& item) { return item.id == memoId; });
        if (saved == items.end() || saved->text != copiedText)
        {
            if (!memos.Save(memoId, copiedText, &result.memoId))
            {
                result.message = memos.Error();
                return result;
            }
        }
        result.memoSaved = true;
        const auto current = std::find_if(memos.Items().begin(),memos.Items().end(),[&](const auto& item) { return item.id == result.memoId; });
        const auto copied = todos.CopyFromMemo(result.memoId, copiedText,
            current == memos.Items().end() ? nullptr : &current->attachments);
        result.success = copied != TodoCopyOutcome::Failed;
        result.message = result.success
            ? L"已存为待办，原备忘录已保留。可从菜单打开待办。"
            : L"备忘录已保存，待办未保存。输入仍保留，重试不会重复新增备忘录。\n" + todos.Error();
    }
    catch (...)
    {
        result.message = result.memoSaved
            ? L"备忘录已保存，待办转换未完成；输入仍保留，请重试。"
            : L"转换未完成，输入仍保留，请重试。";
    }
    return result;
}
