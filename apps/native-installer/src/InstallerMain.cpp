#include "InstallerApplication.h"
#include "installer/InstallerProductModel.h"

#include <Windows.h>
#include <CommCtrl.h>

#include <cstdlib>
#include <cwchar>
#include <exception>
#include <stdexcept>
#include <string>

namespace
{
void EnablePerMonitorDpiAwareness()
{
    if (SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
    {
        return;
    }
    if (GetLastError() != ERROR_ACCESS_DENIED)
    {
        throw std::runtime_error("Could not enable per-monitor DPI awareness.");
    }
}

bool InitializeCommonControls() noexcept
{
    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_PROGRESS_CLASS;

    SetLastError(ERROR_SUCCESS);
    if (InitCommonControlsEx(&controls) == FALSE)
    {
        const DWORD error = GetLastError();
        wchar_t diagnostic[256]{};
        swprintf_s(
            diagnostic,
            _countof(diagnostic),
            L"Could not initialize Windows common controls.\r\n"
            L"GetLastError=%lu\r\n",
            error);
        OutputDebugStringW(diagnostic);
        return false;
    }
    return true;
}

void ReportFatalError(const char* message) noexcept
{
    const char* safe = message != nullptr ? message : "Unknown installer error.";
    wchar_t wide[4096]{};
    if (MultiByteToWideChar(
            CP_UTF8,
            0,
            safe,
            -1,
            wide,
            static_cast<int>(_countof(wide))) == 0)
    {
        lstrcpynW(wide, L"安装程序无法启动。", static_cast<int>(_countof(wide)));
    }
    MessageBoxW(
        nullptr,
        wide,
        aifriends::installer::ProductDisplayName,
        MB_OK | MB_ICONERROR);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    try
    {
        EnablePerMonitorDpiAwareness();
        static_cast<void>(InitializeCommonControls());
        aifriends::installer::InstallerApplication application;
        return application.Run(instance, showCommand);
    }
    catch (const std::exception& exception)
    {
        ReportFatalError(exception.what());
        return EXIT_FAILURE;
    }
    catch (...)
    {
        ReportFatalError("The installer failed with an unknown error.");
        return EXIT_FAILURE;
    }
}
