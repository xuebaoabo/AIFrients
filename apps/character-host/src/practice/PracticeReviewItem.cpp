#include "practice/PracticeReviewItem.h"

#include <Windows.h>
#include <objbase.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <limits>

namespace
{
bool Text(std::wstring_view value, std::size_t maximum, bool required = false)
{
    if (value.size() > maximum || (required && ExerciseContentValidation::Trim(value).empty())) return false;
    ExerciseContentValidation::ValidatePlainText(value);
    return true;
}

bool Guid(std::wstring_view id)
{
    if (id.size() != 38) return false;
    GUID guid{}; wchar_t canonical[40]{};
    const std::wstring text(id);
    return SUCCEEDED(CLSIDFromString(text.c_str(), &guid)) && StringFromGUID2(guid, canonical, 40) && text == canonical;
}

bool Timestamp(std::string_view stamp) noexcept
{
    if (stamp.size() != 20) return false;
    for (std::size_t i = 0; i < stamp.size(); ++i)
    {
        const char separator = i == 4 || i == 7 ? '-' : i == 10 ? 'T' : i == 13 || i == 16 ? ':' : i == 19 ? 'Z' : 0;
        if (separator ? stamp[i] != separator : stamp[i] < '0' || stamp[i] > '9') return false;
    }
    const auto number = [&](std::size_t at, std::size_t count)
    { unsigned value = 0; for (std::size_t i = 0; i < count; ++i) value = value * 10 + stamp[at + i] - '0'; return static_cast<WORD>(value); };
    SYSTEMTIME time{}; time.wYear = number(0, 4); time.wMonth = number(5, 2); time.wDay = number(8, 2);
    time.wHour = number(11, 2); time.wMinute = number(14, 2); time.wSecond = number(17, 2);
    FILETIME file{}; SYSTEMTIME roundTrip{};
    return time.wYear >= 1601 && time.wYear <= 9999 && SystemTimeToFileTime(&time, &file)
        && (file.dwLowDateTime || file.dwHighDateTime) && FileTimeToSystemTime(&file, &roundTrip)
        && time.wYear == roundTrip.wYear && time.wMonth == roundTrip.wMonth && time.wDay == roundTrip.wDay
        && time.wHour == roundTrip.wHour && time.wMinute == roundTrip.wMinute && time.wSecond == roundTrip.wSecond;
}

bool Translation(const TranslationExercise& exercise, PracticeLanguage language)
{
    if (!Text(exercise.source, 80, true) || !Text(exercise.explanation, 240, true)
        || exercise.blanks.empty() || exercise.blanks.size() > 3 || exercise.parts.size() != exercise.blanks.size() + 1) return false;
    std::size_t length = 0;
    for (const auto& part : exercise.parts) { if (!Text(part, 180)) return false; length += part.size(); }
    for (const auto& blank : exercise.blanks)
    {
        if (!Text(blank.answer, 64, true) || !Text(blank.hint, 80, true) || blank.alternatives.size() > 5) return false;
        for (const auto& alternative : blank.alternatives) if (!Text(alternative, 64, true)) return false;
        length += blank.answer.size();
    }
    if (length > 240) return false;
    ExerciseContentValidation::ValidateLanguage(exercise.CompletedText(), language);
    return true;
}

bool Reading(const ReadingExercise& exercise, PracticeLanguage language)
{
    if (!Text(exercise.source, 100, true) || !Text(exercise.sentence, 180, true)
        || !Text(exercise.explanation, 180, true) || exercise.parts != std::vector<std::wstring>{exercise.sentence}) return false;
    ExerciseContentValidation::ValidateLanguage(exercise.sentence, language);
    return true;
}

bool Draft(const PracticeReviewCandidate& candidate, const PracticeReviewDraft& draft)
{
    if (!Text(draft.text, 2000) || draft.answers.size() > 3) return false;
    for (const auto& answer : draft.answers) if (!Text(answer, 64)) return false;
    if (candidate.source.kind == PracticeReviewSourceKind::Translation)
        return draft.text.empty() && (draft.answers.empty() || draft.answers.size() == (candidate.selection.kind == PracticeReviewSelectionKind::TranslationBlank
            ? 1 : candidate.source.translation->blanks.size()));
    return draft.answers.empty();
}
}

bool TryParsePracticeReviewDate(std::string_view date, int& serial) noexcept
{
    if (date.size() != 10 || date[4] != '-' || date[7] != '-') return false;
    for (std::size_t i = 0; i < date.size(); ++i)
        if (i != 4 && i != 7 && (date[i] < '0' || date[i] > '9')) return false;
    const int y = (date[0] - '0') * 1000 + (date[1] - '0') * 100 + (date[2] - '0') * 10 + date[3] - '0';
    const unsigned m = (date[5] - '0') * 10 + date[6] - '0', d = (date[8] - '0') * 10 + date[9] - '0';
    const std::chrono::year_month_day day{std::chrono::year{y}, std::chrono::month{m}, std::chrono::day{d}};
    if (y < 1601 || y > 9999 || !day.ok()) return false;
    serial = static_cast<int>(std::chrono::sys_days(day).time_since_epoch().count());
    return true;
}

