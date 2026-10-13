#include "practice/PracticeReviewStore.h"

#include "memory/MemoryJson.h"

#include <Windows.h>
#include <objbase.h>
#include <bcrypt.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <limits>
#include <set>
#include <tuple>
#include <stdexcept>
#include <utility>

namespace
{
constexpr std::uintmax_t MaximumBytes = 16 * 1024 * 1024;
constexpr auto MaximumNumber = static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)());
struct Failure final { PracticeReviewStoreError code; };
using Value = MemoryJson::Value;

void Require(bool condition, PracticeReviewStoreError code = PracticeReviewStoreError::CorruptData)
{ if (!condition) throw Failure{code}; }

bool ValidText(std::wstring_view text, std::size_t maximum)
{
    if (text.size() > maximum) return false;
    ExerciseContentValidation::ValidatePlainText(text); return true;
}

bool Guid(std::wstring_view value)
{
    if (value.size() != 38) return false;
    GUID guid{}; wchar_t canonical[40]{}; const std::wstring id(value);
    return SUCCEEDED(CLSIDFromString(id.c_str(), &guid)) && StringFromGUID2(guid, canonical, 40) && id == canonical;
}

const Value& Member(const Value& value, const char* name)
{
    const auto* member = value.FindMember(name); Require(member != nullptr); return *member;
}

std::int64_t Number(const Value& value, const char* name, std::int64_t minimum, std::int64_t maximum)
{
    const auto& member = Member(value, name);
    Require(member.type == MemoryJson::ValueType::Integer && member.integerValue >= minimum && member.integerValue <= maximum);
    return member.integerValue;
}

bool Boolean(const Value& value, const char* name)
{
    const auto& member = Member(value, name); Require(member.type == MemoryJson::ValueType::Boolean); return member.booleanValue;
}

std::string Narrow(const Value& value, const char* name, std::size_t maximum)
{
    const auto& member = Member(value, name);
    Require(member.type == MemoryJson::ValueType::String && member.stringValue.size() <= maximum);
    return member.stringValue;
}

std::wstring Wide(const Value& value, const char* name, std::size_t maximum)
{
    auto text = MemoryJson::Utf8ToWide(Narrow(value, name, maximum * 4)); Require(ValidText(text, maximum)); return text;
}

const std::vector<Value>& Array(const Value& value, const char* name, std::size_t maximum)
{
    const auto& member = Member(value, name);
    Require(member.type == MemoryJson::ValueType::Array && member.values.size() <= maximum); return member.values;
}

void Strings(std::string& out, const std::vector<std::wstring>& values)
{
    out += '['; bool first = true;
    for (const auto& value : values) { if (!first) out += ','; first = false; MemoryJson::AppendEscapedString(out, value); }
    out += ']';
}

std::vector<std::wstring> ReadStrings(const Value& value, const char* name, std::size_t count, std::size_t length)
{
    std::vector<std::wstring> result;
    for (const auto& entry : Array(value, name, count))
    {
        Require(entry.type == MemoryJson::ValueType::String && entry.stringValue.size() <= length * 4);
        auto text = MemoryJson::Utf8ToWide(entry.stringValue); Require(ValidText(text, length)); result.push_back(std::move(text));
    }
    return result;
}

void Flags(std::string& out, const std::vector<bool>& flags)
{
    out += '['; bool first = true;
    for (const bool flag : flags) { if (!first) out += ','; first = false; out += flag ? "true" : "false"; }
    out += ']';
}

std::vector<bool> ReadFlags(const Value& value, const char* name)
{
    std::vector<bool> result;
    for (const auto& entry : Array(value, name, 3))
    { Require(entry.type == MemoryJson::ValueType::Boolean); result.push_back(entry.booleanValue); }
    return result;
}

template<class Text> void Field(std::string& out, const char* name, const Text& text)
{
    out += ",\""; out += name; out += "\":"; MemoryJson::AppendEscapedString(out, text);
}

void WriteTranslation(std::string& out, const TranslationExercise& exercise)
{
    out += "{\"source\":"; MemoryJson::AppendEscapedString(out, exercise.source);
    Field(out, "explanation", exercise.explanation); out += ",\"parts\":"; Strings(out, exercise.parts);
    out += ",\"blanks\":["; bool first = true;
    for (const auto& blank : exercise.blanks)
    {
        if (!first) out += ','; first = false;
        out += "{\"answer\":"; MemoryJson::AppendEscapedString(out, blank.answer); Field(out, "hint", blank.hint);
        out += ",\"alternatives\":"; Strings(out, blank.alternatives); out += '}';
    }
    out += "]}";
}

TranslationExercise ReadTranslation(const Value& value)
{
    Require(value.HasExactlyMembers({"source", "explanation", "parts", "blanks"}));
    TranslationExercise result;
    result.source = Wide(value, "source", 80); result.explanation = Wide(value, "explanation", 240);
    result.parts = ReadStrings(value, "parts", 4, 180);
    for (const auto& blank : Array(value, "blanks", 3))
    {
        Require(blank.HasExactlyMembers({"answer", "hint", "alternatives"}));
        result.blanks.push_back({Wide(blank, "answer", 64), Wide(blank, "hint", 80), ReadStrings(blank, "alternatives", 5, 64)});
    }
    return result;
}

void WriteReading(std::string& out, const ReadingExercise& exercise)
{
    out += "{\"source\":"; MemoryJson::AppendEscapedString(out, exercise.source);
    Field(out, "sentence", exercise.sentence); Field(out, "explanation", exercise.explanation);
    out += ",\"parts\":"; Strings(out, exercise.parts); out += '}';
}

ReadingExercise ReadReading(const Value& value)
{
    Require(value.HasExactlyMembers({"source", "sentence", "explanation", "parts"}));
    return {Wide(value, "source", 100), Wide(value, "sentence", 180), Wide(value, "explanation", 180), ReadStrings(value, "parts", 1, 180)};
}

void WriteCandidate(std::string& out, const PracticeReviewCandidate& candidate)
{
    const auto& source = candidate.source; const auto& selection = candidate.selection;
    out += "{\"source\":{\"sourceId\":"; MemoryJson::AppendEscapedString(out, source.sourceId);
    Field(out, "attemptId", source.attemptId);
    out += ",\"kind\":" + std::to_string(static_cast<int>(source.kind)) + ",\"inputKind\":" + std::to_string(static_cast<int>(source.inputKind));
    out += ",\"language\":" + std::to_string(static_cast<int>(source.language)) + ",\"level\":" + std::to_string(source.level)
        + ",\"topic\":" + std::to_string(source.topic) + ",\"questionNumber\":" + std::to_string(source.questionNumber);
    Field(out, "capturedAtUtc", source.capturedAtUtc); Field(out, "ruleVersion", source.ruleVersion);
    out += ",\"translation\":"; if (source.translation) WriteTranslation(out, *source.translation); else out += "null";
    out += ",\"reading\":"; if (source.reading) WriteReading(out, *source.reading); else out += "null";
    out += ",\"originalAnswers\":"; Strings(out, source.originalAnswers);
    out += ",\"originalResults\":"; Flags(out, source.originalResults);
    Field(out, "originalText", source.originalText); Field(out, "originalFeedback", source.originalFeedback); Field(out, "modelReply", source.modelReply);
    out += source.hintShown ? ",\"hintShown\":true" : ",\"hintShown\":false";
    out += source.revealed ? ",\"revealed\":true" : ",\"revealed\":false";
    out += "},\"selection\":{\"kind\":" + std::to_string(static_cast<int>(selection.kind))
        + ",\"blankIndex\":" + std::to_string(selection.blankIndex) + ",\"offset\":" + std::to_string(selection.offset)
        + ",\"length\":" + std::to_string(selection.length) + "}}";
}

