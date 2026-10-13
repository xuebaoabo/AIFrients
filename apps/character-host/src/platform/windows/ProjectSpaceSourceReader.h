#pragma once

#include "platform/windows/LocalAppDataPaths.h"
#include "productivity/ProjectSpaceSource.h"

#include <span>

// Read only the three explicitly supplied business-store paths. Missing files
// are empty; invalid/unreadable stores throw so references cannot look current.
[[nodiscard]] std::vector<ProjectSpaceSource> ReadProjectSpaceSources(
    const AIFriendsAppDataLayout& layout);

// Loads only business kinds required by these explicit references. Existing
// JSON files are whole-store formats and still require full format validation;
// only selected identities' bodies are projected. Same-key replacement returns
// metadata with empty text/version, never its new unrelated body or status.
[[nodiscard]] std::vector<ProjectSpaceSource> ReadProjectSpaceSources(
    const AIFriendsAppDataLayout& layout, std::span<const ProjectSourceReference> references);

// The same projection is used for a loaded file and a live service snapshot.
// Invalid identities, fields, or unavailable version fingerprints throw.
[[nodiscard]] ProjectSpaceSource MakeProjectSpaceSource(const MemoItem& item);
[[nodiscard]] ProjectSpaceSource MakeProjectSpaceSource(const TodoItem& item);
[[nodiscard]] ProjectSpaceSource MakeProjectSpaceSource(const ReminderItem& item);

// Compare every record and field, independently of list order. This is a
// read-only entry check before opening an existing whole-store editor, not a
// lock against another writer after that editor has opened.
[[nodiscard]] bool ProjectSourceSnapshotMatches(const std::filesystem::path& path,
    const std::vector<MemoItem>& snapshot) noexcept;
[[nodiscard]] bool ProjectSourceSnapshotMatches(const std::filesystem::path& path,
    const std::vector<TodoItem>& snapshot) noexcept;
[[nodiscard]] bool ProjectSourceSnapshotMatches(const std::filesystem::path& path,
    const std::vector<ReminderItem>& snapshot) noexcept;

[[nodiscard]] inline bool ProjectSourceSnapshotMatches(const AIFriendsAppDataLayout& layout,
    const MemoService& memos, const TodoService& todos, const ReminderService& reminders,
    ProductivityKind kind) noexcept
{
    try
    {
        switch (kind)
        {
        case ProductivityKind::Memo:
            return memos.CanWrite() && ProjectSourceSnapshotMatches(layout.memosPath, memos.Items());
        case ProductivityKind::Todo:
            return todos.CanWrite() && ProjectSourceSnapshotMatches(layout.todosPath, todos.Items());
        case ProductivityKind::Reminder:
            if (const auto status = reminders.GetLastLoadStatus();
                status != StoreLoadStatus::Missing && status != StoreLoadStatus::Loaded) return false;
            return ProjectSourceSnapshotMatches(layout.remindersPath, reminders.GetPendingSnapshot());
        }
    }
    catch (...) {}
    return false;
}
