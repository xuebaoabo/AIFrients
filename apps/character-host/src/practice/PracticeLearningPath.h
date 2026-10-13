#pragma once

#include "practice/PracticeReviewItem.h"

#include <array>

enum class PracticeLearningPathStatus { Active, Paused, Stopped };
enum class PracticeLearningStageStatus { Scheduled, Skipped };
enum class PracticeLearningCompleteOutcome { Created, Existing, Failed };

// References contain identities and a SHA-256 of the immutable original, never
// another copy of source text, model replies or saved answers.
struct PracticeLearningItemReference final
{
    std::wstring itemId, sourceId;
    std::string addedAtUtc, sourceVersion;
    bool operator==(const PracticeLearningItemReference&) const = default;
};
struct PracticeLearningStage final
{
    std::wstring id, title;
    std::string localDate;
    std::vector<PracticeLearningItemReference> items;
    PracticeLearningStageStatus status = PracticeLearningStageStatus::Scheduled;
    std::wstring skipReason;
    bool operator==(const PracticeLearningStage&) const = default;
};
struct PracticeLearningPathVersion final
{
    std::uint64_t goalRevision = 1;
    std::wstring goalScenario;
    int minutesPerSession = 15;
    std::vector<PracticeLearningStage> stages;
    bool operator==(const PracticeLearningPathVersion&) const = default;
};
struct PracticeLearningReceipt final
{
    std::wstring operationId, stageId, attemptId;
    std::uint64_t goalRevision = 1;
    PracticeLearningItemReference item;
    std::uint64_t expectedPathRevision = 1, expectedItemRevision = 1;
    std::string requestVersion;
    std::string localDate, atUtc;
    bool operator==(const PracticeLearningReceipt&) const = default;
};
struct PracticeLearningPath final
{
    std::wstring id;
    // revision changes on every mutation; goalRevision only on plan edits.
    std::uint64_t revision = 1, goalRevision = 1;
    PracticeLanguage language = PracticeLanguage::English;
    std::wstring goalScenario;
    int minutesPerSession = 15; // User's planned budget, not measured time.
    PracticeLearningPathStatus status = PracticeLearningPathStatus::Active;
    std::vector<PracticeLearningStage> stages;
    std::vector<PracticeLearningPathVersion> history;
    std::vector<PracticeLearningReceipt> receipts;
    bool operator==(const PracticeLearningPath&) const = default;
};
struct PracticeLearningPathCreateResult final
{
    bool succeeded = false;
    std::wstring id;
};
struct PracticeLearningBoundReviewRequest final
{
    PracticeLearningPath expectedPath;
    std::wstring stageId, operationId, itemId;
    std::uint64_t expectedItemRevision = 0;
};
struct PracticeLearningCompleteResult final
{
    PracticeLearningCompleteOutcome outcome = PracticeLearningCompleteOutcome::Failed;
    std::wstring attemptId;
    [[nodiscard]] bool IsSuccess() const noexcept
    { return outcome == PracticeLearningCompleteOutcome::Created || outcome == PracticeLearningCompleteOutcome::Existing; }
};
struct PracticeLearningStageProgress final
{
    std::size_t required = 0, answered = 0, evidenceMissing = 0;
    bool skipped = false;
    [[nodiscard]] bool IsComplete() const noexcept
    { return !skipped && required != 0 && answered == required && evidenceMissing == 0; }
};
struct PracticeLearningDueStage final
{
    std::wstring pathId, stageId;
    bool overdue = false;
    PracticeLearningStageProgress progress;
};
struct PracticeLearningDayStatistics final
{
    std::string localDate;
    std::size_t attempts = 0, answered = 0, selfOnly = 0, partial = 0;
};
struct PracticeLearningStatistics final
{
    std::size_t attempts = 0, answered = 0, selfOnly = 0, partial = 0;
    std::size_t ruleChecked = 0, ruleCorrect = 0, ruleIncorrect = 0;
    std::size_t withHint = 0, revealed = 0, evidenceMissing = 0;
    std::array<std::size_t, 3> ratings{}, sourceKinds{}, collections{};
    std::vector<PracticeLearningDayStatistics> days;
};

inline constexpr std::size_t MaximumPracticeLearningPaths = 32;
inline constexpr std::size_t MaximumPracticeLearningStages = 64;
inline constexpr std::size_t MaximumPracticeLearningStageItems = 64;
inline constexpr std::size_t MaximumPracticeLearningHistory = 64;
inline constexpr std::size_t MaximumPracticeLearningReceipts = 2048;

[[nodiscard]] std::optional<PracticeLearningItemReference> MakePracticeLearningItemReference(
    const PracticeReviewItem& item) noexcept;
[[nodiscard]] bool IsCompletePracticeLearningAnswer(const PracticeReviewCandidate& candidate,
    const PracticeReviewDraft& answer) noexcept;
[[nodiscard]] PracticeLearningStageProgress GetPracticeLearningStageProgress(
    const PracticeLearningPath& path, const PracticeLearningStage& stage,
    const std::vector<PracticeReviewItem>& items);
// Counts actual retained attempts, not views, drafts, plan budgets or inferred
// ability. A path filter counts distinct referenced attempts, including history.
[[nodiscard]] PracticeLearningStatistics BuildPracticeLearningStatistics(
    const std::vector<PracticeReviewItem>& items, const std::vector<PracticeLearningPath>& paths,
    PracticeLanguage language, std::string_view fromLocalDate, std::string_view toLocalDate,
    std::wstring_view pathId = {});
