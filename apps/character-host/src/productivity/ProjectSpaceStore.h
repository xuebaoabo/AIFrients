#pragma once

#include "productivity/ProductivityService.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

enum class ProjectStatus { Active, Completed, Archived };
enum class ProjectDecisionStatus { Current, Superseded };

// A reference retains the selected identity and version, never source text.
struct ProjectSourceReference final
{
    ProductivityKey key;
    std::uint64_t createdAt = 0;
    std::wstring versionToken;
    bool operator==(const ProjectSourceReference&) const = default;
};

struct ProjectDecision final
{
    std::wstring id;
    std::wstring text;
    ProjectDecisionStatus status = ProjectDecisionStatus::Current;
    std::optional<ProjectSourceReference> source;
    bool operator==(const ProjectDecision&) const = default;
};

struct ProjectSpaceRecord final
{
    std::wstring id;
    std::wstring name;
    std::wstring goal;
    ProjectStatus status = ProjectStatus::Active;
    std::uint64_t revision = 1;
    std::vector<ProjectSourceReference> sources;
    std::vector<ProjectDecision> decisions;
    bool operator==(const ProjectSpaceRecord&) const = default;
};

enum class ProjectStoreError
{
    None, NotInitialized, Stopped, InvalidInput, CorruptData, IoFailure, Conflict
};

// UI-thread store. Mutations publish only after durable local replacement.
// Exact-byte checks detect external changes; Reload explicitly adopts them.
class ProjectSpaceStore final
{
public:
    void Initialize(const std::filesystem::path& path) noexcept;
    [[nodiscard]] const std::vector<ProjectSpaceRecord>& Projects() const noexcept { return projects_; }
    [[nodiscard]] const ProjectSpaceRecord* Find(std::wstring_view id) const noexcept;
    [[nodiscard]] bool CanWrite() const noexcept { return initialized_ && writable_ && !stopped_; }
    [[nodiscard]] const std::wstring& Error() const noexcept { return errorMessage_; }
    [[nodiscard]] ProjectStoreError ErrorCode() const noexcept { return errorCode_; }
    [[nodiscard]] const std::filesystem::path& Path() const noexcept { return path_; }
    [[nodiscard]] std::optional<std::wstring> Create(std::wstring_view name, std::wstring_view goal) noexcept;
    // candidate.id/revision must match expected. The store increments revision.
    [[nodiscard]] bool Commit(const ProjectSpaceRecord& candidate,
        const ProjectSpaceRecord& expected) noexcept;
    [[nodiscard]] bool Remove(std::wstring_view id, const ProjectSpaceRecord& expected) noexcept;
    // Only the immediately preceding successful change is reversible, once.
    // Undo is session-local and still checks the exact durable after snapshot.
    // Restored projects receive a fresh revision to reject stale UI snapshots.
    // Restored projects receive a fresh revision to reject stale UI snapshots.
    [[nodiscard]] bool Undo() noexcept;
    [[nodiscard]] bool CanUndo() const noexcept { return CanWrite() && undo_.has_value(); }
    [[nodiscard]] bool Reload() noexcept;
    void Stop() noexcept;
    [[nodiscard]] static std::wstring NewDecisionId() noexcept;

private:
    struct UndoState final
    {
        std::vector<ProjectSpaceRecord> before;
        std::vector<ProjectSpaceRecord> after;
    };
    [[nodiscard]] bool Publish(std::vector<ProjectSpaceRecord> candidate, bool recordUndo) noexcept;
    void SetError(ProjectStoreError error) noexcept;
    std::filesystem::path path_;
    std::vector<ProjectSpaceRecord> projects_;
    std::string baselineBytes_;
    std::optional<UndoState> undo_;
    std::wstring errorMessage_;
    ProjectStoreError errorCode_ = ProjectStoreError::NotInitialized;
    bool baselineExists_ = false;
    bool initialized_ = false;
    bool writable_ = false;
    bool stopped_ = false;
};
