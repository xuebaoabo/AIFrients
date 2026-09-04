#pragma once

#include "platform/windows/CharacterWindow.h"
#include "presentation/CharacterPresentation.h"

#include <optional>
#include <string>

class FloatingPresentation final : public CharacterPresentation
{
public:
    FloatingPresentation(unsigned int widthDip, unsigned int heightDip);

    void SetDefaultMonitorDevice(std::wstring targetMonitorDevice);
    void SetAlwaysOnTop(bool enabled) noexcept;
    void ApplyConfiguredZOrder(CharacterWindow& window);
    [[nodiscard]] CharacterWindowCreateOptions GetInitialWindowOptions() const noexcept;
    void Enter(CharacterWindow& window) override;
    void Exit(CharacterWindow& window) noexcept override;
    void Restore(CharacterWindow& window);
    void ForceRestore(CharacterWindow& window);
    void RestorePointerDrag(CharacterWindow& window) noexcept;
    void CaptureCurrentBounds(CharacterWindow& window) noexcept;

private:
    [[nodiscard]] RECT ResolveFloatingBounds(CharacterWindow& window) const;
    void ApplyFloatingWindowState(CharacterWindow& window, const RECT& bounds);
    void SaveCurrentBounds(CharacterWindow& window) noexcept;

    unsigned int widthDip_ = 0;
    unsigned int heightDip_ = 0;
    std::wstring defaultMonitorDevice_;
    std::optional<RECT> savedFloatingRectangle_;
    bool alwaysOnTop_ = false;
};
