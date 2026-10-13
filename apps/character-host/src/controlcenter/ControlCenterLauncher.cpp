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
            && page != L"privacy") return false;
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
    // Suppress return greetings while either separate settings application is
    // open, without giving the product an entry point into developer tools.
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
        if (filename && (_wcsicmp(filename + 1, L"AIFriendsControlCenter.exe") == 0
            || _wcsicmp(filename + 1, L"AIFriendsDeveloperTools.exe") == 0))
        {
            *reinterpret_cast<bool*>(parameter) = true;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&visible));
    return visible;
}

// This separate executable never enters the ordinary user/session startup guard.
bool ControlCenterLauncher::OpenIsolatedCharacter(const ApplicationPaths& paths,
    const std::filesystem::path& dataRoot, std::wstring_view instanceKey, bool companionHub) noexcept
{
    try
    {
        if (!paths.installRoot.is_absolute() || !dataRoot.is_absolute()
            || instanceKey.size() != 42 || !instanceKey.starts_with(L"character-")
            || instanceKey.substr(10).find_first_not_of(L"0123456789abcdef") != std::wstring_view::npos) return false;
        const auto directory = paths.installRoot / L"isolated-control-center";
        const auto executable = directory / (companionHub ? L"AIFriendsIsolatedCompanionPreferencesSettings.exe" : L"AIFriendsIsolatedCharacterSettings.exe");
        std::wstring command = L"\"" + executable.wstring() + L"\" --instance " + std::wstring(instanceKey)
            + L" --data-root \"" + dataRoot.wstring() + L"\" --page character";
        STARTUPINFOW startup{sizeof(STARTUPINFOW)};
        startup.dwFlags = STARTF_USESHOWWINDOW; startup.wShowWindow = SW_SHOWNORMAL;
        PROCESS_INFORMATION process{};
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, 0,
            nullptr, directory.c_str(), &startup, &process)) return false;
        CloseHandle(process.hThread); CloseHandle(process.hProcess); return true;
    }
    catch (...) { return false; }
}