std::string FormatPracticeReviewDate(int serial)
{
    int minimum = 0, maximum = 0;
    if (!TryParsePracticeReviewDate("1601-01-01", minimum) || !TryParsePracticeReviewDate("9999-12-31", maximum)
        || serial < minimum || serial > maximum) return {};
    const std::chrono::year_month_day date{std::chrono::sys_days{std::chrono::days{serial}}};
    std::string result = "0000-00-00";
    int year = static_cast<int>(date.year());
    const unsigned month = static_cast<unsigned>(date.month()), day = static_cast<unsigned>(date.day());
    for (int i = 3; i >= 0; --i) { result[i] = static_cast<char>('0' + year % 10); year /= 10; }
    result[5] = static_cast<char>('0' + month / 10); result[6] = static_cast<char>('0' + month % 10);
    result[8] = static_cast<char>('0' + day / 10); result[9] = static_cast<char>('0' + day % 10);
    return result;
}

std::string AdvancePracticeReviewDate(std::string_view date, int days)
{
    int serial = 0;
    if (!TryParsePracticeReviewDate(date, serial) || days < 0 || days > 3650) return {};
    return FormatPracticeReviewDate(serial + days);
}

std::wstring NewPracticeReviewId() noexcept
{
    try { GUID guid{}; wchar_t value[40]{}; return SUCCEEDED(CoCreateGuid(&guid)) && StringFromGUID2(guid, value, 40) ? std::wstring(value) : std::wstring{}; }
    catch (...) { return {}; }
}

std::string CreatePracticeReviewUtcTimestamp()
{
    SYSTEMTIME time{}; GetSystemTime(&time);
    char text[21]{};
    if (sprintf_s(text, "%04u-%02u-%02uT%02u:%02u:%02uZ", static_cast<unsigned>(time.wYear), static_cast<unsigned>(time.wMonth),
        static_cast<unsigned>(time.wDay), static_cast<unsigned>(time.wHour), static_cast<unsigned>(time.wMinute), static_cast<unsigned>(time.wSecond)) != 20) return {};
    return text;
}

bool IsValidPracticeReviewUtcTimestamp(std::string_view stamp) noexcept { return Timestamp(stamp); }

bool IsValidPracticeReviewCandidate(const PracticeReviewCandidate& candidate) noexcept
{
    try
    {
        const auto& source = candidate.source; const auto& selection = candidate.selection;
        if (!Guid(source.sourceId) || !Timestamp(source.capturedAtUtc) || source.level < 0 || source.level > 3
            || source.topic < 0 || source.topic > 4 || source.questionNumber > 1000000
            || static_cast<int>(source.language) < 0 || static_cast<int>(source.language) > 1
            || static_cast<int>(source.inputKind) < 0 || static_cast<int>(source.inputKind) > 2
            || !Text(source.originalText, 2000) || !Text(source.originalFeedback, 8000) || !Text(source.modelReply, 4000)) return false;
        if (source.kind == PracticeReviewSourceKind::Translation)
        {
            if (!source.translation || source.reading || !Translation(*source.translation, source.language) || !Guid(source.attemptId)
                || source.ruleVersion != PracticeReviewTranslationRule || source.revealed || source.questionNumber == 0 || source.questionNumber > 1000000
                || source.originalAnswers.size() != source.translation->blanks.size()
                || source.originalResults != source.translation->Check(source.originalAnswers)) return false;
            for (const auto& answer : source.originalAnswers) if (!Text(answer, 64)) return false;
            if (std::none_of(source.originalAnswers.begin(), source.originalAnswers.end(), [](const auto& answer)
                { return !ExerciseContentValidation::Trim(answer).empty(); })) return false;
            return selection.offset == 0 && selection.length == 0
                && ((selection.kind == PracticeReviewSelectionKind::WholeExercise && selection.blankIndex == 0)
                    || (selection.kind == PracticeReviewSelectionKind::TranslationBlank && selection.blankIndex < source.translation->blanks.size()));
        }
        if (source.kind == PracticeReviewSourceKind::Reading)
        {
            if (!source.reading || source.translation || !Reading(*source.reading, source.language) || !Guid(source.attemptId)
                || source.ruleVersion != PracticeReviewReadingRule || source.questionNumber == 0 || source.questionNumber > 1000000 || !source.originalAnswers.empty()
                || source.originalResults.size() != 1 || !Text(source.originalText, 2000, true)
                || source.originalResults.front() != source.reading->Check(source.originalText, source.inputKind == PracticeReviewInputKind::ManualText).correct) return false;
            return selection.kind == PracticeReviewSelectionKind::WholeExercise && selection.blankIndex == 0 && selection.offset == 0 && selection.length == 0;
        }
        if (source.kind != PracticeReviewSourceKind::Conversation || source.translation || source.reading
            || !source.ruleVersion.empty() || !source.originalAnswers.empty() || !source.originalResults.empty()
            || (!source.attemptId.empty() && !Guid(source.attemptId)) || !Text(source.modelReply, 4000, true)
            || selection.blankIndex != 0 || selection.length == 0) return false;
        const auto& text = selection.kind == PracticeReviewSelectionKind::UserText ? source.originalText : source.modelReply;
        return (selection.kind == PracticeReviewSelectionKind::UserText || selection.kind == PracticeReviewSelectionKind::ModelReply)
            && selection.offset <= text.size() && selection.length <= text.size() - selection.offset
            && Text(std::wstring_view(text).substr(selection.offset, selection.length), 2000, true);
    }
    catch (...) { return false; }
}

