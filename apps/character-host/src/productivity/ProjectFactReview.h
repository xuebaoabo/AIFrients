#pragma once

#include "productivity/ProjectSpaceSource.h"

#include <span>

enum class ProjectFactRowKind { Source, Decision };
enum class ProjectFactSourceState
{
    Current, Changed, Missing, Replaced, Unreadable, Unlinked, Handwritten, HistoricalVersion
};

struct ProjectFactRow final
{
    ProjectFactRowKind kind = ProjectFactRowKind::Source;
    std::wstring id;
    std::wstring label;
    // A source row contains only the current body of a still-associated exact
    // identity. A decision row contains the user's own saved decision text.
    // It never contains the referenced source body or an old source copy.
    std::wstring body;
    std::optional<ProjectSourceReference> sourceRef;
    std::optional<ProjectSourceReference> currentRef;
    ProjectFactSourceState sourceState = ProjectFactSourceState::Unreadable;
    std::optional<bool> todoCompleted;
    std::optional<ProjectDecisionStatus> decisionStatus;
    bool canOpenSource = false;
    bool canUseForPlan = false;
};

struct ProjectFactCounts final
{
    std::size_t linkedSources = 0;
    std::size_t memosAvailable = 0;
    std::size_t todosCompleted = 0;
    std::size_t todosPending = 0;
    std::size_t remindersPending = 0;
    std::size_t sourcesChanged = 0;
    std::size_t sourcesMissing = 0;
    std::size_t sourcesReplaced = 0;
    std::size_t sourcesUnreadable = 0;
    std::size_t decisionsCurrent = 0;
    std::size_t decisionsSuperseded = 0;
    std::size_t decisionsHistorical = 0;
    std::size_t decisionsUnlinked = 0;
    std::size_t decisionsUnavailable = 0;
};

struct ProjectFactReview final
{
    ProjectSpaceRecord project;
    std::vector<ProjectFactRow> rows;
    ProjectFactCounts counts;
    std::wstring summary;
    // Only exact current association versions are eligible. UI still requires
    // explicit user selection before handing a new unsaved preview to X-C.
    std::vector<ProjectSourceReference> planSources;
    bool sourceReadFailed = false;
};

// Pure, transient view. It performs no I/O, writes, model requests, time-window
// inference, memory creation, or plan execution. Unassociated source bodies
// are never inspected. Source read failure excludes all cached source bodies.
[[nodiscard]] ProjectFactReview BuildProjectFactReview(const ProjectSpaceRecord& project,
    std::span<const ProjectSpaceSource> latestSources, bool sourceReadFailed = false);
