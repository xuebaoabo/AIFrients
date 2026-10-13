#pragma once

#include "practice/ExerciseContentValidation.h"

#include <string>
#include <string_view>
#include <vector>

struct TranslationBlank final
{
    std::wstring answer, hint;
    std::vector<std::wstring> alternatives;
};

struct TranslationExercise final
{
    std::wstring source, explanation;
    std::vector<std::wstring> parts;
    std::vector<TranslationBlank> blanks;

    [[nodiscard]] static TranslationExercise Parse(std::wstring_view json, PracticeLanguage language);
    [[nodiscard]] std::wstring Question() const;
    [[nodiscard]] std::wstring CompletedText() const;
    [[nodiscard]] std::vector<bool> Check(const std::vector<std::wstring>& drafts) const;
};
