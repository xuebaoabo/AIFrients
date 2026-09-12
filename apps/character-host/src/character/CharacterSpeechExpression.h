#pragma once

#include "character/CharacterExpression.h"

#include <cstdint>

// Keep the reply's emotion for the actual utterance, even if the ordinary
// reaction timer expires while TTS is loading or speaking.
class CharacterSpeechExpression final
{
public:
    void Prepare(std::uint64_t requestId, CharacterExpression expression) noexcept
    {
        requestId_ = requestId;
        expression_ = expression;
        playing_ = false;
    }
    void Begin(std::uint64_t requestId) noexcept
    {
        if (requestId != 0 && requestId == requestId_) playing_ = true;
    }
    void End(std::uint64_t requestId) noexcept
    {
        if (requestId != 0 && requestId == requestId_)
        {
            requestId_ = 0;
            playing_ = false;
        }
    }
    [[nodiscard]] CharacterExpression Resolve(CharacterExpression current) const noexcept
    {
        return playing_ ? expression_ : current;
    }
private:
    std::uint64_t requestId_ = 0;
    CharacterExpression expression_ = CharacterExpression::Idle;
    bool playing_ = false;
};
