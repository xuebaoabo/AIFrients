#include "platform/windows/NotebookPageSource.h"

#include <algorithm>
#include <cwctype>

std::wstring ToNotebookEditorText(std::wstring_view text)
{
    std::wstring result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == L'\r' || text[i] == L'\n')
        {
            if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n') ++i;
            result += L"\r\n";
        }
        else result += text[i];
    }
    return result;
}

std::size_t NotebookEditorStorageLength(std::wstring_view text) noexcept
{
    std::size_t length = text.size();
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == L'\r' && i + 1 < text.size() && text[i + 1] == L'\n')
        {
            --length;
            ++i;
        }
    }
    return length;
}

std::wstring ToNotebookStorageText(std::wstring_view text)
{
    std::wstring result;
    result.reserve(NotebookEditorStorageLength(text));
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == L'\r')
        {
            if (i + 1 < text.size() && text[i + 1] == L'\n') ++i;
            result += L'\n';
        }
        else result += text[i];
    }
    return result;
}

bool IsValidNotebookEditorText(std::wstring_view text) noexcept
{
    if (NotebookEditorStorageLength(text) > MaximumMemoCharacters) return false;
    try { return IsValidMemoText(ToNotebookStorageText(text)); }
    catch (...) { return false; }
}

bool MatchesNotebookQuery(std::wstring_view text, std::wstring_view query) noexcept
{
    while (!query.empty())
    {
        while (!query.empty() && (std::iswspace(query.front()) || query.front() == L'\u3000')) query.remove_prefix(1);
        if (query.empty()) break;
        const auto end = query.find_first_of(L" \t\r\n\u3000");
        const auto term = query.substr(0, end);
        const auto found = std::search(text.begin(), text.end(), term.begin(), term.end(),
            [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); });
        if (found == text.end()) return false;
        if (end == std::wstring_view::npos) break;
        query.remove_prefix(end);
    }
    return true;
}

bool NotebookPageSource::CanWrite() const noexcept { return todo_ ? todo_->CanWrite() : memo_->CanWrite(); }
const std::wstring& NotebookPageSource::Error() const noexcept { return todo_ ? todo_->Error() : memo_->Error(); }
std::size_t NotebookPageSource::Count() const noexcept { return todo_ ? todo_->Items().size() : memo_->Items().size(); }

NotebookRowView NotebookPageSource::At(std::size_t index) const noexcept
{
    if (todo_)
    {
        const auto& item = todo_->Items()[index];
        return {item.id, item.text, item.updatedAtUtc, item.completed, item.createdAtUtc, &item.attachments};
    }
    const auto& item = memo_->Items()[index];
    return {item.id, item.text, item.updatedAtUtc, false, item.createdAtUtc, &item.attachments};
}

int NotebookPageSource::Find(std::wstring_view id) const noexcept
{
    for (std::size_t i = 0; i < Count(); ++i)
        if (At(i).id == id) return static_cast<int>(i);
    return -1;
}

std::vector<std::wstring> NotebookPageSource::View(std::wstring_view query, NotebookFilter filter,
    NotebookSort sort) const
{
    std::vector<std::size_t> indices;
    for (std::size_t i = 0; i < Count(); ++i)
    {
        const auto row = At(i);
        if (IsTodo() && ((filter == NotebookFilter::Pending && row.completed)
            || (filter == NotebookFilter::Completed && !row.completed))) continue;
        if (MatchesNotebookQuery(row.text, query)) indices.push_back(i);
    }
    std::stable_sort(indices.begin(), indices.end(), [this, sort](auto a, auto b)
    {
        const auto left = At(a), right = At(b);
        if (IsTodo() && left.completed != right.completed) return !left.completed;
        switch (sort)
        {
        case NotebookSort::OldestUpdated: return left.updatedAtUtc < right.updatedAtUtc;
        case NotebookSort::RecentlyCreated: return left.createdAtUtc > right.createdAtUtc;
        case NotebookSort::OldestCreated: return left.createdAtUtc < right.createdAtUtc;
        default: return left.updatedAtUtc > right.updatedAtUtc;
        }
    });
    std::vector<std::wstring> ids;
    ids.reserve(indices.size());
    for (const auto i : indices) ids.push_back(At(i).id);
    return ids;
}

bool NotebookPageSource::Save(std::wstring_view id, std::wstring_view text, std::wstring* savedId,
    const std::vector<LocalAttachment>* attachments) noexcept
{
    std::wstring target, stored, returnedId;
    try
    {
        // Own views and normalize before any service mutation or file write.
        target = id;
        stored = ToNotebookStorageText(text);
        const int existing = Find(target);
        if (existing >= 0 && ToNotebookStorageText(At(existing).text) == stored)
            stored = At(existing).text; // An unchanged old record keeps its raw line endings.
        if (todo_ && savedId)
        {
            returnedId = target;
            // TodoService creates GUIDs with a 40-wchar buffer. Reserve its
            // returned ID before committing, then swap without allocation.
            if (target.empty()) returnedId.reserve(40);
        }
    }
    catch (...) { return false; }
    if (!todo_) return memo_->Save(target, stored, savedId, attachments);
    if (!todo_->Save(target, stored, attachments)) return false;
    if (savedId)
    {
        if (target.empty()) returnedId.assign(todo_->Items().front().id);
        savedId->swap(returnedId);
    }
    return true;
}

bool NotebookPageSource::Delete(std::wstring_view id) noexcept { return todo_ ? todo_->Delete(id) : memo_->Delete(id); }
bool NotebookPageSource::SetCompleted(std::wstring_view id, bool completed) noexcept
{
    return todo_ && todo_->SetCompleted(id, completed);
}
std::vector<TodoItem> NotebookPageSource::PendingSnapshot(const std::vector<std::wstring>& visibleIds) const
{
    std::vector<TodoItem> snapshot;
    if (!todo_) return snapshot;
    snapshot.reserve(std::min(visibleIds.size(), todo_->Items().size()));
    for (const auto& id : visibleIds)
    {
        const auto found = std::find_if(todo_->Items().begin(), todo_->Items().end(),
            [&id](const auto& item) { return item.id == id; });
        if (found == todo_->Items().end() || found->completed
            || std::any_of(snapshot.begin(), snapshot.end(), [&id](const auto& item) { return item.id == id; })) continue;
        snapshot.push_back(*found);
    }
    return snapshot;
}

TodoBatchOutcome NotebookPageSource::SetCompletedBatch(const std::vector<TodoItem>& expected,
    bool completed, std::vector<TodoItem>* savedSnapshot) noexcept
{
    return todo_ ? todo_->SetCompletedBatch(expected, completed, savedSnapshot) : TodoBatchOutcome::Failed;
}

void NotebookPageSource::StopAndClear() noexcept { if (todo_) todo_->StopAndClear(); else memo_->StopAndClear(); }
