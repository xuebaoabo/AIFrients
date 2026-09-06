#include "controlcenter/ControlCenterLauncher.h"

#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <cwchar>
#include <string>

bool ControlCenterLauncher::Open(const ApplicationPaths& paths, std::wstring_view page) noexcept
{
    try
    {
        if (page != L"general" && page != L"ai" && page != L"voice"
            && page != L"character" && page != L"data" && page != L"usage"
            && page != L"privacy" && page != L"diagnostics") return false;
        if (paths.installRoot.empty() || !paths.installRoot.is_absolute())
        {
            DesktopPresentationDebugLog::WriteWin32Failure(
                L"Control Center launch; resolvedPath=<unavailable>; invalid install root",
                ERROR_BAD_PATHNAME);
            return false;
        }

        const auto directory = paths.installRoot / L"control-center";
        const auto executable = directory / L"AIFriendsControlCenter.exe";
        std::wstring commandLine = L"\"" + executable.wstring() + L"\" --page "
            + std::wstring(page);
        // Prepare the log context before CreateProcessW so no path/string work
        // can overwrite the Windows error from a failed launch.
        const std::wstring launchContext =
            L"Control Center CreateProcessW; resolvedPath=\"" + executable.native() + L"\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESHOWWINDOW;
        startup.wShowWindow = SW_SHOWNORMAL;
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(executable.c_str(), commandLine.data(), nullptr, nullptr,
                FALSE, 0, nullptr, directory.c_str(), &startup, &process))
        {
            const DWORD error = GetLastError();
            DesktopPresentationDebugLog::WriteWin32Failure(
                launchContext, error);
            return false;
        }

        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return true;
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(L"Control Center launch failed; CharacterHost continues running.");
        return false;
    }
}

bool ControlCenterLauncher::IsVisible() noexcept
{
    // Preserve the return-greeting suppression while the management window is
    // open without retaining an HWND or a second native settings window.
    bool visible = false;
    EnumWindows([](HWND window, LPARAM parameter) -> BOOL
    {
        if (!IsWindowVisible(window) || GetWindow(window, GW_OWNER) != nullptr)
            return TRUE;
        DWORD processId = 0;
        GetWindowThreadProcessId(window, &processId);
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
        if (!process) return TRUE;
        wchar_t path[32768]{};
        DWORD length = static_cast<DWORD>(_countof(path));
        const bool queried = QueryFullProcessImageNameW(process, 0, path, &length) != FALSE;
        CloseHandle(process);
        if (!queried) return TRUE;
        const wchar_t* filename = wcsrchr(path, L'\\');
        if (filename && _wcsicmp(filename + 1, L"AIFriendsControlCenter.exe") == 0)
        {
            *reinterpret_cast<bool*>(parameter) = true;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&visible));
    return visible;
}