PracticeReviewCandidate ReadCandidate(const Value& value)
{
    Require(value.HasExactlyMembers({"source", "selection"}));
    const auto& source = Member(value, "source"); const auto& selection = Member(value, "selection");
    Require(source.HasExactlyMembers({"sourceId", "attemptId", "kind", "inputKind", "language", "level", "topic", "questionNumber",
        "capturedAtUtc", "ruleVersion", "translation", "reading", "originalAnswers", "originalResults", "originalText", "originalFeedback", "modelReply", "hintShown", "revealed"}));
    Require(selection.HasExactlyMembers({"kind", "blankIndex", "offset", "length"}));
    PracticeReviewCandidate result; auto& output = result.source;
    output.sourceId = Wide(source, "sourceId", 38); output.attemptId = Wide(source, "attemptId", 38);
    output.kind = static_cast<PracticeReviewSourceKind>(Number(source, "kind", 0, 2));
    output.inputKind = static_cast<PracticeReviewInputKind>(Number(source, "inputKind", 0, 2));
    output.language = static_cast<PracticeLanguage>(Number(source, "language", 0, 1));
    output.level = static_cast<int>(Number(source, "level", 0, 3)); output.topic = static_cast<int>(Number(source, "topic", 0, 4));
    output.questionNumber = static_cast<std::size_t>(Number(source, "questionNumber", 0, 1000000));
    output.capturedAtUtc = Narrow(source, "capturedAtUtc", 20); output.ruleVersion = Narrow(source, "ruleVersion", 64);
    const auto& translation = Member(source, "translation"); const auto& reading = Member(source, "reading");
    if (translation.type != MemoryJson::ValueType::Null) output.translation = ReadTranslation(translation);
    if (reading.type != MemoryJson::ValueType::Null) output.reading = ReadReading(reading);
    output.originalAnswers = ReadStrings(source, "originalAnswers", 3, 64); output.originalResults = ReadFlags(source, "originalResults");
    output.originalText = Wide(source, "originalText", 2000); output.originalFeedback = Wide(source, "originalFeedback", 8000);
    output.modelReply = Wide(source, "modelReply", 4000); output.hintShown = Boolean(source, "hintShown"); output.revealed = Boolean(source, "revealed");
    result.selection.kind = static_cast<PracticeReviewSelectionKind>(Number(selection, "kind", 0, 3));
    result.selection.blankIndex = static_cast<std::size_t>(Number(selection, "blankIndex", 0, 2));
    result.selection.offset = static_cast<std::size_t>(Number(selection, "offset", 0, 4000));
    result.selection.length = static_cast<std::size_t>(Number(selection, "length", 0, 2000));
    Require(IsValidPracticeReviewCandidate(result)); return result;
}

void WriteDraft(std::string& out, const PracticeReviewDraft& draft)
{
    out += "{\"answers\":"; Strings(out, draft.answers); Field(out, "text", draft.text);
    out += draft.hintShown ? ",\"hintShown\":true" : ",\"hintShown\":false";
    out += draft.revealed ? ",\"revealed\":true}" : ",\"revealed\":false}";
}

PracticeReviewDraft ReadDraft(const Value& value)
{
    Require(value.HasExactlyMembers({"answers", "text", "hintShown", "revealed"}));
    return {ReadStrings(value, "answers", 3, 64), Wide(value, "text", 2000), Boolean(value, "hintShown"), Boolean(value, "revealed")};
}

void WriteCheck(std::string& out, const PracticeReviewCheck& check)
{
    out += "{\"kind\":" + std::to_string(static_cast<int>(check.kind)); Field(out, "ruleVersion", check.ruleVersion);
    out += ",\"results\":"; Flags(out, check.results);
    out += ",\"correct\":"; out += check.correct ? (*check.correct ? "true" : "false") : "null";
    Field(out, "feedback", check.feedback); out += '}';
}

PracticeReviewCheck ReadCheck(const Value& value)
{
    Require(value.HasExactlyMembers({"kind", "ruleVersion", "results", "correct", "feedback"}));
    PracticeReviewCheck check;
    check.kind = static_cast<PracticeReviewFeedbackKind>(Number(value, "kind", 0, 2));
    check.ruleVersion = Narrow(value, "ruleVersion", 64); check.results = ReadFlags(value, "results");
    const auto& correct = Member(value, "correct");
    if (correct.type != MemoryJson::ValueType::Null) { Require(correct.type == MemoryJson::ValueType::Boolean); check.correct = correct.booleanValue; }
    check.feedback = Wide(value, "feedback", 8000); return check;
}

void WriteAttempt(std::string& out, const PracticeReviewAttempt& attempt)
{
    out += "{\"id\":"; MemoryJson::AppendEscapedString(out, attempt.id); Field(out, "atUtc", attempt.atUtc); Field(out, "localDate", attempt.localDate);
    out += ",\"answer\":"; WriteDraft(out, attempt.answer); out += ",\"check\":"; WriteCheck(out, attempt.check);
    out += ",\"rating\":" + std::to_string(static_cast<int>(attempt.rating)); Field(out, "nextDueDate", attempt.nextDueDate);
    out += ",\"nextIntervalDays\":" + std::to_string(attempt.nextIntervalDays) + '}';
}

PracticeReviewAttempt ReadAttempt(const Value& value)
{
    Require(value.HasExactlyMembers({"id", "atUtc", "localDate", "answer", "check", "rating", "nextDueDate", "nextIntervalDays"}));
    PracticeReviewAttempt attempt;
    attempt.id = Wide(value, "id", 38); attempt.atUtc = Narrow(value, "atUtc", 20); attempt.localDate = Narrow(value, "localDate", 10);
    attempt.answer = ReadDraft(Member(value, "answer")); attempt.check = ReadCheck(Member(value, "check"));
    attempt.rating = static_cast<PracticeReviewRating>(Number(value, "rating", 0, 2)); attempt.nextDueDate = Narrow(value, "nextDueDate", 10);
    attempt.nextIntervalDays = static_cast<int>(Number(value, "nextIntervalDays", 1, 3650)); return attempt;
}

void WriteItem(std::string& out, const PracticeReviewItem& item)
{
    out += "{\"id\":"; MemoryJson::AppendEscapedString(out, item.id); out += ",\"revision\":" + std::to_string(item.revision);
    out += ",\"original\":"; WriteCandidate(out, item.original); Field(out, "addedAtUtc", item.addedAtUtc);
    Field(out, "title", item.title); Field(out, "note", item.note);
    out += ",\"collectionKind\":" + std::to_string(static_cast<int>(item.collectionKind));
    out += ",\"abilityDimension\":" + std::to_string(static_cast<int>(item.abilityDimension));
    out += ",\"status\":" + std::to_string(static_cast<int>(item.status)); Field(out, "dueDate", item.dueDate);
    out += ",\"intervalDays\":" + std::to_string(item.intervalDays) + ",\"draft\":"; WriteDraft(out, item.draft);
    out += ",\"attempts\":["; bool first = true;
    for (const auto& attempt : item.attempts) { if (!first) out += ','; first = false; WriteAttempt(out, attempt); }
    out += "]}";
}

std::string ItemBytes(const PracticeReviewItem& item) { std::string out; WriteItem(out, item); return out; }