std::wstring PracticeReviewPrompt(const PracticeReviewCandidate& candidate)
{
    if (!IsValidPracticeReviewCandidate(candidate)) return {};
    if (candidate.source.translation)
        return candidate.source.translation->source + L"\r\n" + candidate.source.translation->Question()
            + (candidate.selection.kind == PracticeReviewSelectionKind::TranslationBlank ? L"\r\n只复习第 " + std::to_wstring(candidate.selection.blankIndex + 1) + L" 空" : L"");
    if (candidate.source.reading) return candidate.source.reading->source + L"\r\n回想并输入原句；这里仅核对词句，不评估发音。";
    return L"回想所选词句并写下你的回答，再进行自评。此摘录没有模型评分或规则正误判断。";
}

std::wstring PracticeReviewReference(const PracticeReviewCandidate& candidate)
{
    if (!IsValidPracticeReviewCandidate(candidate)) return {};
    if (candidate.source.translation)
        return candidate.selection.kind == PracticeReviewSelectionKind::TranslationBlank
            ? candidate.source.translation->blanks[candidate.selection.blankIndex].answer : candidate.source.translation->CompletedText();
    if (candidate.source.reading) return candidate.source.reading->sentence;
    const auto& text = candidate.selection.kind == PracticeReviewSelectionKind::UserText ? candidate.source.originalText : candidate.source.modelReply;
    return text.substr(candidate.selection.offset, candidate.selection.length);
}

std::optional<PracticeReviewCheck> CheckPracticeReviewAnswer(const PracticeReviewCandidate& candidate,
    const PracticeReviewDraft& draft)
{
    try
    {
    if (!IsValidPracticeReviewCandidate(candidate) || !Draft(candidate, draft)) return std::nullopt;
    PracticeReviewCheck check;
    const bool hasAnyAnswer = candidate.source.translation
        ? std::any_of(draft.answers.begin(), draft.answers.end(), [](const auto& answer) { return !ExerciseContentValidation::Trim(answer).empty(); })
        : !ExerciseContentValidation::Trim(draft.text).empty();
    if (!hasAnyAnswer)
    {
        check.feedback = L"未作答，仅记录用户自评；没有规则正误结果或模型评分。";
        return check;
    }
    if (candidate.source.translation && std::any_of(draft.answers.begin(), draft.answers.end(), [](const auto& answer)
        { return ExerciseContentValidation::Trim(answer).empty(); }))
    {
        check.feedback = L"部分空尚未作答；保留实际输入，目前仅记录用户自评，没有完整规则正误结果。";
        return check;
    }
    if (candidate.source.translation)
    {
        auto answers = draft.answers;
        if (candidate.selection.kind == PracticeReviewSelectionKind::TranslationBlank)
        {
            answers.clear(); for (const auto& blank : candidate.source.translation->blanks) answers.push_back(blank.answer);
            answers[candidate.selection.blankIndex] = draft.answers.front();
        }
        check.results = candidate.source.translation->Check(answers);
        if (candidate.selection.kind == PracticeReviewSelectionKind::TranslationBlank)
            check.results = {check.results[candidate.selection.blankIndex]};
        check.kind = PracticeReviewFeedbackKind::LocalRule; check.ruleVersion = PracticeReviewTranslationRule;
        check.correct = std::all_of(check.results.begin(), check.results.end(), [](bool value) { return value; });
        check.feedback = *check.correct ? L"与已存题目的参考答案或备选表达一致。这是本地词句规则核对。"
            : L"与已存题目的参考答案或备选表达未完全一致；可结合原解释核对，不代表权威语言评分。";
    }
    else if (candidate.source.reading)
    {
        const auto result = candidate.source.reading->Check(draft.text, true);
        check.kind = PracticeReviewFeedbackKind::LocalRule; check.ruleVersion = PracticeReviewReadingRule;
        check.results = {result.correct}; check.correct = result.correct; check.feedback = result.feedback;
    }
    else
    {
        check.kind = candidate.selection.kind == PracticeReviewSelectionKind::ModelReply
            ? PracticeReviewFeedbackKind::ModelReply : PracticeReviewFeedbackKind::UserMarked;
        check.feedback = L"已保留你的作答；这里只记录用户自评。原模型回复摘录未被解析成纠错或评分。";
    }
    return check;
    }
    catch (...) { return std::nullopt; }
}
