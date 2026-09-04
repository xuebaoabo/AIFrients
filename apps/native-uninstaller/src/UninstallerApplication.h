#pragma once

#include "InstallerPaths.h"

#include <Windows.h>

#include <string_view>

namespace aifriends::installer
{
class UninstallerApplication final
{
public:
    UninstallerApplication() = default;
    ~UninstallerApplication();

    UninstallerApplication(const UninstallerApplication&) = delete;
    UninstallerApplication& operator=(const UninstallerApplication&) = delete;

    int Run(HINSTANCE instance, int showCommand);

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateMainWindow(int showCommand);
    void CreateControls();
    void RecreateFonts(unsigned int dpi);
    void LayoutControls(int width, int height) noexcept;
    void BeginUninstall();
    void ReportError(std::wstring_view message) noexcept;
    void DestroyResources() noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND title_ = nullptr;
    HWND question_ = nullptr;
    HWND preservationNotice_ = nullptr;
    HWND uninstallButton_ = nullptr;
    HWND cancelButton_ = nullptr;
    HBRUSH backgroundBrush_ = nullptr;
    HFONT titleFont_ = nullptr;
    HFONT bodyFont_ = nullptr;
    HFONT smallFont_ = nullptr;
    ProductPaths paths_;
    unsigned int layoutDpi_ = USER_DEFAULT_SCREEN_DPI;
    bool windowClassRegistered_ = false;
    bool cleanupStarted_ = false;
};
}
