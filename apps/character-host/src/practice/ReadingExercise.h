#pragma once

#include "practice/ExerciseContentValidation.h"

#include <string>
#include <string_view>
#include <vector>

struct ReadingCheck final
{
    bool correct = false;
    std::wstring recognized, feedback, spokenFeedback;
};

struct ReadingExercise final
{
    std::wstring source, sentence, explanation;
    std::vector<std::wstring> parts;
    [[nodiscard]] static ReadingExercise Parse(std::wstring_view json, PracticeLanguage language);
    [[nodiscard]] ReadingCheck Check(std::wstring text, bool manual = false) const;
};
