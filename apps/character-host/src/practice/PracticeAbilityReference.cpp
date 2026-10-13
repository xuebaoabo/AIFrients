#include "practice/PracticeAbilityReference.h"

#include <algorithm>
#include <cwctype>
#include <map>
#include <Windows.h>
#include <objbase.h>

namespace
{
bool HasAnswer(const PracticeReviewDraft& answer)
{
    const auto nonblank = [](const std::wstring& text) {
        return std::any_of(text.begin(), text.end(), [](wchar_t c) { return !std::iswspace(c); });
    };
    return nonblank(answer.text) || std::any_of(answer.answers.begin(), answer.answers.end(), nonblank);
}
bool ValidAttempt(const PracticeReviewItem& item, const PracticeReviewAttempt& attempt)
{
    GUID identity{}; wchar_t canonical[40]{};
    if(attempt.id.size()!=38 || FAILED(CLSIDFromString(attempt.id.c_str(), &identity))
        || !StringFromGUID2(identity, canonical, 40) || attempt.id!=canonical)return false;
    const auto check = CheckPracticeReviewAnswer(item.original, attempt.answer);
    int date = 0;
    return !attempt.id.empty() && IsValidPracticeReviewUtcTimestamp(attempt.atUtc)
        && TryParsePracticeReviewDate(attempt.localDate, date)
        && static_cast<int>(attempt.rating) >= 0 && static_cast<int>(attempt.rating) <= 2
        && check && check->kind == attempt.check.kind && check->ruleVersion == attempt.check.ruleVersion
        && check->correct == attempt.check.correct && check->results == attempt.check.results
        && check->feedback == attempt.check.feedback;
}
bool TextRuleSupports(const PracticeReviewItem& item)
{
    const auto dimension = item.abilityDimension;
    return (dimension == PracticeAbilityDimension::Vocabulary
        && (item.original.source.kind == PracticeReviewSourceKind::Translation
            || item.original.source.kind == PracticeReviewSourceKind::Reading))
        || (dimension == PracticeAbilityDimension::Grammar
            && item.original.source.kind == PracticeReviewSourceKind::Translation);
}
}

const wchar_t* PracticeAbilityDimensionLabel(PracticeAbilityDimension dimension) noexcept
{
    switch (dimension)
    {
    case PracticeAbilityDimension::Vocabulary: return L"词汇使用";
    case PracticeAbilityDimension::Grammar: return L"语法";
    case PracticeAbilityDimension::Expression: return L"表达完整度";
    case PracticeAbilityDimension::Listening: return L"听懂提示";
    case PracticeAbilityDimension::Scenario: return L"完成场景目标";
    default: return L"未标注";
    }
}

