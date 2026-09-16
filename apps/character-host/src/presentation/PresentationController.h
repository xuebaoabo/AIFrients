#pragma once

#include "platform/windows/CharacterWindow.h"
#include "presentation/DesktopPresentation.h"
#include "presentation/FloatingPresentation.h"

#include <string>

enum class CharacterPresentationMode
{
    Floating,
    Desktop
};

class PresentationController final
{
public:
    PresentationController(unsigned int widthDip, unsigned int heightDip);

    void SetDesktopTargetMonitorDevice(std::wstring targetMonitorDevice);
    void SetFloatingAlwaysOnTop(bool enabled) noexcept;
    void SetFloatingScale(float scale) noexcept;
    [[nodiscard]] bool ApplyFloatingScale(CharacterWindow& window) noexcept;
    [[nodiscard]] bool ApplyFloatingZOrder(CharacterWindow& window) noexcept;
    [[nodiscard]] CharacterWindowCreateOptions GetInitialWindowOptions() const noexcept;
    void EnterInitial(CharacterWindow& window);
    [[nodiscard]] bool EnterDesktop(CharacterWindow& window) noexcept;
    void Exit(CharacterWindow& window) noexcept;
    [[nodiscard]] bool Toggle(CharacterWindow& window) noexcept;
    [[nodiscard]] bool ForceRestoreFloating(CharacterWindow& window) noexcept;
    [[nodiscard]] bool RefreshDesktopTargetMonitor(CharacterWindow& window) noexcept;
    [[nodiscard]] bool RefreshFloatingPlacement(CharacterWindow& window) noexcept;
    void CaptureFloatingPlacement(CharacterWindow& window) noexcept;

    [[nodiscard]] CharacterPresentationMode GetMode() const noexcept;
    [[nodiscard]] bool IsDesktopActive() const noexcept;
    [[nodiscard]] bool IsEntered() const noexcept { return entered_; }

private:
    [[nodiscard]] bool SwitchToDesktop(CharacterWindow& window) noexcept;
    [[nodiscard]] bool SwitchToFloating(CharacterWindow& window) noexcept;

    FloatingPresentation floatingPresentation_;
    DesktopPresentation desktopPresentation_;
    CharacterPresentationMode mode_ = CharacterPresentationMode::Floating;
    bool entered_ = false;
};
