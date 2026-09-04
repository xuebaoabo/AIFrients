#include "CharacterHostProcess.h"

#include "installer/InstallerProductModel.h"

namespace aifriends::installer
{
CharacterHostState GetCharacterHostState() noexcept
{
    SetLastError(ERROR_SUCCESS);
    HANDLE mutex = OpenMutexW(
        SYNCHRONIZE, FALSE, CharacterHostMutexName);
    if (mutex != nullptr)
    {
        CloseHandle(mutex);
        return CharacterHostState::Running;
    }

    const DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND
        ? CharacterHostState::NotRunning
        : CharacterHostState::CheckFailed;
}

bool ConfirmCharacterHostStopped(HWND owner)
{
    for (;;)
    {
        if (GetCharacterHostState() == CharacterHostState::NotRunning)
        {
            return true;
        }

        const int choice = MessageBoxW(
            owner,
            L"AI Friends Next 正在运行。\n请先退出小棉后继续。",
            ProductDisplayName,
            MB_RETRYCANCEL | MB_ICONWARNING | MB_DEFBUTTON1);
        if (choice != IDRETRY)
        {
            return false;
        }
    }
}
}
