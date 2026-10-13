#include "practice/PracticeLearningPath.h"

#include <algorithm>
#include <map>
#include <set>

namespace
{
const PracticeReviewItem* FindItem(const std::vector<PracticeReviewItem>& items, std::wstring_view id)
{
    const auto found = std::find_if(items.begin(), items.end(), [&](const auto& item) { return item.id == id; });
    return found == items.end() ? nullptr : &*found;
}
const PracticeReviewAttempt* FindAttempt(const PracticeReviewItem& item, std::wstring_view id)
{
    const auto found = std::find_if(item.attempts.begin(), item.attempts.end(), [&](const auto& attempt) { return attempt.id == id; });
    return found == item.attempts.end() ? nullptr : &*found;
}
bool HasAnswer(const PracticeReviewCandidate& candidate, const PracticeReviewDraft& answer)
{
    return candidate.source.translation
        ? std::any_of(answer.answers.begin(), answer.answers.end(), [](const auto& text) { return !ExerciseContentValidation::Trim(text).empty(); })
        : !ExerciseContentValidation::Trim(answer.text).empty();
}
}

bool IsCompletePracticeLearningAnswer(const PracticeReviewCandidate& candidate, const PracticeReviewDraft& answer) noexcept
{
    try
    {
        if (!CheckPracticeReviewAnswer(candidate, answer)) return false;
        if (!candidate.source.translation) return !ExerciseContentValidation::Trim(answer.text).empty();
        const auto count = candidate.selection.kind == PracticeReviewSelectionKind::TranslationBlank ? 1 : candidate.source.translation->blanks.size();
        return answer.answers.size() == count && std::all_of(answer.answers.begin(), answer.answers.end(),
            [](const auto& text) { return !ExerciseContentValidation::Trim(text).empty(); });
    }
    catch (...) { return false; }
}

PracticeLearningStageProgress GetPracticeLearningStageProgress(const PracticeLearningPath& path,
    const PracticeLearningStage& stage, const std::vector<PracticeReviewItem>& items)
{
    PracticeLearningStageProgress result; result.required = stage.items.size();
    result.skipped = stage.status == PracticeLearningStageStatus::Skipped;
    for (const auto& reference : stage.items)
    {
        const auto* item = FindItem(items, reference.itemId);
        const auto live = item ? MakePracticeLearningItemReference(*item) : std::nullopt;
        if (!item || item->original.source.language != path.language || !live || *live != reference)
        { ++result.evidenceMissing; continue; }
        const auto found = std::find_if(path.receipts.begin(), path.receipts.end(), [&](const auto& receipt)
        { return receipt.goalRevision == path.goalRevision && receipt.stageId == stage.id && receipt.item == reference; });
        if (found == path.receipts.end()) continue;
        const auto* attempt = FindAttempt(*item, found->attemptId);
        if (!attempt || attempt->localDate != found->localDate || attempt->atUtc != found->atUtc
            || !IsCompletePracticeLearningAnswer(item->original, attempt->answer)) ++result.evidenceMissing;
        else ++result.answered;
    }
    return result;
}

PracticeLearningStatistics BuildPracticeLearningStatistics(const std::vector<PracticeReviewItem>& items,
    const std::vector<PracticeLearningPath>& paths, PracticeLanguage language, std::string_view fromLocalDate,
    std::string_view toLocalDate, std::wstring_view pathId)
{
    PracticeLearningStatistics result;
    int from = 0, to = 0;
    if (!TryParsePracticeReviewDate(fromLocalDate, from) || !TryParsePracticeReviewDate(toLocalDate, to) || from > to
        || static_cast<int>(language) < 0 || static_cast<int>(language) > 1) return result;
    std::set<std::pair<std::wstring, std::wstring>> selected;
    std::map<std::wstring, std::optional<PracticeLearningItemReference>> identities;
    const PracticeLearningPath* filtered = nullptr;
    if (!pathId.empty())
    {
        const auto found = std::find_if(paths.begin(), paths.end(), [&](const auto& path) { return path.id == pathId; });
        if (found == paths.end() || found->language != language) return result;
        filtered = &*found;
    }
    // Missing historical references remain visible, without retaining their
    // source body or treating their old result as currently verified.
    for (const auto& path : paths)
    {
        if (path.language != language || (filtered && path.id != filtered->id)) continue;
        for (const auto& receipt : path.receipts)
        {
            int day = 0;
            if (!TryParsePracticeReviewDate(receipt.localDate, day) || day < from || day > to) continue;
            const auto* item = FindItem(items, receipt.item.itemId);
            const auto cached = identities.find(receipt.item.itemId);
            if (cached == identities.end()) identities.emplace(receipt.item.itemId, item ? MakePracticeLearningItemReference(*item) : std::nullopt);
            const auto& live = identities.at(receipt.item.itemId);
            const auto* attempt = item ? FindAttempt(*item, receipt.attemptId) : nullptr;
            if (!item || item->original.source.language != path.language || !live || *live != receipt.item || !attempt || attempt->localDate != receipt.localDate || attempt->atUtc != receipt.atUtc
                || !IsCompletePracticeLearningAnswer(item->original, attempt->answer)) ++result.evidenceMissing;
            else if (filtered) selected.emplace(item->id, attempt->id);
        }
    }
    std::map<std::string, PracticeLearningDayStatistics> days;
    for (const auto& item : items)
    {
        if (item.original.source.language != language) continue;
        for (const auto& attempt : item.attempts)
        {
            int day = 0;
            if (!TryParsePracticeReviewDate(attempt.localDate, day) || day < from || day > to
                || (filtered && !selected.contains({item.id, attempt.id}))) continue;
            const auto check = CheckPracticeReviewAnswer(item.original, attempt.answer);
            if (!check || check->kind != attempt.check.kind || check->correct != attempt.check.correct || check->results != attempt.check.results) continue;
            ++result.attempts;
            auto& daily = days[attempt.localDate]; daily.localDate = attempt.localDate; ++daily.attempts;
            const bool answered = HasAnswer(item.original, attempt.answer);
            if (answered) { ++result.answered; ++daily.answered; }
            else { ++result.selfOnly; ++daily.selfOnly; }
            if (answered && item.original.source.translation && !IsCompletePracticeLearningAnswer(item.original, attempt.answer))
            { ++result.partial; ++daily.partial; }
            if (check->kind == PracticeReviewFeedbackKind::LocalRule && check->correct)
            { ++result.ruleChecked; if (*check->correct) ++result.ruleCorrect; else ++result.ruleIncorrect; }
            if (attempt.answer.hintShown) ++result.withHint;
            if (attempt.answer.revealed) ++result.revealed;
            const auto rating = static_cast<std::size_t>(attempt.rating), kind = static_cast<std::size_t>(item.original.source.kind), category = static_cast<std::size_t>(item.collectionKind);
            if (rating < result.ratings.size()) ++result.ratings[rating];
            if (kind < result.sourceKinds.size()) ++result.sourceKinds[kind];
            if (category < result.collections.size()) ++result.collections[category];
        }
    }
    for (auto& [date, daily] : days) result.days.push_back(std::move(daily));
    return result;
}
