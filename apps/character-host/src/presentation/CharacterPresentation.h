#pragma once

class CharacterWindow;

class CharacterPresentation
{
public:
    virtual ~CharacterPresentation() = default;

    virtual void Enter(CharacterWindow& window) = 0;
    virtual void Exit(CharacterWindow& window) noexcept = 0;
};
