#pragma once

#include <Windows.h>

enum class DesktopShellMode
{
    RaisedDesktop,
    LegacyWorkerW
};

struct DesktopShellContext final
{
    DesktopShellMode mode = DesktopShellMode::LegacyWorkerW;
    HWND progman = nullptr;
    HWND defView = nullptr;
    HWND workerW = nullptr;
    HWND desktopParent = nullptr;

    [[nodiscard]] bool IsValid() const noexcept;
};

class DesktopShellAdapter final
{
public:
    [[nodiscard]] DesktopShellContext Resolve() const;

private:
    [[nodiscard]] static bool TryResolve(DesktopShellContext& context);
    [[nodiscard]] static bool TryResolveRaisedDesktop(
        HWND progman,
        DesktopShellContext& context);
    [[nodiscard]] static bool TryResolveLegacyWorkerW(
        HWND progman,
        DesktopShellContext& context);
    static void RequestWorkerWInitialization(HWND progman);
};
