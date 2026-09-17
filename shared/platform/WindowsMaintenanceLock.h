#pragma once

#include <Windows.h>
#include <sddl.h>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace aifriends::platform
{
// A per-user name in the global namespace also covers another logon session.
inline std::wstring ProductMutexName(std::wstring_view purpose)
{
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
    {
        throw std::system_error(GetLastError(), std::system_category(),
            "Could not read the current Windows user");
    }
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    if (size == 0)
    {
        const DWORD error = GetLastError();
        CloseHandle(token);
        throw std::system_error(error, std::system_category(),
            "Could not measure the Windows user identity");
    }
    std::vector<std::byte> bytes(size);
    const BOOL read = GetTokenInformation(token, TokenUser, bytes.data(), size, &size);
    const DWORD readError = read ? ERROR_SUCCESS : GetLastError();
    CloseHandle(token);
    if (!read)
    {
        throw std::system_error(readError, std::system_category(),
            "Could not read the Windows user identity");
    }
    LPWSTR sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid, &sid))
    {
        throw std::system_error(GetLastError(), std::system_category(),
            "Could not format the Windows user identity");
    }
    std::wstring name;
    try
    {
        name = L"Global\\AIFriendsNext." + std::wstring(purpose) + L"." + sid;
    }
    catch (...)
    {
        LocalFree(sid);
        throw;
    }
    LocalFree(sid);
    return name;
}

class WindowsMaintenanceLock final
{
public:
    WindowsMaintenanceLock()
    {
        const std::wstring name = ProductMutexName(L"Maintenance");
        handle_ = CreateMutexW(nullptr, FALSE, name.c_str());
        if (handle_ == nullptr)
        {
            throw std::system_error(GetLastError(), std::system_category(),
                "Could not open the installation maintenance lock");
        }
        const DWORD result = WaitForSingleObject(handle_, 0);
        if (result == WAIT_OBJECT_0 || result == WAIT_ABANDONED)
        {
            return;
        }
        const DWORD error = GetLastError();
        CloseHandle(handle_);
        handle_ = nullptr;
        if (result == WAIT_TIMEOUT)
        {
            throw std::runtime_error(
                "AI Friends Next 正在安装、更新或卸载。请等待当前操作完成后重试。");
        }
        throw std::system_error(error, std::system_category(),
            "Could not acquire the installation maintenance lock");
    }

    ~WindowsMaintenanceLock()
    {
        if (handle_ != nullptr)
        {
            ReleaseMutex(handle_);
            CloseHandle(handle_);
        }
    }
    WindowsMaintenanceLock(const WindowsMaintenanceLock&) = delete;
    WindowsMaintenanceLock& operator=(const WindowsMaintenanceLock&) = delete;

private:
    HANDLE handle_ = nullptr;
};
}
