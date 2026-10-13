#pragma once

#include "practice/PracticeReviewItem.h"
#include "practice/PracticeLearningPath.h"

#include <filesystem>

enum class PracticeReviewStoreError
{
    None, NotInitialized, Stopped, InvalidInput, CorruptData, IoFailure, Conflict, Capacity, PendingDraft
};
enum class PracticeReviewAddOutcome { Created, Existing, Failed };
struct PracticeReviewAddResult final
{
    PracticeReviewAddOutcome outcome = PracticeReviewAddOutcome::Failed;
    std::wstring id;
};
struct PracticeReviewPendingDraft final
{
    std::wstring itemId;
    std::uint64_t expectedRevision = 0;
    PracticeReviewDraft draft;
};

// One UI-thread owner; durable JSON contains learning records only. Source
// snapshots are immutable. Repeated explicit selection returns Existing and
// never changes original answers, due date, review count or mastery state.
class PracticeReviewStore final
{
public:
    void Initialize(const std::filesystem::path& path) noexcept;
    [[nodiscard]] bool CanWrite() const noexcept { return initialized_ && writable_ && !stopped_; }
    [[nodiscard]] const std::vector<PracticeReviewItem>& Items() const noexcept { return items_; }
    [[nodiscard]] const std::vector<PracticeLearningPath>& Paths() const noexcept { return paths_; }
    [[nodiscard]] const PracticeLearningPath* FindPath(std::wstring_view id) const noexcept;
    [[nodiscard]] const PracticeReviewItem* Find(std::wstring_view id) const noexcept;
    [[nodiscard]] const std::wstring& Error() const noexcept { return error_; }
    [[nodiscard]] PracticeReviewStoreError ErrorCode() const noexcept { return errorCode_; }
    [[nodiscard]] bool IsDirty() const noexcept { return pendingDraft_.has_value(); }
    [[nodiscard]] const std::optional<PracticeReviewPendingDraft>& PendingDraft() const noexcept { return pendingDraft_; }
    [[nodiscard]] const std::filesystem::path& Path() const noexcept { return path_; }
    // First due date is the next local calendar day; users can review early.
    [[nodiscard]] PracticeReviewAddResult Add(const PracticeReviewCandidate& candidate,
        std::string_view todayLocalDate, std::string_view nowUtc) noexcept;
    // Only title/note/collectionKind/status/dueDate/intervalDays are editable. Every
    // immutable source, original answer, attempt and saved draft must match.
    [[nodiscard]] bool Commit(const PracticeReviewItem& candidate, const PracticeReviewItem& expected) noexcept;
    [[nodiscard]] bool Remove(std::wstring_view id, const PracticeReviewItem& expected) noexcept;
    // A failed save keeps one newest valid pending draft for explicit retry.
    // Durable Items remain unchanged until Flush succeeds. Draft saves never
    // append attempts or change schedules. Switch/discard remains explicit.
    [[nodiscard]] bool SaveDraft(std::wstring_view id, std::uint64_t expectedRevision,
        const PracticeReviewDraft& draft) noexcept;
    [[nodiscard]] bool FlushDraft() noexcept;
    void DiscardPendingDraft() noexcept { pendingDraft_.reset(); }
    // Saves actual answer (or explicit self-rating alone), separate local-rule
    // result only for a complete answer, and the user's self-rating,
    // then changes due date atomically. Works only for explicitly Active items.
    // Again=1 day; Uncertain=3 days; Remembered doubles the prior interval,
    // bounded to 3..3650 days. Mastery status is never inferred from this rating.
    [[nodiscard]] bool CompleteReview(std::wstring_view id, std::uint64_t expectedRevision,
        const PracticeReviewDraft& answer, PracticeReviewRating rating,
        std::string_view todayLocalDate, std::string_view nowUtc) noexcept;
    [[nodiscard]] std::vector<std::wstring> Due(std::string_view todayLocalDate,
        PracticeLanguage language) const;
    // Create accepts a manual draft with empty id/history/receipts and stages
    // with canonical stable IDs. All source references must resolve exactly.
    [[nodiscard]] PracticeLearningPathCreateResult CreatePath(const PracticeLearningPath& draft) noexcept;
    // Goal/minutes/stage edits archive the prior plan version; pause/resume do
    // not shift dates or erase progress. Stopped is terminal and retains history.
    [[nodiscard]] bool CommitPath(const PracticeLearningPath& candidate, const PracticeLearningPath& expected) noexcept;
    [[nodiscard]] bool StopPath(std::wstring_view id, const PracticeLearningPath& expected) noexcept;
    // Appends the real review attempt and its reference-only receipt in one
    // durable JSON replacement. Empty/partial answers cannot advance a stage;
    // assisted complete answers retain hint/revealed facts. Views and Reveal
    // alone never call this method. Ordinary CompleteReview records self-rating.
    // UI owns operationId across a known failed retry. Same operation/input
    // returns Existing; different input or an already-completed slot conflicts.
    [[nodiscard]] PracticeLearningCompleteResult CompleteBoundReview(
        const PracticeLearningBoundReviewRequest& request, const PracticeReviewDraft& answer,
        PracticeReviewRating rating, std::string_view todayLocalDate, std::string_view nowUtc) noexcept;
    [[nodiscard]] std::vector<PracticeLearningDueStage> DueStages(std::string_view todayLocalDate,
        PracticeLanguage language) const;
    // Dirty drafts block Reload; caller must flush or explicitly discard first.
    // Any corrupt/unknown version protects original bytes and disables writes.
    [[nodiscard]] bool Reload() noexcept;
    void Stop() noexcept;

private:
    [[nodiscard]] bool Publish(std::vector<PracticeReviewItem> candidate) noexcept;
    [[nodiscard]] bool Publish(std::vector<PracticeReviewItem> candidate, std::vector<PracticeLearningPath> paths) noexcept;
    void SetError(PracticeReviewStoreError code) noexcept;
    std::filesystem::path path_;
    std::vector<PracticeReviewItem> items_;
    std::vector<PracticeLearningPath> paths_;
    std::optional<PracticeReviewPendingDraft> pendingDraft_;
    std::string baseline_;
    std::wstring error_;
    PracticeReviewStoreError errorCode_ = PracticeReviewStoreError::NotInitialized;
    bool baselineExists_ = false, initialized_ = false, writable_ = false, stopped_ = false;
};
