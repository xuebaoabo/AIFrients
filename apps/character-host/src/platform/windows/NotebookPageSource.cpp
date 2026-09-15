#include "platform/windows/NotebookPageSource.h"

bool NotebookPageSource::CanWrite() const noexcept { return todo_ ? todo_->CanWrite() : memo_->CanWrite(); }
const std::wstring& NotebookPageSource::Error() const noexcept { return todo_ ? todo_->Error() : memo_->Error(); }
std::size_t NotebookPageSource::Count() const noexcept { return todo_ ? todo_->Items().size() : memo_->Items().size(); }

NotebookRowView NotebookPageSource::At(std::size_t index) const noexcept
{
    if (todo_)
    {
        const auto& item = todo_->Items()[index];
        return {item.id, item.text, item.updatedAtUtc, item.completed};
    }
    const auto& item = memo_->Items()[index];
    return {item.id, item.text, item.updatedAtUtc, false};
}

int NotebookPageSource::Find(std::wstring_view id) const noexcept
{
    for (std::size_t i = 0; i < Count(); ++i)
        if (At(i).id == id) return static_cast<int>(i);
    return -1;
}

bool NotebookPageSource::Save(std::wstring_view id, std::wstring_view text) noexcept
{
    return todo_ ? todo_->Save(id, text) : memo_->Save(id, text);
}

bool NotebookPageSource::Delete(std::wstring_view id) noexcept { return todo_ ? todo_->Delete(id) : memo_->Delete(id); }
bool NotebookPageSource::SetCompleted(std::wstring_view id, bool completed) noexcept
{
    return todo_ && todo_->SetCompleted(id, completed);
}
void NotebookPageSource::StopAndClear() noexcept { if (todo_) todo_->StopAndClear(); else memo_->StopAndClear(); }