bool ValidItem(const PracticeReviewItem& item)
{
    int date = 0;
    if (!Guid(item.id) || item.revision == 0 || item.revision > MaximumNumber || !IsValidPracticeReviewCandidate(item.original)
        || !IsValidPracticeReviewUtcTimestamp(item.addedAtUtc) || !ValidText(item.title, 160) || !ValidText(item.note, 4096)
        || static_cast<int>(item.collectionKind) < 0 || static_cast<int>(item.collectionKind) > 2
        || static_cast<int>(item.abilityDimension) < 0 || static_cast<int>(item.abilityDimension) > 5
        || static_cast<int>(item.status) < 0 || static_cast<int>(item.status) > 3 || !TryParsePracticeReviewDate(item.dueDate, date)
        || item.intervalDays < 1 || item.intervalDays > 3650 || !CheckPracticeReviewAnswer(item.original, item.draft)
        || item.attempts.size() > MaximumPracticeReviewAttempts) return false;
    for (std::size_t i = 0; i < item.attempts.size(); ++i)
    {
        const auto& attempt = item.attempts[i];
        if (!Guid(attempt.id) || !IsValidPracticeReviewUtcTimestamp(attempt.atUtc) || !TryParsePracticeReviewDate(attempt.localDate, date)
            || !TryParsePracticeReviewDate(attempt.nextDueDate, date) || attempt.nextIntervalDays < 1 || attempt.nextIntervalDays > 3650
            || static_cast<int>(attempt.rating) < 0 || static_cast<int>(attempt.rating) > 2
            || !ValidText(attempt.check.feedback, 8000)) return false;
        if ((attempt.rating == PracticeReviewRating::Again && attempt.nextIntervalDays != 1)
            || (attempt.rating == PracticeReviewRating::Uncertain && attempt.nextIntervalDays != 3)
            || (attempt.rating == PracticeReviewRating::Remembered && attempt.nextIntervalDays < 3)) return false;
        const auto check = CheckPracticeReviewAnswer(item.original, attempt.answer);
        if (!check || check->kind != attempt.check.kind || check->ruleVersion != attempt.check.ruleVersion
            || check->results != attempt.check.results || check->correct != attempt.check.correct
            || AdvancePracticeReviewDate(attempt.localDate, attempt.nextIntervalDays) != attempt.nextDueDate) return false;
        for (std::size_t j = 0; j < i; ++j) if (item.attempts[j].id == attempt.id) return false;
    }
    return true;
}

bool SameAddKey(const PracticeReviewCandidate& left, const PracticeReviewCandidate& right) noexcept
{
    return left.source.sourceId == right.source.sourceId && left.source.language == right.source.language
        && left.source.kind == right.source.kind && left.selection == right.selection;
}

bool ValidAll(const std::vector<PracticeReviewItem>& items)
{
    if (items.size() > MaximumPracticeReviewItems) return false;
    for (std::size_t i = 0; i < items.size(); ++i)
    {
        if (!ValidItem(items[i])) return false;
        for (std::size_t j = 0; j < i; ++j)
            if (items[i].id == items[j].id || SameAddKey(items[i].original, items[j].original)) return false;
    }
    return true;
}

std::string Hash(std::string_view bytes)
{
    std::vector<unsigned char> object;
    struct Handles final
    {
        BCRYPT_ALG_HANDLE algorithm = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        ~Handles() { if (hash) BCryptDestroyHash(hash); if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0); }
    } handles;
    Require(BCryptOpenAlgorithmProvider(&handles.algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) >= 0, PracticeReviewStoreError::IoFailure);
    DWORD length = 0, copied = 0;
    Require(BCryptGetProperty(handles.algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&length), sizeof(length), &copied, 0) >= 0
        && copied == sizeof(length) && length != 0, PracticeReviewStoreError::IoFailure);
    object.resize(length);
    Require(BCryptCreateHash(handles.algorithm, &handles.hash, object.data(), length, nullptr, 0, 0) >= 0, PracticeReviewStoreError::IoFailure);
    Require(bytes.size() <= (std::numeric_limits<ULONG>::max)()
        && BCryptHashData(handles.hash, reinterpret_cast<PUCHAR>(const_cast<char*>(bytes.data())), static_cast<ULONG>(bytes.size()), 0) >= 0,
        PracticeReviewStoreError::IoFailure);
    unsigned char digest[32]{};
    Require(BCryptFinishHash(handles.hash, digest, sizeof(digest), 0) >= 0, PracticeReviewStoreError::IoFailure);
    constexpr char hex[] = "0123456789ABCDEF"; std::string result; result.reserve(64);
    for (const auto value : digest) { result += hex[value >> 4]; result += hex[value & 15]; }
    return result;
}

