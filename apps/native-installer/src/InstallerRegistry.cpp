#include "InstallerRegistry.h"

#include "installer/InstallerProductModel.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <utility>

namespace aifriends::installer
{
namespace
{
class RegistryKey final
{
public:
    explicit RegistryKey(HKEY value = nullptr) noexcept : value_(value) {}
    ~RegistryKey()
    {
        if (value_ != nullptr)
        {
            RegCloseKey(value_);
        }
    }

    RegistryKey(const RegistryKey&) = delete;
    RegistryKey& operator=(const RegistryKey&) = delete;

    [[nodiscard]] HKEY Get() const noexcept { return value_; }

private:
    HKEY value_ = nullptr;
};

[[noreturn]] void ThrowRegistryError(LSTATUS error, const char* operation)
{
    throw std::system_error(
        static_cast<int>(error), std::system_category(), operation);
}

RegistryKey CreateUninstallKey()
{
    HKEY rawKey = nullptr;
    const LSTATUS result = RegCreateKeyExW(
        HKEY_CURRENT_USER,
        InstalledAppsRegistrySubkey,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE | KEY_QUERY_VALUE,
        nullptr,
        &rawKey,
        nullptr);
    if (result != ERROR_SUCCESS)
    {
        ThrowRegistryError(result, "Could not create the uninstall registry key");
    }
    return RegistryKey(rawKey);
}

void SetStringValue(HKEY key, const wchar_t* name, std::wstring_view value)
{
    const std::wstring terminated(value);
    const std::size_t bytes = (terminated.size() + 1U) * sizeof(wchar_t);
    if (bytes > std::numeric_limits<DWORD>::max())
    {
        throw std::length_error("An Installed Apps registry value is too long.");
    }
    const LSTATUS result = RegSetValueExW(
        key,
        name,
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(terminated.c_str()),
        static_cast<DWORD>(bytes));
    if (result != ERROR_SUCCESS)
    {
        ThrowRegistryError(result, "Could not write an Installed Apps string");
    }
}

void SetDwordValue(HKEY key, const wchar_t* name, DWORD value)
{
    const LSTATUS result = RegSetValueExW(
        key,
        name,
        0,
        REG_DWORD,
        reinterpret_cast<const BYTE*>(&value),
        sizeof(value));
    if (result != ERROR_SUCCESS)
    {
        ThrowRegistryError(result, "Could not write an Installed Apps DWORD");
    }
}

std::optional<std::filesystem::path> ReadPathValue(
    HKEY key,
    const wchar_t* name)
{
    DWORD type = REG_NONE;
    DWORD byteCount = 0;
    LSTATUS result = RegQueryValueExW(
        key, name, nullptr, &type, nullptr, &byteCount);
    if (result == ERROR_FILE_NOT_FOUND)
    {
        return std::nullopt;
    }
    if (result != ERROR_SUCCESS)
    {
        ThrowRegistryError(result, "Could not query an Installed Apps value");
    }
    if ((type != REG_SZ && type != REG_EXPAND_SZ)
        || byteCount == 0
        || byteCount % sizeof(wchar_t) != 0)
    {
        throw std::runtime_error("The registered install location is malformed.");
    }

    std::vector<wchar_t> value(
        static_cast<std::size_t>(byteCount / sizeof(wchar_t)) + 1U, L'\0');
    result = RegQueryValueExW(
        key,
        name,
        nullptr,
        &type,
        reinterpret_cast<BYTE*>(value.data()),
        &byteCount);
    if (result != ERROR_SUCCESS)
    {
        ThrowRegistryError(result, "Could not read an Installed Apps value");
    }
    value.back() = L'\0';

    if (type == REG_EXPAND_SZ)
    {
        const DWORD required = ExpandEnvironmentStringsW(
            value.data(), nullptr, 0);
        if (required == 0)
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "Could not expand the registered install location");
        }
        std::vector<wchar_t> expanded(required, L'\0');
        if (ExpandEnvironmentStringsW(
                value.data(), expanded.data(), required) == 0)
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "Could not expand the registered install location");
        }
        return std::filesystem::path(expanded.data());
    }
    return std::filesystem::path(value.data());
}
}

InstalledAppRegistrySnapshot CaptureInstalledAppRegistry()
{
    HKEY rawKey = nullptr;
    const LSTATUS openResult = RegOpenKeyExW(
        HKEY_CURRENT_USER,
        InstalledAppsRegistrySubkey,
        0,
        KEY_QUERY_VALUE,
        &rawKey);
    if (openResult == ERROR_FILE_NOT_FOUND
        || openResult == ERROR_PATH_NOT_FOUND)
    {
        return {};
    }
    if (openResult != ERROR_SUCCESS)
    {
        ThrowRegistryError(
            openResult, "Could not snapshot the uninstall registry key");
    }
    RegistryKey key(rawKey);

    DWORD valueCount = 0;
    DWORD maximumNameLength = 0;
    DWORD maximumDataLength = 0;
    const LSTATUS infoResult = RegQueryInfoKeyW(
        key.Get(),
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        nullptr,
        &valueCount,
        &maximumNameLength,
        &maximumDataLength,
        nullptr,
        nullptr);
    if (infoResult != ERROR_SUCCESS)
    {
        ThrowRegistryError(
            infoResult, "Could not inspect the uninstall registry key");
    }

    InstalledAppRegistrySnapshot snapshot;
    snapshot.existed = true;
    snapshot.values.reserve(valueCount);
    for (DWORD index = 0; index < valueCount; ++index)
    {
        std::vector<wchar_t> name(
            static_cast<std::size_t>(maximumNameLength) + 2U, L'\0');
        std::vector<std::byte> data(
            std::max<std::size_t>(1U, maximumDataLength));
        DWORD nameLength = static_cast<DWORD>(name.size());
        DWORD dataLength = static_cast<DWORD>(data.size());
        DWORD type = REG_NONE;
        const LSTATUS enumerateResult = RegEnumValueW(
            key.Get(),
            index,
            name.data(),
            &nameLength,
            nullptr,
            &type,
            reinterpret_cast<BYTE*>(data.data()),
            &dataLength);
        if (enumerateResult != ERROR_SUCCESS)
        {
            ThrowRegistryError(
                enumerateResult, "Could not snapshot an uninstall value");
        }
        data.resize(dataLength);
        snapshot.values.push_back({
            std::wstring(name.data(), nameLength), type, std::move(data)});
    }
    return snapshot;
}

