#include "practice/ReadingExercise.h"
#include "memory/MemoryJson.h"

#include <algorithm>
#include <stdexcept>

namespace
{
std::wstring ReadText(const MemoryJson::Value& value, std::string_view name, std::size_t limit)
{
    const auto member = value.FindMember(name);
    if (!member || member->type != MemoryJson::ValueType::String) throw std::runtime_error("Missing reading text");
    auto text = MemoryJson::Utf8ToWide(member->stringValue);
    ExerciseContentValidation::ValidateText(text);
    text = ExerciseContentValidation::Trim(text);
    if (text.size() > limit) throw std::runtime_error("Reading text too long");
    return text;
}
std::vector<std::wstring> Words(std::wstring_view text)
{
    std::vector<std::wstring> words;
    std::wstring word;
    for (auto c : text)
    {
        if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
        if (c >= L'А' && c <= L'Я') c += L'а' - L'А';
        if (c == L'Ё') c = L'ё';
        if (c == 0x2019) c = L'\'';
        if ((c >= L'a' && c <= L'z') || (c >= L'а' && c <= L'я') || c == L'ё'
            || (c >= L'0' && c <= L'9') || c == L'\'') word += c;
        else if (!word.empty()) { words.push_back(std::move(word)); word.clear(); }
    }
    if (!word.empty()) words.push_back(std::move(word));
    return words;
}
}

ReadingExercise ReadingExercise::Parse(std::wstring_view json, PracticeLanguage language)
{
    if (json.size() > 4000) throw std::runtime_error("Reading response too long");
    const auto value = MemoryJson::Parse(MemoryJson::WideToUtf8(json));
    ReadingExercise exercise;
    exercise.source = ReadText(value, "source", 100);
    exercise.sentence = ReadText(value, "sentence", 180);
    exercise.explanation = ReadText(value, "explanation", 180);
    const auto words = Words(exercise.sentence);
    if (words.empty() || words.size() > 40) throw std::runtime_error("Invalid reading sentence");
    ExerciseContentValidation::ValidateLanguage(exercise.sentence, language);
    exercise.parts = {exercise.sentence};
    return exercise;
}

ReadingCheck ReadingExercise::Check(std::wstring text, bool manual) const
{
    ReadingCheck result;
    result.recognized = text;
    if (text.size() > 2000)
    { result.feedback = manual ? L"输入过长，请按目标句子精简后再次核对。" : L"识别内容过长，请按目标句子再读一次。"; result.spokenFeedback = result.feedback; return result; }
    const auto expected = Words(sentence), actual = Words(text);
    result.correct = !actual.empty() && expected == actual;
    if (result.correct)
    {
        result.feedback = std::wstring(manual ? L"输入词句与目标一致。\r\n\r\n输入内容：" : L"识别到的词句与目标一致。\r\n\r\n识别结果：")
            + text + L"\r\n\r\n" + explanation;
        result.feedback += manual ? L"\r\n\r\n这是词句核对结果，不评估发音。可修改输入后再次核对。"
            : L"\r\n\r\n这是识别词句的核对结果，不评估发音。";
        result.spokenFeedback = manual ? L"输入的词句与目标一致。这项核对不评估发音。"
            : L"识别到的词句与目标一致。这项核对不评估发音。";
        return result;
    }
    if (actual.empty())
    { result.feedback = manual ? L"输入中没有完整词句，请修改后再次核对。这里不评估发音。" : L"没有识别到完整词句，请重读；也可以检查麦克风。"; result.spokenFeedback = result.feedback; return result; }
    if (actual.size() > 120)
    { result.feedback = manual ? L"输入与目标长度差异较大，请修改后再次核对。这里不评估发音。" : L"识别内容与目标长度差异较大，请再读一次。"; result.spokenFeedback = result.feedback; return result; }
    std::vector<std::vector<std::size_t>> distance(expected.size() + 1, std::vector<std::size_t>(actual.size() + 1));
    for (std::size_t i = 0; i <= expected.size(); ++i) distance[i][0] = i;
    for (std::size_t j = 0; j <= actual.size(); ++j) distance[0][j] = j;
    for (std::size_t i = 1; i <= expected.size(); ++i)
        for (std::size_t j = 1; j <= actual.size(); ++j)
            distance[i][j] = std::min({distance[i - 1][j] + 1, distance[i][j - 1] + 1,
                distance[i - 1][j - 1] + (expected[i - 1] == actual[j - 1] ? 0 : 1)});
    std::vector<std::wstring> differences;
    auto i = expected.size(), j = actual.size();
    while (i || j)
    {
        if (i && j && expected[i - 1] == actual[j - 1]) { --i; --j; }
        else if (i && j && distance[i][j] == distance[i - 1][j - 1] + 1)
        { differences.push_back(L"目标 “" + expected[i - 1] + (manual ? L"”，输入为 “" : L"”，识别为 “") + actual[j - 1] + L"”"); --i; --j; }
        else if (i && distance[i][j] == distance[i - 1][j] + 1)
        { differences.push_back(L"缺少 “" + expected[i - 1] + L"”"); --i; }
        else { differences.push_back(L"多出 “" + actual[j - 1] + L"”"); --j; }
    }
    result.feedback = std::wstring(manual ? L"这次输入的词句还不一致。\r\n输入内容：" : L"这次识别到的词句还不一致。\r\n识别结果：") + text;
    for (auto difference = differences.rbegin(); difference != differences.rend(); ++difference)
        result.feedback += L"\r\n" + *difference;
    result.feedback += manual ? L"\r\n\r\n可修改输入后再次核对。这项训练核对词句，不评估发音。"
        : L"\r\n\r\n请再读一次；识别误差也可能导致不一致。这项训练核对词句，暂不做音素级发音评分。";
    result.spokenFeedback = manual ? L"这次输入的词句还不一致。" : L"这次识别到的词句还不一致。";
    std::size_t spokenDifferences = 0;
    for (auto difference = differences.rbegin(); difference != differences.rend() && spokenDifferences < 3; ++difference, ++spokenDifferences)
        result.spokenFeedback += *difference + L"。";
    result.spokenFeedback += manual ? L"请修改后再次核对。这里不评估发音。"
        : L"识别也可能有误，可以再读一次。这里不评估发音。";
    return result;
}
