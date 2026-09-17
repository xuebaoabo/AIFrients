#include "CharacterHostProcess.h"

#include "installer/InstallerProductModel.h"
#include "platform/WindowsMaintenanceLock.h"

#include <array>
#include <string>

namespace aifriends::installer
{
CharacterHostState GetCharacterHostState() noexcept
{
    try
    {
        const std::wstring maintenanceName =
            platform::ProductMutexName(L"Maintenance");
        const std::wstring userSid = maintenanceName.substr(
            std::wstring_view(L"Global\\AIFriendsNext.Maintenance.").size());
        DWORD session = 0;
        if (!ProcessIdToSessionId(GetCurrentProcessId(), &session))
            return CharacterHostState::CheckFailed;
        const std::array<std::wstring, 4> names{
            CharacterHostMutexName,
            platform::ProductMutexName(L"CharacterHost.Active"),
            platform::ProductMutexName(L"ControlCenter.Active"),
            L"Local\\AIFriendsNext.ControlCenter.v1." + userSid + L"." + std::to_wstring(session)};
        bool failed = false;
        for (const auto& name : names)
        {
            HANDLE mutex = OpenMutexW(SYNCHRONIZE, FALSE, name.c_str());
            if (mutex != nullptr)
            {
                CloseHandle(mutex);
                return CharacterHostState::Running;
            }
            failed = failed || GetLastError() != ERROR_FILE_NOT_FOUND;
        }
        return failed ? CharacterHostState::CheckFailed : CharacterHostState::NotRunning;
    }
    catch (...)
    {
        return CharacterHostState::CheckFailed;
    }
}

bool ConfirmCharacterHostStopped(HWND owner)
{
    for (;;)
    {
        const CharacterHostState state = GetCharacterHostState();
        if (state == CharacterHostState::NotRunning)
        {
            return true;
        }

        const int choice = MessageBoxW(
            owner,
            state == CharacterHostState::Running
                ? L"请先退出托盘中的小棉，并关闭控制中心。\n关闭后点击“重试”继续，聊天记录和设置会保留。"
                : L"暂时无法确认应用是否已关闭。\n请关闭小棉和控制中心后重试。",
            ProductDisplayName,
            MB_RETRYCANCEL | MB_ICONWARNING | MB_DEFBUTTON1);
        if (choice != IDRETRY)
        {
            return false;
        }
    }
}
}
