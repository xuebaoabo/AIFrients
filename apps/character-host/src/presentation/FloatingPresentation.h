#pragma once

#include "platform/windows/CharacterWindow.h"
#include "presentation/CharacterPresentation.h"

class FloatingPresentation final : public CharacterPresentation
{
public:
    FloatingPresentation(unsigned int widthDip, unsigned int heightDip);

    [[nodiscard]] CharacterWindowCreateOptions GetInitialWindowOptions() const noexcept;
    void Enter(CharacterWindow& window) override;
    void Exit(CharacterWindow& window) noexcept override;
    void ForceRestore(CharacterWindow& window);
    void RestorePointerDrag(CharacterWindow& window) const noexcept;

private:
    unsigned int widthDip_ = 0;
    unsigned int heightDip_ = 0;
};
