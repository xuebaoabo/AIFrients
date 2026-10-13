#pragma once

#include <Windows.h>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

enum class PracticeLanguage { English, Russian };

namespace ExerciseContentValidation
{
inline bool IsWhitespace(wchar_t character) noexcept
{
    return character == L' ' || character == L'\t' || character == L'\r' || character == L'\n'
        || character == 0x0085 || character == 0x00a0 || character == 0x1680
        || (character >= 0x2000 && character <= 0x200a) || character == 0x2028
        || character == 0x2029 || character == 0x202f || character == 0x205f || character == 0x3000;
}

inline std::wstring Trim(std::wstring_view text)
{
    while (!text.empty() && IsWhitespace(text.front())) text.remove_prefix(1);
    while (!text.empty() && IsWhitespace(text.back())) text.remove_suffix(1);
    return std::wstring(text);
}

inline std::vector<WORD> CharacterTypes(std::wstring_view text)
{
    std::vector<WORD> types(text.size());
    if (!text.empty() && !GetStringTypeW(CT_CTYPE1, text.data(), static_cast<int>(text.size()), types.data()))
        throw std::runtime_error("Exercise character classification failed");
    return types;
}

inline void ValidateControls(std::wstring_view text)
{
    if (std::any_of(text.begin(), text.end(), [](wchar_t character)
        {
            return (character < 0x20 && character != L'\t' && character != L'\r' && character != L'\n')
                || (character >= 0x7f && character <= 0x9f);
        })) throw std::runtime_error("Practice text contains a control character");
}

inline void ValidatePlainText(std::wstring_view text)
{
    for (std::size_t index = 0; index < text.size(); ++index)
    {
        const auto character = text[index];
        if (character >= 0xd800 && character <= 0xdbff)
        {
            if (index + 1 == text.size() || text[index + 1] < 0xdc00 || text[index + 1] > 0xdfff)
                throw std::runtime_error("Practice text contains an unmatched high surrogate");
            ++index;
        }
        else if (character >= 0xdc00 && character <= 0xdfff)
            throw std::runtime_error("Practice text contains an unmatched low surrogate");
    }
    ValidateControls(text);
}

inline void ValidateText(std::wstring_view text, bool allowEmpty = false)
{
    ValidateControls(text);
    if (!allowEmpty)
    {
        const auto types = CharacterTypes(text);
        if (std::none_of(types.begin(), types.end(), [](WORD type) { return (type & (C1_ALPHA | C1_DIGIT)) != 0; }))
            throw std::runtime_error("Exercise text has no word or number");
    }
}

inline bool IsLatinLetter(wchar_t character, WORD type) noexcept
{
    return (type & C1_ALPHA) != 0 && ((character >= L'A' && character <= L'Z')
        || (character >= L'a' && character <= L'z') || (character >= 0x00c0 && character <= 0x024f)
        || (character >= 0x1e00 && character <= 0x1eff));
}

inline bool IsRussianLetter(wchar_t character) noexcept
{
    return (character >= L'А' && character <= L'я') || character == L'Ё' || character == L'ё';
}

inline void ValidateLanguage(std::wstring_view text, PracticeLanguage language)
{
    // Reject only clearly foreign ordinary multiword text. Mixed text, numeric
    // answers, abbreviations and possible proper names remain intentionally valid.
    const auto types = CharacterTypes(text);
    bool hasTargetLetter = false, nameSignal = false;
    std::size_t otherWords = 0, ordinaryWords = 0;
    bool wordHasOther = false, firstLetterLowercase = false, wordHasLetter = false;
    std::size_t uppercase = 0, lowercase = 0;
    const auto finishWord = [&]
    {
        if (wordHasOther)
        {
            ++otherWords;
            if (lowercase && !uppercase) ++ordinaryWords;
            // A normal sentence may capitalize its first word. Further capitals,
            // an acronym or internal capitals make a proper name plausible.
            if (uppercase > 1 || (uppercase && otherWords > 1) || (uppercase && firstLetterLowercase)) nameSignal = true;
        }
        wordHasOther = firstLetterLowercase = wordHasLetter = false;
        uppercase = lowercase = 0;
    };
    for (std::size_t index = 0; index < text.size(); ++index)
    {
        const auto character = text[index];
        const auto type = types[index];
        const bool latin = IsLatinLetter(character, type), russian = IsRussianLetter(character);
        hasTargetLetter = hasTargetLetter || (language == PracticeLanguage::English ? latin : russian);
        if ((type & (C1_ALPHA | C1_DIGIT)) != 0)
        {
            if ((type & C1_ALPHA) != 0)
            {
                if (!wordHasLetter) firstLetterLowercase = (type & C1_LOWER) != 0;
                wordHasLetter = true;
                uppercase += (type & C1_UPPER) != 0;
                lowercase += (type & C1_LOWER) != 0;
            }
            wordHasOther = wordHasOther || (language == PracticeLanguage::English ? russian : latin);
        }
        else if (character != L'\'' && character != 0x2019 && character != L'-') finishWord();
    }
    finishWord();
    if (!hasTargetLetter && otherWords >= 2 && ordinaryWords && !nameSignal)
        throw std::runtime_error("Exercise sentence is in the other practice language");
}
}
