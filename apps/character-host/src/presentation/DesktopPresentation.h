#pragma once

#include "platform/windows/DesktopShellAdapter.h"
#include "presentation/CharacterPresentation.h"

#include <Windows.h>

#include <optional>
#include <string>

struct NativeWindowState final
{
    HWND parent = nullptr;
    HWND owner = nullptr;
    HWND previousZOrderWindow = nullptr;
    DWORD style = 0;
    DWORD extendedStyle = 0;
    RECT screenRectangle{};
    bool visible = false;
};

enum class NativeWindowRestoreResult
{
    NoSavedState,
    Restored,
    PartialFailure
};

class DesktopPresentation final : public CharacterPresentation
{
public:
    void SetTargetMonitorDevice(std::wstring targetMonitorDevice);
    void Enter(CharacterWindow& window) override;
    void Exit(CharacterWindow& window) noexcept override;
    [[nodiscard]] bool ExitToFloating(CharacterWindow& window) noexcept;
    [[nodiscard]] bool RefreshTargetMonitor(CharacterWindow& window) noexcept;
    [[nodiscard]] NativeWindowRestoreResult ForceRestoreFloating(
        CharacterWindow& window) noexcept;

    [[nodiscard]] bool IsActive() const noexcept;

private:
    [[nodiscard]] static NativeWindowState CaptureWindowState(
        const CharacterWindow& window);
    static bool RestoreWindowState(
        CharacterWindow& window,
        const NativeWindowState& state,
        bool forceVisible) noexcept;

    DesktopShellAdapter shellAdapter_;
    std::wstring targetMonitorDevice_;
    std::optional<DesktopShellContext> shellContext_;
    std::optional<NativeWindowState> savedWindowState_;
    bool active_ = false;
};
