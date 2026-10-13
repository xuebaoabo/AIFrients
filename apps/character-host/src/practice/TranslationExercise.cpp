#include "practice/TranslationExercise.h"
#include "memory/MemoryJson.h"

#include <algorithm>
#include <stdexcept>

namespace
{
std::wstring ReadString(const MemoryJson::Value* value, std::size_t limit, bool allowEmpty = false)
{
    if (!value || value->type != MemoryJson::ValueType::String)
        throw std::runtime_error("Missing exercise text");
    auto text = MemoryJson::Utf8ToWide(value->stringValue);
    ExerciseContentValidation::ValidateText(text, allowEmpty);
    text = ExerciseContentValidation::Trim(text);
    if ((!allowEmpty && text.empty()) || text.size() > limit)
        throw std::runtime_error("Invalid exercise text");
    return text;
}

std::wstring Normalize(std::wstring_view text)
{
    std::wstring result;
    bool space = false;
    for (auto c : text)
    {
        if (ExerciseContentValidation::IsWhitespace(c))
        { space = !result.empty(); continue; }
        if (space) result += L' ';
        space = false;
        if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
        else if (c >= L'А' && c <= L'Я') c += L'а' - L'А';
        else if (c == L'Ё') c = L'ё';
        else if (c == 0x2018 || c == 0x2019) c = L'\'';
        result += c;
    }
    // Sentence punctuation is optional; punctuation inside a word stays meaningful.
    while (!result.empty() && (result.back() == L'.' || result.back() == L'!'
        || result.back() == L'?' || result.back() == L'。' || result.back() == L'！'
        || result.back() == L'？' || result.back() == L' ')) result.pop_back();
    return result;
}
}

TranslationExercise TranslationExercise::Parse(std::wstring_view json, PracticeLanguage language)
{
    if (json.size() > 6000) throw std::runtime_error("Exercise too large");
    const auto root = MemoryJson::Parse(MemoryJson::WideToUtf8(json));
    if (root.type != MemoryJson::ValueType::Object) throw std::runtime_error("Exercise must be an object");
    TranslationExercise exercise;
    exercise.source = ReadString(root.FindMember("source"), 80);
    exercise.explanation = ReadString(root.FindMember("explanation"), 240);
    const auto parts = root.FindMember("parts"), blanks = root.FindMember("blanks");
    if (!parts || parts->type != MemoryJson::ValueType::Array
        || !blanks || blanks->type != MemoryJson::ValueType::Array
        || blanks->values.empty() || blanks->values.size() > 3
        || parts->values.size() != blanks->values.size() + 1)
        throw std::runtime_error("Exercise blank/part mismatch");
    std::size_t length = 0;
    for (const auto& part : parts->values)
    {
        // Preserve spaces around holes so answers join into a natural sentence.
        static_cast<void>(ReadString(&part, 180, true));
        exercise.parts.push_back(MemoryJson::Utf8ToWide(part.stringValue));
        length += exercise.parts.back().size();
    }
    for (const auto& value : blanks->values)
    {
        TranslationBlank blank;
        blank.answer = ReadString(value.FindMember("answer"), 64);
        blank.hint = ReadString(value.FindMember("hint"), 80);
        if (Normalize(blank.answer).empty()) throw std::runtime_error("Empty normalized answer");
        if (const auto alternatives = value.FindMember("alternatives"))
        {
            if (alternatives->type != MemoryJson::ValueType::Array || alternatives->values.size() > 5)
                throw std::runtime_error("Invalid exercise alternatives");
            for (const auto& alternative : alternatives->values)
            {
                auto answer = ReadString(&alternative, 64);
                if (Normalize(answer).empty()) throw std::runtime_error("Empty normalized alternative");
                blank.alternatives.push_back(std::move(answer));
            }
        }
        length += blank.answer.size();
        exercise.blanks.push_back(std::move(blank));
    }
    if (length > 240) throw std::runtime_error("Exercise sentence too long");
    ExerciseContentValidation::ValidateLanguage(exercise.CompletedText(), language);
    return exercise;
}

std::wstring TranslationExercise::Question() const
{
    std::wstring result = parts.front();
    for (std::size_t i = 0; i < blanks.size(); ++i)
        result += L"[" + std::to_wstring(i + 1) + L"] _____" + parts[i + 1];
    return result;
}

std::wstring TranslationExercise::CompletedText() const
{
    std::wstring result = parts.front();
    for (std::size_t i = 0; i < blanks.size(); ++i) result += blanks[i].answer + parts[i + 1];
    return result;
}

std::vector<bool> TranslationExercise::Check(const std::vector<std::wstring>& drafts) const
{
    std::vector<bool> correct;
    for (std::size_t i = 0; i < blanks.size(); ++i)
    {
        const auto answer = i < drafts.size() ? Normalize(drafts[i]) : L"";
        correct.push_back(!answer.empty() && (answer == Normalize(blanks[i].answer)
            || std::any_of(blanks[i].alternatives.begin(), blanks[i].alternatives.end(),
                [&](const auto& alternative) { return answer == Normalize(alternative); })));
    }
    return correct;
}