bool Token(std::string_view value)
{
    return value.size() == 64 && std::all_of(value.begin(), value.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F'); });
}

void WriteReference(std::string& out, const PracticeLearningItemReference& reference)
{
    out += "{\"itemId\":"; MemoryJson::AppendEscapedString(out, reference.itemId); Field(out, "sourceId", reference.sourceId);
    Field(out, "addedAtUtc", reference.addedAtUtc); Field(out, "sourceVersion", reference.sourceVersion); out += '}';
}
PracticeLearningItemReference ReadReference(const Value& value)
{
    Require(value.HasExactlyMembers({"itemId", "sourceId", "addedAtUtc", "sourceVersion"}));
    return {Wide(value, "itemId", 38), Wide(value, "sourceId", 38), Narrow(value, "addedAtUtc", 20), Narrow(value, "sourceVersion", 64)};
}
bool ValidReference(const PracticeLearningItemReference& reference)
{
    return Guid(reference.itemId) && Guid(reference.sourceId) && IsValidPracticeReviewUtcTimestamp(reference.addedAtUtc) && Token(reference.sourceVersion);
}
void WriteStages(std::string& out, const std::vector<PracticeLearningStage>& stages)
{
    out += '['; bool first = true;
    for (const auto& stage : stages)
    {
        if (!first) out += ','; first = false;
        out += "{\"id\":"; MemoryJson::AppendEscapedString(out, stage.id); Field(out, "title", stage.title); Field(out, "localDate", stage.localDate);
        out += ",\"items\":["; bool itemFirst = true;
        for (const auto& reference : stage.items) { if (!itemFirst) out += ','; itemFirst = false; WriteReference(out, reference); }
        out += "],\"status\":" + std::to_string(static_cast<int>(stage.status)); Field(out, "skipReason", stage.skipReason); out += '}';
    }
    out += ']';
}
std::vector<PracticeLearningStage> ReadStages(const Value& value)
{
    std::vector<PracticeLearningStage> result;
    for (const auto& entry : Array(value, "stages", MaximumPracticeLearningStages))
    {
        Require(entry.HasExactlyMembers({"id", "title", "localDate", "items", "status", "skipReason"}));
        PracticeLearningStage stage; stage.id = Wide(entry, "id", 38); stage.title = Wide(entry, "title", 160);
        stage.localDate = Narrow(entry, "localDate", 10); stage.status = static_cast<PracticeLearningStageStatus>(Number(entry, "status", 0, 1));
        stage.skipReason = Wide(entry, "skipReason", 1000);
        for (const auto& reference : Array(entry, "items", MaximumPracticeLearningStageItems)) stage.items.push_back(ReadReference(reference));
        result.push_back(std::move(stage));
    }
    return result;
}
bool ValidStages(const std::vector<PracticeLearningStage>& stages)
{
    if (stages.size() > MaximumPracticeLearningStages) return false;
    std::set<std::wstring> ids;
    for (const auto& stage : stages)
    {
        int date = 0;
        if (!Guid(stage.id) || !ids.insert(stage.id).second || !ValidText(stage.title, 160) || ExerciseContentValidation::Trim(stage.title).empty()
            || !TryParsePracticeReviewDate(stage.localDate, date) || stage.items.size() > MaximumPracticeLearningStageItems
            || static_cast<int>(stage.status) < 0 || static_cast<int>(stage.status) > 1 || !ValidText(stage.skipReason, 1000)
            || (stage.status == PracticeLearningStageStatus::Skipped && ExerciseContentValidation::Trim(stage.skipReason).empty())) return false;
        std::set<std::wstring> itemIds;
        for (const auto& reference : stage.items) if (!ValidReference(reference) || !itemIds.insert(reference.itemId).second) return false;
    }
    return true;
}
void WriteVersion(std::string& out, const PracticeLearningPathVersion& version)
{
    out += "{\"goalRevision\":" + std::to_string(version.goalRevision); Field(out, "goalScenario", version.goalScenario);
    out += ",\"minutesPerSession\":" + std::to_string(version.minutesPerSession) + ",\"stages\":"; WriteStages(out, version.stages); out += '}';
}
PracticeLearningPathVersion ReadVersion(const Value& value)
{
    Require(value.HasExactlyMembers({"goalRevision", "goalScenario", "minutesPerSession", "stages"}));
    return {static_cast<std::uint64_t>(Number(value, "goalRevision", 1, static_cast<std::int64_t>(MaximumNumber))),
        Wide(value, "goalScenario", 240), static_cast<int>(Number(value, "minutesPerSession", 1, 180)), ReadStages(value)};
}
bool ValidVersion(const PracticeLearningPathVersion& version)
{
    return version.goalRevision != 0 && version.goalRevision <= MaximumNumber && ValidText(version.goalScenario, 240)
        && !ExerciseContentValidation::Trim(version.goalScenario).empty() && version.minutesPerSession >= 1 && version.minutesPerSession <= 180 && ValidStages(version.stages);
}
PracticeLearningPathVersion CurrentVersion(const PracticeLearningPath& path)
{ return {path.goalRevision, path.goalScenario, path.minutesPerSession, path.stages}; }
void WriteReceipt(std::string& out, const PracticeLearningReceipt& receipt)
{
    out += "{\"operationId\":"; MemoryJson::AppendEscapedString(out, receipt.operationId); Field(out, "stageId", receipt.stageId); Field(out, "attemptId", receipt.attemptId);
    out += ",\"goalRevision\":" + std::to_string(receipt.goalRevision) + ",\"item\":"; WriteReference(out, receipt.item);
    out += ",\"expectedPathRevision\":" + std::to_string(receipt.expectedPathRevision) + ",\"expectedItemRevision\":" + std::to_string(receipt.expectedItemRevision);
    Field(out, "requestVersion", receipt.requestVersion); Field(out, "localDate", receipt.localDate); Field(out, "atUtc", receipt.atUtc); out += '}';
}
PracticeLearningReceipt ReadReceipt(const Value& value)
{
    Require(value.HasExactlyMembers({"operationId", "stageId", "attemptId", "goalRevision", "item", "expectedPathRevision", "expectedItemRevision", "requestVersion", "localDate", "atUtc"}));
    PracticeLearningReceipt result; result.operationId = Wide(value, "operationId", 38); result.stageId = Wide(value, "stageId", 38); result.attemptId = Wide(value, "attemptId", 38);
    result.goalRevision = static_cast<std::uint64_t>(Number(value, "goalRevision", 1, static_cast<std::int64_t>(MaximumNumber))); result.item = ReadReference(Member(value, "item"));
    result.expectedPathRevision = static_cast<std::uint64_t>(Number(value, "expectedPathRevision", 1, static_cast<std::int64_t>(MaximumNumber)));
    result.expectedItemRevision = static_cast<std::uint64_t>(Number(value, "expectedItemRevision", 1, static_cast<std::int64_t>(MaximumNumber)));
    result.requestVersion = Narrow(value, "requestVersion", 64); result.localDate = Narrow(value, "localDate", 10); result.atUtc = Narrow(value, "atUtc", 20); return result;
}
void WritePath(std::string& out, const PracticeLearningPath& path)
{
    out += "{\"id\":"; MemoryJson::AppendEscapedString(out, path.id);
    out += ",\"revision\":" + std::to_string(path.revision) + ",\"goalRevision\":" + std::to_string(path.goalRevision)
        + ",\"language\":" + std::to_string(static_cast<int>(path.language)); Field(out, "goalScenario", path.goalScenario);
    out += ",\"minutesPerSession\":" + std::to_string(path.minutesPerSession) + ",\"status\":" + std::to_string(static_cast<int>(path.status)) + ",\"stages\":";
    WriteStages(out, path.stages); out += ",\"history\":["; bool first = true;
    for (const auto& version : path.history) { if (!first) out += ','; first = false; WriteVersion(out, version); }
    out += "],\"receipts\":["; first = true;
    for (const auto& receipt : path.receipts) { if (!first) out += ','; first = false; WriteReceipt(out, receipt); }
    out += "]}";
}
std::string PathBytes(const PracticeLearningPath& path)
{ std::string result; WritePath(result, path); return result; }
PracticeLearningPath ReadPath(const Value& value)
{
    Require(value.HasExactlyMembers({"id", "revision", "goalRevision", "language", "goalScenario", "minutesPerSession", "status", "stages", "history", "receipts"}));
    PracticeLearningPath path; path.id = Wide(value, "id", 38);
    path.revision = static_cast<std::uint64_t>(Number(value, "revision", 1, static_cast<std::int64_t>(MaximumNumber)));
    path.goalRevision = static_cast<std::uint64_t>(Number(value, "goalRevision", 1, static_cast<std::int64_t>(MaximumNumber)));
    path.language = static_cast<PracticeLanguage>(Number(value, "language", 0, 1)); path.goalScenario = Wide(value, "goalScenario", 240);
    path.minutesPerSession = static_cast<int>(Number(value, "minutesPerSession", 1, 180)); path.status = static_cast<PracticeLearningPathStatus>(Number(value, "status", 0, 2));
    path.stages = ReadStages(value);
    for (const auto& version : Array(value, "history", MaximumPracticeLearningHistory)) path.history.push_back(ReadVersion(version));
    for (const auto& receipt : Array(value, "receipts", MaximumPracticeLearningReceipts)) path.receipts.push_back(ReadReceipt(receipt));
    return path;
}
bool ValidPath(const PracticeLearningPath& path)
{
    if (!Guid(path.id) || path.revision == 0 || path.revision > MaximumNumber || path.revision < path.goalRevision
        || static_cast<int>(path.language) < 0 || static_cast<int>(path.language) > 1 || static_cast<int>(path.status) < 0 || static_cast<int>(path.status) > 2
        || path.history.size() > MaximumPracticeLearningHistory || path.goalRevision != path.history.size() + 1
        || path.receipts.size() > MaximumPracticeLearningReceipts || !ValidVersion(CurrentVersion(path))) return false;
    for (std::size_t i = 0; i < path.history.size(); ++i) if (path.history[i].goalRevision != i + 1 || !ValidVersion(path.history[i])) return false;
    std::set<std::tuple<std::uint64_t, std::wstring, std::wstring>> slots;
    for (const auto& receipt : path.receipts)
    {
        int date = 0;
        if (!Guid(receipt.operationId) || !Guid(receipt.stageId) || !Guid(receipt.attemptId) || !ValidReference(receipt.item)
            || receipt.goalRevision == 0 || receipt.goalRevision > path.goalRevision || receipt.expectedPathRevision < receipt.goalRevision
            || receipt.expectedPathRevision >= path.revision || receipt.expectedItemRevision == 0 || receipt.expectedItemRevision > MaximumNumber
            || !Token(receipt.requestVersion) || !TryParsePracticeReviewDate(receipt.localDate, date) || !IsValidPracticeReviewUtcTimestamp(receipt.atUtc)
            || !slots.emplace(receipt.goalRevision, receipt.stageId, receipt.item.itemId).second) return false;
        const auto& stages = receipt.goalRevision == path.goalRevision ? path.stages : path.history[static_cast<std::size_t>(receipt.goalRevision - 1)].stages;
        const auto stage = std::find_if(stages.begin(), stages.end(), [&](const auto& value) { return value.id == receipt.stageId; });
        if (stage == stages.end() || stage->status != PracticeLearningStageStatus::Scheduled
            || std::find(stage->items.begin(), stage->items.end(), receipt.item) == stage->items.end()) return false;
    }
    return true;
}
bool ValidPaths(const std::vector<PracticeLearningPath>& paths)
{
    if (paths.size() > MaximumPracticeLearningPaths) return false;
    std::set<std::wstring> ids, operations;
    std::set<std::pair<std::wstring, std::wstring>> attempts;
    for (const auto& path : paths)
    {
        if (!ValidPath(path) || !ids.insert(path.id).second) return false;
        for (const auto& receipt : path.receipts)
            if (!operations.insert(receipt.operationId).second || !attempts.emplace(receipt.item.itemId, receipt.attemptId).second) return false;
    }
    return true;
}
bool LiveReferences(const PracticeLearningPath& path, const std::vector<PracticeReviewItem>& items,
    const PracticeLearningPath* previous = nullptr)
{
    for (const auto& stage : path.stages) for (const auto& reference : stage.items)
    {
        if (previous)
        {
            const auto oldStage = std::find_if(previous->stages.begin(), previous->stages.end(), [&](const auto& value) { return value.id == stage.id; });
            // Retained missing identities may be skipped or rescheduled without
            // adopting replacement text. Only a newly linked identity must be live.
            if (oldStage != previous->stages.end() && std::find(oldStage->items.begin(), oldStage->items.end(), reference) != oldStage->items.end()) continue;
        }
        const auto item = std::find_if(items.begin(), items.end(), [&](const auto& value) { return value.id == reference.itemId; });
        if (item == items.end() || item->original.source.language != path.language) return false;
        const auto live = MakePracticeLearningItemReference(*item); if (!live || *live != reference) return false;
    }
    return true;
}
struct Document final
{
    std::vector<PracticeReviewItem> items;
    std::vector<PracticeLearningPath> paths;
};

std::string Serialize(const std::vector<PracticeReviewItem>& items, const std::vector<PracticeLearningPath>& paths)
{
    Require(ValidAll(items), PracticeReviewStoreError::InvalidInput);
    Require(ValidPaths(paths), PracticeReviewStoreError::InvalidInput);
    std::string out = "{\"version\":3,\"items\":["; bool first = true;
    for (const auto& item : items) { if (!first) out += ','; first = false; WriteItem(out, item); }
    out += "],\"paths\":["; first = true;
    for (const auto& path : paths) { if (!first) out += ','; first = false; WritePath(out, path); }
    out += "]}\n"; Require(out.size() <= MaximumBytes, PracticeReviewStoreError::Capacity); return out;
}

Document Parse(std::string_view bytes)
{
    try
    {
        const auto root = MemoryJson::Parse(bytes);
        const auto version = Number(root, "version", 1, 3);
        Require(version == 1 ? root.HasExactlyMembers({"version", "items"}) : root.HasExactlyMembers({"version", "items", "paths"}));
        Document result;
        for (const auto& value : Array(root, "items", MaximumPracticeReviewItems))
        {
            Require(version == 1
                ? value.HasExactlyMembers({"id", "revision", "original", "addedAtUtc", "title", "note", "status", "dueDate", "intervalDays", "draft", "attempts"})
                : version == 2 ? value.HasExactlyMembers({"id", "revision", "original", "addedAtUtc", "title", "note", "collectionKind", "status", "dueDate", "intervalDays", "draft", "attempts"})
                : value.HasExactlyMembers({"id", "revision", "original", "addedAtUtc", "title", "note", "collectionKind", "abilityDimension", "status", "dueDate", "intervalDays", "draft", "attempts"}));
            PracticeReviewItem item;
            item.id = Wide(value, "id", 38); item.revision = static_cast<std::uint64_t>(Number(value, "revision", 1, static_cast<std::int64_t>(MaximumNumber)));
            item.original = ReadCandidate(Member(value, "original")); item.addedAtUtc = Narrow(value, "addedAtUtc", 20);
            item.title = Wide(value, "title", 160); item.note = Wide(value, "note", 4096);
            if (version >= 2) item.collectionKind = static_cast<PracticeReviewCollectionKind>(Number(value, "collectionKind", 0, 2));
            if (version == 3) item.abilityDimension = static_cast<PracticeAbilityDimension>(Number(value, "abilityDimension", 0, 5));
            item.status = static_cast<PracticeReviewStatus>(Number(value, "status", 0, 3)); item.dueDate = Narrow(value, "dueDate", 10);
            item.intervalDays = static_cast<int>(Number(value, "intervalDays", 1, 3650)); item.draft = ReadDraft(Member(value, "draft"));
            for (const auto& attempt : Array(value, "attempts", MaximumPracticeReviewAttempts)) item.attempts.push_back(ReadAttempt(attempt));
            result.items.push_back(std::move(item));
        }
        if (version >= 2) for (const auto& value : Array(root, "paths", MaximumPracticeLearningPaths)) result.paths.push_back(ReadPath(value));
        Require(ValidAll(result.items) && ValidPaths(result.paths)); return result;
    }
    catch (...) { throw Failure{PracticeReviewStoreError::CorruptData}; }
}

std::string Read(const std::filesystem::path& path, bool& exists)
{
    Require(!path.empty(), PracticeReviewStoreError::IoFailure);
    std::error_code error; exists = std::filesystem::exists(path, error); Require(!error, PracticeReviewStoreError::IoFailure);
    if (!exists) return {};
    const auto size = std::filesystem::file_size(path, error); Require(!error, PracticeReviewStoreError::IoFailure);
    Require(size <= MaximumBytes, PracticeReviewStoreError::CorruptData);
    std::ifstream stream(path, std::ios::binary); Require(static_cast<bool>(stream), PracticeReviewStoreError::IoFailure);
    std::string bytes(static_cast<std::size_t>(size), '\0'); stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    Require(stream.gcount() == static_cast<std::streamsize>(bytes.size()) && stream.peek() == std::char_traits<char>::eof() && !stream.bad(), PracticeReviewStoreError::IoFailure);
    return bytes;
}

int Interval(PracticeReviewRating rating, int previous) noexcept
{
    if (rating == PracticeReviewRating::Again) return 1;
    if (rating == PracticeReviewRating::Uncertain) return 3;
    return (std::max)(3, (std::min)(3650, previous * 2));
}

PracticeReviewAttempt AppendReview(PracticeReviewItem& item, const PracticeReviewDraft& answer,
    PracticeReviewRating rating, std::string_view todayLocalDate, std::string_view nowUtc)
{
    int date = 0; const auto check = CheckPracticeReviewAnswer(item.original, answer);
    Require(item.status == PracticeReviewStatus::Active && check && static_cast<int>(rating) >= 0 && static_cast<int>(rating) <= 2
        && TryParsePracticeReviewDate(todayLocalDate, date) && IsValidPracticeReviewUtcTimestamp(nowUtc), PracticeReviewStoreError::InvalidInput);
    Require(item.attempts.size() < MaximumPracticeReviewAttempts && item.revision < MaximumNumber, PracticeReviewStoreError::Capacity);
    PracticeReviewAttempt attempt; attempt.id = NewPracticeReviewId(); attempt.atUtc = nowUtc; attempt.localDate = todayLocalDate;
    Require(Guid(attempt.id), PracticeReviewStoreError::IoFailure);
    attempt.answer = answer; attempt.check = *check; attempt.rating = rating;
    attempt.nextIntervalDays = Interval(rating, item.intervalDays); attempt.nextDueDate = AdvancePracticeReviewDate(todayLocalDate, attempt.nextIntervalDays);
    Require(!attempt.nextDueDate.empty(), PracticeReviewStoreError::InvalidInput);
    item.attempts.push_back(attempt); item.dueDate = attempt.nextDueDate; item.intervalDays = attempt.nextIntervalDays;
    item.draft = {};
    if (item.original.source.translation) item.draft.answers.assign(item.original.selection.kind == PracticeReviewSelectionKind::TranslationBlank
        ? 1 : item.original.source.translation->blanks.size(), {});
    ++item.revision; return attempt;
}
}