PracticeAbilityReference BuildPracticeAbilityReference(
    const std::vector<PracticeReviewItem>& items, PracticeLanguage language)
{
    PracticeAbilityReference result;
    std::map<std::wstring, std::size_t> attemptUses, itemUses;
    for (const auto& item : items)
    {
        ++itemUses[item.id];
        for (const auto& attempt : item.attempts) ++attemptUses[attempt.id];
    }
    for (const auto& item : items)
    {
        if (item.original.source.language != language) continue;
        const auto dimension = static_cast<int>(item.abilityDimension);
        const auto reference = MakePracticeLearningItemReference(item);
        if (!reference || itemUses[item.id] != 1 || dimension < 0 || dimension > 5)
        { result.rejectedEvidence += item.attempts.size(); continue; }
        if (dimension == 0) { ++result.unlabelledQuestions; continue; }
        std::vector<PracticeAbilityEvidence> records;
        for (const auto& attempt : item.attempts)
        {
            if (attemptUses[attempt.id] != 1 || !ValidAttempt(item, attempt))
            { ++result.rejectedEvidence; continue; }
            PracticeAbilityEvidence record;
            record.item = *reference; record.attemptId = attempt.id; record.title = item.title;
            record.prompt = PracticeReviewPrompt(item.original); record.atUtc = attempt.atUtc;
            record.ruleVersion = attempt.check.ruleVersion; record.dimension = item.abilityDimension;
            record.answer = attempt.answer; record.selfRating = attempt.rating;
            record.selfOnly = !HasAnswer(attempt.answer);
            record.complete = IsCompletePracticeLearningAnswer(item.original, attempt.answer);
            record.assisted = attempt.answer.hintShown || attempt.answer.revealed;
            if (record.complete && TextRuleSupports(item) && attempt.check.kind == PracticeReviewFeedbackKind::LocalRule)
            {
                record.textRuleMatched = attempt.check.correct;
                record.basis = item.original.source.kind == PracticeReviewSourceKind::Reading
                    ? L"本题文字序列匹配；只说明词句复现，不评发音或自由使用。"
                    : L"本题预设答案/备选文字匹配；用户标注维度，不代表综合词汇或语法能力。";
            }
            else if (record.selfOnly) record.basis = L"未作答，仅保存记忆自评；能力证据不足。";
            else if (!record.complete) record.basis = L"答案未完整；没有完整题目的客观判定。";
            else if (record.dimension == PracticeAbilityDimension::Listening)
                record.basis = L"仅有文字，没有听力题和音频依据；听懂提示的证据不足。";
            else if (record.dimension == PracticeAbilityDimension::Expression || record.dimension == PracticeAbilityDimension::Scenario)
                record.basis = L"保留实际文字作答与记忆自评；没有表达完整度/场景达成评分，能力证据不足。";
            else record.basis = L"本题来源不支持此维度的文字规则；能力证据不足。";
            records.push_back(std::move(record));
        }
        std::sort(records.begin(), records.end(), [](const auto& a, const auto& b) {
            return a.atUtc < b.atUtc || (a.atUtc == b.atUtc && a.attemptId < b.attemptId);
        });
        // Tied timestamps do not establish an ordering or a unique latest answer.
        if (!records.empty() && (records.size() == 1 || records.back().atUtc != records[records.size()-2].atUtc))
        {
            auto& latest = records.back(); latest.latestAnswer = true;
            latest.needsPractice = (latest.textRuleMatched == false && !latest.assisted)
                || latest.selfRating != PracticeReviewRating::Remembered || !latest.complete || latest.assisted;
            latest.nextStep = !latest.complete || latest.assisted ? L"重新完整作答并保留辅助状态，再查看本题依据。"
                : latest.textRuleMatched == false ? L"本题答案未匹配；回到原题核对预设答案后再练。"
                : latest.selfRating != PracticeReviewRating::Remembered ? L"你仍不确定或想再练；回到原题主动回忆。"
                : L"可打开原题继续练习；本题结果不推断整体熟练度。";
        }
        std::vector<std::size_t> comparable;
        for (std::size_t i = 0; i < records.size(); ++i)
            if (records[i].textRuleMatched.has_value() && !records[i].assisted) comparable.push_back(i);
        if (!comparable.empty())
        {
            if (comparable.size() == 1 || records[comparable.front()].atUtc != records[comparable[1]].atUtc)
                records[comparable.front()].firstComparable = true;
            if (comparable.size() == 1 || records[comparable.back()].atUtc != records[comparable[comparable.size()-2]].atUtc)
                records[comparable.back()].latestComparable = true;
        }
        auto& summary = result.dimensions[static_cast<std::size_t>(dimension)];
        for (auto& record : records)
        {
            if (record.selfOnly) ++summary.selfOnly;
            else { ++summary.answers; if (!record.complete) ++summary.partial; }
            if (record.assisted) ++summary.assisted;
            if (record.textRuleMatched.has_value())
            {
                if (*record.textRuleMatched) ++summary.ruleMatched; else ++summary.ruleUnmatched;
                if (!record.assisted) ++summary.comparable;
            }
            if (record.needsPractice) ++summary.suggested;
            result.evidence.push_back(std::move(record));
        }
    }
    return result;
}

const PracticeReviewItem* ResolvePracticeAbilityEvidence(
    const std::vector<PracticeReviewItem>& items, const PracticeAbilityEvidence& evidence) noexcept
{
    try
    {
        const auto reference = BuildPracticeAbilityReference(items,
            [&] { for (const auto& item : items) if (item.id == evidence.item.itemId) return item.original.source.language;
                return PracticeLanguage::English; }());
        const auto current = std::find_if(reference.evidence.begin(), reference.evidence.end(), [&](const auto& record) {
            return record.item == evidence.item && record.attemptId == evidence.attemptId
                && record.dimension == evidence.dimension && record.atUtc == evidence.atUtc && record.answer == evidence.answer
                && record.selfRating == evidence.selfRating && record.textRuleMatched == evidence.textRuleMatched;
        });
        if (current == reference.evidence.end()) return nullptr;
        const auto item = std::find_if(items.begin(), items.end(), [&](const auto& value) { return value.id == evidence.item.itemId; });
        return item == items.end() ? nullptr : &*item;
    }
    catch (...) { return nullptr; }
}
