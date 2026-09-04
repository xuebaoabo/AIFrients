#include "installer/InstallerProductModel.h"
#include "UninstallerApplication.h"
#include "UninstallerOperations.h"

#include <Windows.h>
#include <shellapi.h>

#include <cstdlib>
#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
struct LocalFreeDeleter final
{
    void operator()(wchar_t** value) const noexcept
    {
        if (value != nullptr)
        {
            LocalFree(value);
        }
    }
};

std::vector<std::wstring> ReadArguments()
{
    int count = 0;
    std::unique_ptr<wchar_t*, LocalFreeDeleter> raw(
        CommandLineToArgvW(GetCommandLineW(), &count));
    if (!raw || count <= 0)
    {
        throw std::runtime_error("Could not parse the uninstaller command line.");
    }
    std::vector<std::wstring> arguments;
    arguments.reserve(static_cast<std::size_t>(count));
    for (int index = 0; index < count; ++index)
    {
        arguments.emplace_back(raw.get()[index]);
    }
    return arguments;
}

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

void ReportFatalError(const char* message) noexcept
{
    const char* safe = message != nullptr ? message : "Unknown uninstaller error.";
    wchar_t wide[4096]{};
    if (MultiByteToWideChar(
            CP_UTF8,
            0,
            safe,
            -1,
            wide,
            static_cast<int>(_countof(wide))) == 0)
    {
        lstrcpynW(wide, L"卸载程序无法启动。", static_cast<int>(_countof(wide)));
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
        const std::vector<std::wstring> arguments = ReadArguments();
        const std::optional<aifriends::installer::CleanupInvocation> cleanup =
            aifriends::installer::ParseCleanupInvocation(arguments);
        if (cleanup.has_value())
        {
            return aifriends::installer::RunCleanupStage(*cleanup);
        }

        EnablePerMonitorDpiAwareness();
        aifriends::installer::UninstallerApplication application;
        return application.Run(instance, showCommand);
    }
    catch (const std::exception& exception)
    {
        ReportFatalError(exception.what());
        return EXIT_FAILURE;
    }
    catch (...)
    {
        ReportFatalError("The uninstaller failed with an unknown error.");
        return EXIT_FAILURE;
    }
}