std::optional<PracticeLearningItemReference> MakePracticeLearningItemReference(const PracticeReviewItem& item) noexcept
{
    try
    {
        if (!Guid(item.id) || !IsValidPracticeReviewCandidate(item.original) || !IsValidPracticeReviewUtcTimestamp(item.addedAtUtc)) return std::nullopt;
        std::string bytes = "xiaomian-practice-original-v1\n"; WriteCandidate(bytes, item.original);
        return PracticeLearningItemReference{item.id, item.original.source.sourceId, item.addedAtUtc, Hash(bytes)};
    }
    catch (...) { return std::nullopt; }
}

void PracticeReviewStore::SetError(PracticeReviewStoreError code) noexcept
{
    errorCode_ = code;
    try
    {
        switch (code)
        {
        case PracticeReviewStoreError::None: error_.clear(); break;
        case PracticeReviewStoreError::NotInitialized: error_ = L"学习记录尚未读取。"; break;
        case PracticeReviewStoreError::Stopped: error_ = L"学习记录已停止，当前操作不能保存。"; break;
        case PracticeReviewStoreError::InvalidInput: error_ = L"来源、作答或日期无效；未保存，也未推进复习。"; break;
        case PracticeReviewStoreError::CorruptData: error_ = L"学习存档损坏或版本不支持；原文件保留，禁止写入。"; break;
        case PracticeReviewStoreError::IoFailure: error_ = L"学习记录读写未完成；未保存的输入保留，可明确重试。"; break;
        case PracticeReviewStoreError::Conflict: error_ = L"学习记录已被外部或另一窗口修改；请保留输入并重新读取后核对。"; break;
        case PracticeReviewStoreError::Capacity: error_ = L"学习记录或单条复习次数达到上限；原记录保留，未自动删除。"; break;
        case PracticeReviewStoreError::PendingDraft: error_ = L"还有未保存的复习草稿；请先重试保存或明确放弃，再进行此操作。"; break;
        }
    }
    catch (...) {}
}

