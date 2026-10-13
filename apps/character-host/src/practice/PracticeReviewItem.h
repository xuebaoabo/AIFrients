#pragma once

#include "practice/TranslationExercise.h"
#include "practice/ReadingExercise.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

enum class PracticeReviewSourceKind { Translation, Reading, Conversation };
enum class PracticeReviewInputKind { ManualText, RuleText, SpeechRecognition };
enum class PracticeReviewFeedbackKind { LocalRule, ModelReply, UserMarked };
enum class PracticeReviewSelectionKind { WholeExercise, TranslationBlank, UserText, ModelReply };
enum class PracticeReviewStatus { Active, Paused, Mastered, Skipped };
enum class PracticeReviewRating { Again, Uncertain, Remembered };
enum class PracticeReviewCollectionKind { Unclassified, Mistake, WordPhrase };
// Explicit user question label; never inferred from level, time or self-rating.
enum class PracticeAbilityDimension { Unspecified, Vocabulary, Grammar, Expression, Listening, Scenario };

// Frozen only after a real question/check or completed conversation turn.
// Session supplies stable sourceId per question/turn and attemptId per check.
// No audio, credentials, external paths, model score or personal memory fields.
struct PracticeReviewSource final
{
    std::wstring sourceId, attemptId;
    PracticeReviewSourceKind kind = PracticeReviewSourceKind::Translation;
    PracticeReviewInputKind inputKind = PracticeReviewInputKind::ManualText;
    PracticeLanguage language = PracticeLanguage::English;
    int level = 0, topic = 0;
    std::size_t questionNumber = 0;
    std::string capturedAtUtc;
    std::string ruleVersion;
    std::optional<TranslationExercise> translation;
    std::optional<ReadingExercise> reading;
    std::vector<std::wstring> originalAnswers;
    std::vector<bool> originalResults;
    std::wstring originalText, originalFeedback, modelReply;
    bool hintShown = false, revealed = false;
};

struct PracticeReviewSelection final
{
    PracticeReviewSelectionKind kind = PracticeReviewSelectionKind::WholeExercise;
    std::size_t blankIndex = 0, offset = 0, length = 0;
    bool operator==(const PracticeReviewSelection&) const = default;
};

struct PracticeReviewCandidate final
{
    PracticeReviewSource source;
    PracticeReviewSelection selection;
};

struct PracticeReviewDraft final
{
    std::vector<std::wstring> answers;
    std::wstring text;
    bool hintShown = false, revealed = false;
    bool operator==(const PracticeReviewDraft&) const = default;
};

struct PracticeReviewCheck final
{
    PracticeReviewFeedbackKind kind = PracticeReviewFeedbackKind::UserMarked;
    std::string ruleVersion;
    std::vector<bool> results;
    std::optional<bool> correct;
    std::wstring feedback;
};

struct PracticeReviewAttempt final
{
    std::wstring id;
    std::string atUtc, localDate;
    PracticeReviewDraft answer;
    PracticeReviewCheck check;
    PracticeReviewRating rating = PracticeReviewRating::Uncertain;
    std::string nextDueDate;
    int nextIntervalDays = 1;
};

struct PracticeReviewItem final
{
    std::wstring id;
    std::uint64_t revision = 1;
    PracticeReviewCandidate original;
    std::string addedAtUtc;
    std::wstring title, note;
    PracticeReviewCollectionKind collectionKind = PracticeReviewCollectionKind::Unclassified;
    PracticeAbilityDimension abilityDimension = PracticeAbilityDimension::Unspecified;
    PracticeReviewStatus status = PracticeReviewStatus::Active;
    std::string dueDate;
    int intervalDays = 1;
    PracticeReviewDraft draft;
    std::vector<PracticeReviewAttempt> attempts;
};

inline constexpr std::size_t MaximumPracticeReviewItems = 512;
inline constexpr std::size_t MaximumPracticeReviewAttempts = 128;
inline constexpr std::string_view PracticeReviewTranslationRule = "translation-normalized-answer-v1";
inline constexpr std::string_view PracticeReviewReadingRule = "reading-word-sequence-v1";

// Gregorian local calendar dates, 1601..9999; no UTC/daylight-saving arithmetic.
// Serial zero is 1970-01-01. Formatting/advancing invalid values returns empty.
[[nodiscard]] bool TryParsePracticeReviewDate(std::string_view date, int& serial) noexcept;
[[nodiscard]] std::string FormatPracticeReviewDate(int serial);
[[nodiscard]] std::string AdvancePracticeReviewDate(std::string_view date, int days);
[[nodiscard]] std::wstring NewPracticeReviewId() noexcept;
[[nodiscard]] std::string CreatePracticeReviewUtcTimestamp();
[[nodiscard]] bool IsValidPracticeReviewUtcTimestamp(std::string_view stamp) noexcept;
[[nodiscard]] bool IsValidPracticeReviewCandidate(const PracticeReviewCandidate& candidate) noexcept;
[[nodiscard]] std::wstring PracticeReviewPrompt(const PracticeReviewCandidate& candidate);
[[nodiscard]] std::wstring PracticeReviewReference(const PracticeReviewCandidate& candidate);
// Pure local checking. Conversation excerpts have no rule score. Reading is
// always text comparison, never phonetic/audio grading. No speech/model call.
[[nodiscard]] std::optional<PracticeReviewCheck> CheckPracticeReviewAnswer(
    const PracticeReviewCandidate& candidate, const PracticeReviewDraft& draft);