void RestoreInstalledAppRegistryStrict(const InstalledAppRegistrySnapshot& snapshot)
{
    DeleteInstalledAppRegistry();
    if (!snapshot.existed) return;
    RegistryKey key = CreateUninstallKey();
    for (const RegistryValueSnapshot& value : snapshot.values)
    {
        const LSTATUS result = RegSetValueExW(key.Get(), value.name.c_str(), 0,
            value.type, reinterpret_cast<const BYTE*>(value.data.data()),
            static_cast<DWORD>(value.data.size()));
        if (result != ERROR_SUCCESS)
            ThrowRegistryError(result, "Could not restore an Installed Apps value");
    }
    const LSTATUS result = RegFlushKey(key.Get());
    if (result != ERROR_SUCCESS)
        ThrowRegistryError(result, "Could not persist the restored Installed Apps entry");
}

void RestoreInstalledAppRegistry(
    const InstalledAppRegistrySnapshot& snapshot) noexcept
{
    try { RestoreInstalledAppRegistryStrict(snapshot); }
    catch (...) {}
}

void WriteInstalledAppRegistry(
    const std::filesystem::path& installRoot,
    const ProductVersion& productVersion,
    std::uint64_t installedBytes)
{
    DeleteInstalledAppRegistry();
    RegistryKey key = CreateUninstallKey();
    const InstalledAppValues values = BuildInstalledAppValues(
        installRoot, productVersion, installedBytes);

    SetStringValue(key.Get(), L"DisplayName", values.displayName);
    SetStringValue(key.Get(), L"DisplayVersion", values.displayVersion);
    SetStringValue(key.Get(), L"Publisher", values.publisher);
    SetStringValue(key.Get(), L"InstallLocation", values.installLocation);
    SetStringValue(key.Get(), L"DisplayIcon", values.displayIcon);
    SetStringValue(key.Get(), L"UninstallString", values.uninstallString);
    SetDwordValue(key.Get(), L"NoModify", values.noModify);
    SetDwordValue(key.Get(), L"NoRepair", values.noRepair);
    SetDwordValue(
        key.Get(), L"EstimatedSize", values.estimatedSizeKilobytes);
    const LSTATUS result = RegFlushKey(key.Get());
    if (result != ERROR_SUCCESS)
        ThrowRegistryError(result, "Could not persist the Installed Apps entry");
}

void DeleteInstalledAppRegistry()
{
    const LSTATUS result = RegDeleteTreeW(
        HKEY_CURRENT_USER, InstalledAppsRegistrySubkey);
    if (result != ERROR_SUCCESS
        && result != ERROR_FILE_NOT_FOUND
        && result != ERROR_PATH_NOT_FOUND)
    {
        ThrowRegistryError(result, "Could not remove the Installed Apps entry");
    }
}

void DeleteInstalledAppRegistryNoThrow() noexcept
{
    try
    {
        DeleteInstalledAppRegistry();
    }
    catch (...)
    {
    }
}

std::optional<std::filesystem::path> ReadRegisteredInstallLocation()
{
    HKEY rawKey = nullptr;
    const LSTATUS result = RegOpenKeyExW(
        HKEY_CURRENT_USER,
        InstalledAppsRegistrySubkey,
        0,
        KEY_QUERY_VALUE,
        &rawKey);
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND)
    {
        return std::nullopt;
    }
    if (result != ERROR_SUCCESS)
    {
        ThrowRegistryError(result, "Could not open the Installed Apps entry");
    }
    RegistryKey key(rawKey);
    return ReadPathValue(key.Get(), L"InstallLocation");
}

void DeleteAutoStartupEntry()
{
    HKEY rawKey = nullptr;
    const LSTATUS openResult = RegOpenKeyExW(
        HKEY_CURRENT_USER,
        AutoStartupRegistrySubkey,
        0,
        KEY_SET_VALUE,
        &rawKey);
    if (openResult == ERROR_FILE_NOT_FOUND
        || openResult == ERROR_PATH_NOT_FOUND)
    {
        return;
    }
    if (openResult != ERROR_SUCCESS)
    {
        ThrowRegistryError(openResult, "Could not open the startup registry key");
    }
    RegistryKey key(rawKey);
    const LSTATUS deleteResult =
        RegDeleteValueW(key.Get(), AutoStartupValueName);
    if (deleteResult != ERROR_SUCCESS
        && deleteResult != ERROR_FILE_NOT_FOUND)
    {
        ThrowRegistryError(deleteResult, "Could not remove the startup entry");
    }
}
}