void PracticeReviewStore::Initialize(const std::filesystem::path& path) noexcept
{
    if (initialized_ || stopped_) return;
    initialized_ = true;
    try { path_ = path; } catch (...) { SetError(PracticeReviewStoreError::IoFailure); return; }
    static_cast<void>(Reload());
}

const PracticeReviewItem* PracticeReviewStore::Find(std::wstring_view id) const noexcept
{
    const auto found = std::find_if(items_.begin(), items_.end(), [&](const auto& item) { return item.id == id; });
    return found == items_.end() ? nullptr : &*found;
}

const PracticeLearningPath* PracticeReviewStore::FindPath(std::wstring_view id) const noexcept
{
    const auto found = std::find_if(paths_.begin(), paths_.end(), [&](const auto& path) { return path.id == id; });
    return found == paths_.end() ? nullptr : &*found;
}

bool PracticeReviewStore::Reload() noexcept
{
    if (!initialized_ || stopped_) { SetError(stopped_ ? PracticeReviewStoreError::Stopped : PracticeReviewStoreError::NotInitialized); return false; }
    if (pendingDraft_) { SetError(PracticeReviewStoreError::PendingDraft); return false; }
    try
    {
        bool exists = false; auto bytes = Read(path_, exists); auto loaded = exists ? Parse(bytes) : Document{};
        items_.swap(loaded.items); paths_.swap(loaded.paths); baseline_.swap(bytes); baselineExists_ = exists; writable_ = true; SetError(PracticeReviewStoreError::None); return true;
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    writable_ = false; return false;
}

PracticeReviewAddResult PracticeReviewStore::Add(const PracticeReviewCandidate& candidate,
    std::string_view todayLocalDate, std::string_view nowUtc) noexcept
{
    if (!CanWrite()) return {};
    if (pendingDraft_) { SetError(PracticeReviewStoreError::PendingDraft); return {}; }
    try
    {
        int date = 0;
        Require(IsValidPracticeReviewCandidate(candidate) && TryParsePracticeReviewDate(todayLocalDate, date)
            && IsValidPracticeReviewUtcTimestamp(nowUtc), PracticeReviewStoreError::InvalidInput);
        for (const auto& item : items_) if (SameAddKey(item.original, candidate))
        {
            PracticeReviewAddResult existing{PracticeReviewAddOutcome::Existing, item.id};
            // A duplicate cannot silently accept a disk that changed externally.
            if (!Publish(items_)) return {}; return existing;
        }
        Require(items_.size() < MaximumPracticeReviewItems, PracticeReviewStoreError::Capacity);
        PracticeReviewItem item; item.id = NewPracticeReviewId(); item.original = candidate; item.addedAtUtc = nowUtc;
        item.title = candidate.source.kind == PracticeReviewSourceKind::Translation ? L"翻译词句复习"
            : candidate.source.kind == PracticeReviewSourceKind::Reading ? L"朗读词句复习（文字核对）" : L"用户选存的对话词句";
        item.dueDate = AdvancePracticeReviewDate(todayLocalDate, 1);
        Require(!item.dueDate.empty(), PracticeReviewStoreError::InvalidInput);
        if (candidate.source.translation) item.draft.answers.assign(candidate.selection.kind == PracticeReviewSelectionKind::TranslationBlank
            ? 1 : candidate.source.translation->blanks.size(), {});
        PracticeReviewAddResult result{PracticeReviewAddOutcome::Created, item.id};
        auto all = items_; all.push_back(std::move(item)); if (!Publish(std::move(all))) return {}; return result;
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return {};
}

bool PracticeReviewStore::Commit(const PracticeReviewItem& candidate, const PracticeReviewItem& expected) noexcept
{
    if (!CanWrite()) return false;
    if (pendingDraft_) { SetError(PracticeReviewStoreError::PendingDraft); return false; }
    try
    {
        const auto* current = Find(expected.id);
        Require(current && ItemBytes(*current) == ItemBytes(expected), PracticeReviewStoreError::Conflict);
        auto immutable = candidate;
        immutable.title = expected.title; immutable.note = expected.note; immutable.status = expected.status;
        immutable.collectionKind = expected.collectionKind; immutable.abilityDimension = expected.abilityDimension;
        immutable.dueDate = expected.dueDate; immutable.intervalDays = expected.intervalDays;
        Require(ItemBytes(immutable) == ItemBytes(expected) && ValidItem(candidate), PracticeReviewStoreError::InvalidInput);
        if (ItemBytes(candidate) == ItemBytes(expected)) return Publish(items_);
        Require(expected.revision < MaximumNumber, PracticeReviewStoreError::Capacity);
        auto all = items_; auto found = std::find_if(all.begin(), all.end(), [&](const auto& item) { return item.id == expected.id; });
        *found = candidate; ++found->revision; return Publish(std::move(all));
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return false;
}

bool PracticeReviewStore::Remove(std::wstring_view id, const PracticeReviewItem& expected) noexcept
{
    if (!CanWrite()) return false;
    if (pendingDraft_) { SetError(PracticeReviewStoreError::PendingDraft); return false; }
    try
    {
        const auto* item = Find(id); Require(item && expected.id == id && ItemBytes(*item) == ItemBytes(expected), PracticeReviewStoreError::Conflict);
        auto all = items_; std::erase_if(all, [&](const auto& value) { return value.id == id; }); return Publish(std::move(all));
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return false;
}

bool PracticeReviewStore::SaveDraft(std::wstring_view id, std::uint64_t expectedRevision,
    const PracticeReviewDraft& draft) noexcept
{
    if (!CanWrite()) return false;
    try
    {
        const auto* item = Find(id);
        Require(item && item->revision == expectedRevision, PracticeReviewStoreError::Conflict);
        Require(CheckPracticeReviewAnswer(item->original, draft).has_value(), PracticeReviewStoreError::InvalidInput);
        Require(!pendingDraft_ || (pendingDraft_->itemId == id && pendingDraft_->expectedRevision == expectedRevision), PracticeReviewStoreError::PendingDraft);
        PracticeReviewPendingDraft prepared{std::wstring(id), expectedRevision, draft}; pendingDraft_ = std::move(prepared);
        return FlushDraft();
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return false;
}

bool PracticeReviewStore::FlushDraft() noexcept
{
    if (!CanWrite()) return false;
    if (!pendingDraft_) return true;
    try
    {
        const auto* item = Find(pendingDraft_->itemId);
        Require(item && item->revision == pendingDraft_->expectedRevision, PracticeReviewStoreError::Conflict);
        auto all = items_; auto found = std::find_if(all.begin(), all.end(), [&](const auto& value) { return value.id == item->id; });
        if (found->draft != pendingDraft_->draft)
        { Require(found->revision < MaximumNumber, PracticeReviewStoreError::Capacity); found->draft = pendingDraft_->draft; ++found->revision; }
        if (!Publish(std::move(all))) return false; pendingDraft_.reset(); return true;
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return false;
}

bool PracticeReviewStore::CompleteReview(std::wstring_view id, std::uint64_t expectedRevision,
    const PracticeReviewDraft& answer, PracticeReviewRating rating, std::string_view todayLocalDate, std::string_view nowUtc) noexcept
{
    if (!CanWrite()) return false;
    try
    {
        const auto* item = Find(id);
        Require(item && item->revision == expectedRevision, PracticeReviewStoreError::Conflict);
        Require(!pendingDraft_ || (pendingDraft_->itemId == id && pendingDraft_->expectedRevision == expectedRevision
            && pendingDraft_->draft == answer), PracticeReviewStoreError::PendingDraft);
        auto all = items_; auto found = std::find_if(all.begin(), all.end(), [&](const auto& value) { return value.id == id; });
        static_cast<void>(AppendReview(*found, answer, rating, todayLocalDate, nowUtc));
        if (!pendingDraft_)
            pendingDraft_ = PracticeReviewPendingDraft{std::wstring(id), expectedRevision, answer};
        if (!Publish(std::move(all))) return false; pendingDraft_.reset(); return true;
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return false;
}

std::vector<std::wstring> PracticeReviewStore::Due(std::string_view todayLocalDate, PracticeLanguage language) const
{
    int today = 0;
    if (!CanWrite() || !TryParsePracticeReviewDate(todayLocalDate, today)
        || static_cast<int>(language) < 0 || static_cast<int>(language) > 1) return {};
    std::vector<const PracticeReviewItem*> due;
    for (const auto& item : items_)
    {
        int date = 0;
        if (item.original.source.language == language && item.status == PracticeReviewStatus::Active
            && TryParsePracticeReviewDate(item.dueDate, date) && date <= today) due.push_back(&item);
    }
    std::sort(due.begin(), due.end(), [](const auto* a, const auto* b) { return a->dueDate < b->dueDate || (a->dueDate == b->dueDate && a->id < b->id); });
    std::vector<std::wstring> result; for (const auto* item : due) result.push_back(item->id); return result;
}

PracticeLearningPathCreateResult PracticeReviewStore::CreatePath(const PracticeLearningPath& draft) noexcept
{
    if (!CanWrite()) return {};
    if (pendingDraft_) { SetError(PracticeReviewStoreError::PendingDraft); return {}; }
    try
    {
        Require(paths_.size() < MaximumPracticeLearningPaths && draft.stages.size() <= MaximumPracticeLearningStages, PracticeReviewStoreError::Capacity);
        for (const auto& stage : draft.stages) Require(stage.items.size() <= MaximumPracticeLearningStageItems, PracticeReviewStoreError::Capacity);
        Require(draft.id.empty() && draft.revision == 1 && draft.goalRevision == 1 && draft.history.empty() && draft.receipts.empty()
            && draft.status != PracticeLearningPathStatus::Stopped, PracticeReviewStoreError::InvalidInput);
        auto path = draft; path.id = NewPracticeReviewId(); Require(Guid(path.id), PracticeReviewStoreError::IoFailure);
        Require(ValidPath(path) && LiveReferences(path, items_), PracticeReviewStoreError::InvalidInput);
        PracticeLearningPathCreateResult result{true, path.id}; auto all = paths_; all.push_back(std::move(path));
        if (!Publish(items_, std::move(all))) return {}; return result;
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return {};
}

bool PracticeReviewStore::CommitPath(const PracticeLearningPath& candidate, const PracticeLearningPath& expected) noexcept
{
    if (!CanWrite()) return false;
    if (pendingDraft_) { SetError(PracticeReviewStoreError::PendingDraft); return false; }
    try
    {
        const auto* current = FindPath(expected.id);
        Require(current && *current == expected, PracticeReviewStoreError::Conflict);
        if (candidate == expected) return Publish(items_, paths_);
        auto immutable = candidate;
        immutable.goalScenario = expected.goalScenario; immutable.minutesPerSession = expected.minutesPerSession;
        immutable.status = expected.status; immutable.stages = expected.stages;
        Require(immutable == expected && expected.status != PracticeLearningPathStatus::Stopped, PracticeReviewStoreError::InvalidInput);
        Require(candidate.stages.size() <= MaximumPracticeLearningStages && expected.revision < MaximumNumber, PracticeReviewStoreError::Capacity);
        for (const auto& stage : candidate.stages) Require(stage.items.size() <= MaximumPracticeLearningStageItems, PracticeReviewStoreError::Capacity);
        Require(static_cast<int>(candidate.status) >= 0 && static_cast<int>(candidate.status) <= 2 && ValidVersion(CurrentVersion(candidate)), PracticeReviewStoreError::InvalidInput);
        const bool configurationChanged = candidate.goalScenario != expected.goalScenario || candidate.minutesPerSession != expected.minutesPerSession
            || candidate.stages != expected.stages;
        if (configurationChanged)
        {
            Require(expected.history.size() < MaximumPracticeLearningHistory && expected.goalRevision < MaximumNumber, PracticeReviewStoreError::Capacity);
            Require(LiveReferences(candidate, items_, &expected), PracticeReviewStoreError::InvalidInput);
        }
        auto all = paths_; auto found = std::find_if(all.begin(), all.end(), [&](const auto& path) { return path.id == expected.id; });
        *found = candidate;
        if (configurationChanged) { found->history.push_back(CurrentVersion(expected)); ++found->goalRevision; }
        ++found->revision;
        return Publish(items_, std::move(all));
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return false;
}

bool PracticeReviewStore::StopPath(std::wstring_view id, const PracticeLearningPath& expected) noexcept
{
    try
    {
        Require(expected.id == id, PracticeReviewStoreError::Conflict);
        auto stopped = expected; stopped.status = PracticeLearningPathStatus::Stopped; return CommitPath(stopped, expected);
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return false;
}

PracticeLearningCompleteResult PracticeReviewStore::CompleteBoundReview(const PracticeLearningBoundReviewRequest& request,
    const PracticeReviewDraft& answer, PracticeReviewRating rating, std::string_view todayLocalDate, std::string_view nowUtc) noexcept
{
    if (!CanWrite()) return {};
    try
    {
        Require(Guid(request.operationId) && Guid(request.stageId) && Guid(request.itemId) && ValidPath(request.expectedPath)
            && request.expectedItemRevision != 0 && request.expectedItemRevision <= MaximumNumber, PracticeReviewStoreError::InvalidInput);
        const auto requestVersion = Hash("xiaomian-practice-bound-request-v1\n" + PathBytes(request.expectedPath));
        // Look up the stable operation before checking the now-incremented
        // revisions. A retry must supply the same captured request and input.
        for (const auto& path : paths_) for (const auto& receipt : path.receipts) if (receipt.operationId == request.operationId)
        {
            Require(!pendingDraft_, PracticeReviewStoreError::PendingDraft);
            Require(path.id == request.expectedPath.id && receipt.goalRevision == request.expectedPath.goalRevision
                && receipt.stageId == request.stageId && receipt.item.itemId == request.itemId
                && receipt.expectedPathRevision == request.expectedPath.revision && receipt.expectedItemRevision == request.expectedItemRevision
                && receipt.requestVersion == requestVersion && receipt.localDate == todayLocalDate && receipt.atUtc == nowUtc, PracticeReviewStoreError::Conflict);
            const auto* item = Find(request.itemId); const auto live = item ? MakePracticeLearningItemReference(*item) : std::nullopt;
            Require(item && live && *live == receipt.item, PracticeReviewStoreError::Conflict);
            const auto attempt = std::find_if(item->attempts.begin(), item->attempts.end(), [&](const auto& value) { return value.id == receipt.attemptId; });
            Require(attempt != item->attempts.end() && attempt->answer == answer && attempt->rating == rating
                && attempt->localDate == todayLocalDate && attempt->atUtc == nowUtc && IsCompletePracticeLearningAnswer(item->original, answer), PracticeReviewStoreError::Conflict);
            PracticeLearningCompleteResult result{PracticeLearningCompleteOutcome::Existing, attempt->id};
            if (!Publish(items_, paths_)) return {}; return result;
        }
        const auto* path = FindPath(request.expectedPath.id);
        Require(path && *path == request.expectedPath, PracticeReviewStoreError::Conflict);
        Require(path->status == PracticeLearningPathStatus::Active, PracticeReviewStoreError::InvalidInput);
        const auto stage = std::find_if(path->stages.begin(), path->stages.end(), [&](const auto& value) { return value.id == request.stageId; });
        Require(stage != path->stages.end() && stage->status == PracticeLearningStageStatus::Scheduled, PracticeReviewStoreError::InvalidInput);
        const auto reference = std::find_if(stage->items.begin(), stage->items.end(), [&](const auto& value) { return value.itemId == request.itemId; });
        Require(reference != stage->items.end(), PracticeReviewStoreError::InvalidInput);
        const auto* item = Find(request.itemId); const auto live = item ? MakePracticeLearningItemReference(*item) : std::nullopt;
        Require(item && item->revision == request.expectedItemRevision && live && *live == *reference
            && item->original.source.language == path->language, PracticeReviewStoreError::Conflict);
        Require(!pendingDraft_ || (pendingDraft_->itemId == request.itemId && pendingDraft_->expectedRevision == request.expectedItemRevision
            && pendingDraft_->draft == answer), PracticeReviewStoreError::PendingDraft);
        Require(IsCompletePracticeLearningAnswer(item->original, answer), PracticeReviewStoreError::InvalidInput);
        Require(std::none_of(path->receipts.begin(), path->receipts.end(), [&](const auto& receipt)
            { return receipt.goalRevision == path->goalRevision && receipt.stageId == request.stageId && receipt.item.itemId == request.itemId; }), PracticeReviewStoreError::Conflict);
        Require(path->receipts.size() < MaximumPracticeLearningReceipts && path->revision < MaximumNumber, PracticeReviewStoreError::Capacity);
        auto items = items_; auto paths = paths_;
        auto changedItem = std::find_if(items.begin(), items.end(), [&](const auto& value) { return value.id == request.itemId; });
        const auto attempt = AppendReview(*changedItem, answer, rating, todayLocalDate, nowUtc);
        auto changedPath = std::find_if(paths.begin(), paths.end(), [&](const auto& value) { return value.id == request.expectedPath.id; });
        PracticeLearningReceipt receipt; receipt.operationId = request.operationId; receipt.stageId = request.stageId;
        receipt.attemptId = attempt.id; receipt.goalRevision = changedPath->goalRevision; receipt.item = *reference;
        receipt.expectedPathRevision = request.expectedPath.revision; receipt.expectedItemRevision = request.expectedItemRevision;
        receipt.requestVersion = requestVersion; receipt.localDate = todayLocalDate; receipt.atUtc = nowUtc;
        changedPath->receipts.push_back(std::move(receipt)); ++changedPath->revision;
        PracticeLearningCompleteResult result{PracticeLearningCompleteOutcome::Created, attempt.id};
        if (!pendingDraft_) pendingDraft_ = PracticeReviewPendingDraft{request.itemId, request.expectedItemRevision, answer};
        if (!Publish(std::move(items), std::move(paths))) return {}; pendingDraft_.reset(); return result;
    }
    catch (const Failure& failure) { SetError(failure.code); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    return {};
}

std::vector<PracticeLearningDueStage> PracticeReviewStore::DueStages(std::string_view todayLocalDate, PracticeLanguage language) const
{
    std::vector<PracticeLearningDueStage> result; int today = 0;
    if (!CanWrite() || !TryParsePracticeReviewDate(todayLocalDate, today) || static_cast<int>(language) < 0 || static_cast<int>(language) > 1) return result;
    for (const auto& path : paths_)
    {
        if (path.language != language || path.status != PracticeLearningPathStatus::Active) continue;
        for (const auto& stage : path.stages)
        {
            int date = 0;
            if (stage.status != PracticeLearningStageStatus::Scheduled || !TryParsePracticeReviewDate(stage.localDate, date) || date > today) continue;
            const auto progress = GetPracticeLearningStageProgress(path, stage, items_);
            if (!progress.IsComplete()) result.push_back({path.id, stage.id, date < today, progress});
        }
    }
    std::sort(result.begin(), result.end(), [&](const auto& left, const auto& right)
    {
        const auto* leftPath = FindPath(left.pathId); const auto* rightPath = FindPath(right.pathId);
        const auto leftStage = std::find_if(leftPath->stages.begin(), leftPath->stages.end(), [&](const auto& stage) { return stage.id == left.stageId; });
        const auto rightStage = std::find_if(rightPath->stages.begin(), rightPath->stages.end(), [&](const auto& stage) { return stage.id == right.stageId; });
        return std::tie(leftStage->localDate, left.pathId, left.stageId) < std::tie(rightStage->localDate, right.pathId, right.stageId);
    });
    return result;
}

bool PracticeReviewStore::Publish(std::vector<PracticeReviewItem> candidate) noexcept
{
    // The paths copy itself can allocate before the two-argument call begins.
    try { return Publish(std::move(candidate), paths_); }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); return false; }
}

bool PracticeReviewStore::Publish(std::vector<PracticeReviewItem> candidate, std::vector<PracticeLearningPath> paths) noexcept
{
    if (!CanWrite()) return false;
    HANDLE file = INVALID_HANDLE_VALUE; std::filesystem::path temporary; bool owned = false;
    try
    {
        auto bytes = Serialize(candidate, paths);
        const auto requireBaseline = [&]()
        {
            bool exists = false; const auto current = Read(path_, exists);
            Require(exists == baselineExists_ && current == baseline_, PracticeReviewStoreError::Conflict);
        };
        requireBaseline();
        // Semantic no-ops validate exact external bytes but preserve the
        // accepted file's original formatting, key order and whitespace.
        if (bytes == Serialize(items_, paths_)) { SetError(PracticeReviewStoreError::None); return true; }
        const auto temporaryId = NewPracticeReviewId(); Require(!temporaryId.empty(), PracticeReviewStoreError::IoFailure);
        temporary = path_; temporary += L"." + temporaryId + L".tmp";
        if (!path_.parent_path().empty()) std::filesystem::create_directories(path_.parent_path());
        file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        Require(file != INVALID_HANDLE_VALUE, PracticeReviewStoreError::IoFailure); owned = true;
        DWORD written = 0;
        Require(WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)
            && written == static_cast<DWORD>(bytes.size()) && FlushFileBuffers(file), PracticeReviewStoreError::IoFailure);
        const bool closed = CloseHandle(file) != FALSE; file = INVALID_HANDLE_VALUE; Require(closed, PracticeReviewStoreError::IoFailure);
        requireBaseline();
        Require(MoveFileExW(temporary.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE, PracticeReviewStoreError::IoFailure);
        owned = false;
        // All allocations and validation precede durable replacement.
        items_.swap(candidate); paths_.swap(paths); baseline_.swap(bytes); baselineExists_ = true; SetError(PracticeReviewStoreError::None); return true;
    }
    catch (const Failure& failure)
    {
        SetError(failure.code);
        if (failure.code == PracticeReviewStoreError::Conflict || failure.code == PracticeReviewStoreError::CorruptData) writable_ = false;
    }
    catch (...) { SetError(PracticeReviewStoreError::IoFailure); }
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    if (owned) DeleteFileW(temporary.c_str());
    return false;
}

void PracticeReviewStore::Stop() noexcept
{
    stopped_ = true; writable_ = false; pendingDraft_.reset(); items_.clear(); paths_.clear(); baseline_.clear(); baselineExists_ = false;
    SetError(PracticeReviewStoreError::Stopped);
}
