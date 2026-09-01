#include "platform/windows/LocalAppDataPaths.h"

#include <Windows.h>
#include <ShlObj.h>

#include <stdexcept>
#include <system_error>

std::filesystem::path GetAIFriendsLocalDataDirectory()
{
    PWSTR localAppData = nullptr;
    const HRESULT result = SHGetKnownFolderPath(
        FOLDERID_LocalAppData, KF_FLAG_DEFAULT, nullptr, &localAppData);
    if (FAILED(result) || localAppData == nullptr)
    {
        if (localAppData != nullptr)
        {
            CoTaskMemFree(localAppData);
        }
        throw std::system_error(
            static_cast<int>(result), std::system_category(),
            "SHGetKnownFolderPath for LocalAppData failed");
    }
    std::filesystem::path path(localAppData);
    CoTaskMemFree(localAppData);
    return path / L"AIFriendsNext" / L"data";
}

