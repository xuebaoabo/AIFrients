#pragma once

#include "InstallerPayload.h"
#include "InstallerPaths.h"

#include <Windows.h>

#include <string_view>
#include <string>
#include <thread>

namespace aifriends::installer
{
class InstallerApplication final
{
public:
    InstallerApplication() = default;
    ~InstallerApplication();

    InstallerApplication(const InstallerApplication&) = delete;
    InstallerApplication& operator=(const InstallerApplication&) = delete;

    int Run(HINSTANCE instance, int showCommand);

private:
    struct ProgressMessage;
    struct CompletionMessage;

    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateMainWindow(int showCommand);
    void CreateControls();
    void RecreateFonts(unsigned int dpi);
    void LayoutControls(int width, int height) noexcept;
    void PaintWindow(HDC deviceContext);
    void DrawButton(const DRAWITEMSTRUCT& item) noexcept;
    void DetectInstallation();
    void ApplyReadyState();
    void ApplyPreviewState(std::wstring_view state);
    void ShowFailedState(std::wstring error);
    void StartInstallation();
    void RunInstallationWorker(
        InstallationRequest request,
        HWND notificationWindow) noexcept;
    void ApplyProgress(ProgressMessage* message) noexcept;
    void CompleteInstallation(CompletionMessage* message) noexcept;
    void Finish();
    void SetInstallState(bool installing) noexcept;
    void ShowCompletedState() noexcept;
    void ReportError(std::wstring_view message) noexcept;
    void DestroyResources() noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    HWND title_ = nullptr;
    HWND tagline_ = nullptr;
    HWND locationLabel_ = nullptr;
    HWND locationValue_ = nullptr;
    HWND desktopShortcutCheckBox_ = nullptr;
    HWND status_ = nullptr;
    HWND progressBar_ = nullptr;
    HWND detail_ = nullptr;
    HWND cancelButton_ = nullptr;
    HWND errorDetailsButton_ = nullptr;
    HWND installButton_ = nullptr;
    HWND launchCheckBox_ = nullptr;
    HWND finishButton_ = nullptr;
    HBRUSH backgroundBrush_ = nullptr;
    HBRUSH cardBrush_ = nullptr;
    HFONT brandFont_ = nullptr;
    HFONT titleFont_ = nullptr;
    HFONT bodyFont_ = nullptr;
    HFONT smallFont_ = nullptr;
    std::thread worker_;
    ProductPaths paths_;
    unsigned int layoutDpi_ = USER_DEFAULT_SCREEN_DPI;
    std::wstring installedVersion_;
    std::wstring targetVersion_;
    std::wstring error_;
    std::wstring completionWarning_;
    int progressPosition_ = 0;
    bool existingInstallation_ = false;
    bool repair_ = false;
    bool downgrade_ = false;
    bool preview_ = false;
    bool failed_ = false;
    bool windowClassRegistered_ = false;
    bool installing_ = false;
    bool completed_ = false;
};
}
