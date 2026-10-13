#pragma once

#include "practice/PracticeLearningPath.h"

#include <array>

// A projection of the current, user-tagged questions and retained answers.
// No second record store, inferred proficiency, model request or audio grading.
struct PracticeAbilityEvidence final
{
    PracticeLearningItemReference item;
    std::wstring attemptId, title, prompt;
    std::string atUtc, ruleVersion;
    PracticeAbilityDimension dimension = PracticeAbilityDimension::Unspecified;
    PracticeReviewDraft answer;
    PracticeReviewRating selfRating = PracticeReviewRating::Uncertain;
    bool complete = false, selfOnly = false, assisted = false;
    std::optional<bool> textRuleMatched;
    bool firstComparable = false, latestComparable = false, latestAnswer = false;
    bool needsPractice = false;
    std::wstring basis, nextStep;
};
struct PracticeAbilityDimensionReference final
{
    std::size_t answers = 0, selfOnly = 0, partial = 0, assisted = 0;
    std::size_t ruleMatched = 0, ruleUnmatched = 0, comparable = 0, suggested = 0;
};
struct PracticeAbilityReference final
{
    // Index 0 is unlabelled; 1..5 are the five visible dimensions.
    std::array<PracticeAbilityDimensionReference, 6> dimensions{};
    std::vector<PracticeAbilityEvidence> evidence;
    std::size_t unlabelledQuestions = 0, rejectedEvidence = 0;
};

[[nodiscard]] const wchar_t* PracticeAbilityDimensionLabel(PracticeAbilityDimension dimension) noexcept;
[[nodiscard]] PracticeAbilityReference BuildPracticeAbilityReference(
    const std::vector<PracticeReviewItem>& items, PracticeLanguage language);
// Revalidates source, dimension and answer; deleted/replaced records cannot
// silently open a different question or reuse obsolete evidence text.
[[nodiscard]] const PracticeReviewItem* ResolvePracticeAbilityEvidence(
    const std::vector<PracticeReviewItem>& items, const PracticeAbilityEvidence& evidence) noexcept;
