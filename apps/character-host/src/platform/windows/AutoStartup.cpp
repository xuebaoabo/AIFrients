#include "platform/windows/AutoStartup.h"
#include "platform/windows/ProcessIsolationPolicy.h"

#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <stdexcept>
#include <utility>
#include <vector>

namespace
{
constexpr wchar_t RunKeyPath[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t RunValueName[] = L"AI Friends Next";

class RegistryKey final
{
public:
    explicit RegistryKey(HKEY value = nullptr) noexcept
        : value_(value)
    {
    }

    ~RegistryKey()
    {
        if (value_ != nullptr)
        {
            RegCloseKey(value_);
        }
    }

    RegistryKey(const RegistryKey&) = delete;
    RegistryKey& operator=(const RegistryKey&) = delete;

    [[nodiscard]] HKEY Get() const noexcept
    {
        return value_;
    }

private:
    HKEY value_ = nullptr;
};

void LogRegistryFailure(std::wstring_view operation, LSTATUS error) noexcept
{
    DesktopPresentationDebugLog::Write(
        std::wstring(L"Auto startup ") + std::wstring(operation)
        + L" failed; Win32 error=" + std::to_wstring(error) + L".");
}

bool ReadRunCommand(std::optional<std::wstring>& command, bool logFailures = true)
{
    if (aifriends::platform::IsProcessIsolated()) return false;
    command.reset();
    HKEY rawKey = nullptr;
    const LSTATUS openResult = RegOpenKeyExW(
        HKEY_CURRENT_USER,
        RunKeyPath,
        0,
        KEY_QUERY_VALUE,
        &rawKey);
    if (openResult == ERROR_FILE_NOT_FOUND
        || openResult == ERROR_PATH_NOT_FOUND)
    {
        return true;
    }
    if (openResult != ERROR_SUCCESS)
    {
        if (logFailures) LogRegistryFailure(L"registry open", openResult);
        return false;
    }
    RegistryKey key(rawKey);

    DWORD type = 0;
    DWORD byteCount = 0;
    LSTATUS queryResult = RegQueryValueExW(
        key.Get(),
        RunValueName,
        nullptr,
        &type,
        nullptr,
        &byteCount);
    if (queryResult == ERROR_FILE_NOT_FOUND)
    {
        return true;
    }
    if (queryResult != ERROR_SUCCESS)
    {
        if (logFailures) LogRegistryFailure(L"registry query", queryResult);
        return false;
    }
    if (type != REG_SZ || byteCount % sizeof(wchar_t) != 0)
    {
        command = L"";
        return true;
    }

    std::vector<wchar_t> buffer(
        static_cast<std::size_t>(byteCount / sizeof(wchar_t)) + 1U,
        L'\0');
    queryResult = RegQueryValueExW(
        key.Get(),
        RunValueName,
        nullptr,
        &type,
        reinterpret_cast<BYTE*>(buffer.data()),
        &byteCount);
    if (queryResult != ERROR_SUCCESS)
    {
        if (logFailures) LogRegistryFailure(L"registry value read", queryResult);
        return false;
    }
    command = std::wstring(buffer.data());
    return true;
}

bool WriteRunCommand(std::wstring_view command) noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return false;
    HKEY rawKey = nullptr;
    DWORD disposition = 0;
    const LSTATUS createResult = RegCreateKeyExW(
        HKEY_CURRENT_USER,
        RunKeyPath,
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_SET_VALUE,
        nullptr,
        &rawKey,
        &disposition);
    if (createResult != ERROR_SUCCESS)
    {
        LogRegistryFailure(L"registry key creation", createResult);
        return false;
    }
    RegistryKey key(rawKey);

    const DWORD byteCount = static_cast<DWORD>(
        (command.size() + 1U) * sizeof(wchar_t));
    const LSTATUS writeResult = RegSetValueExW(
        key.Get(),
        RunValueName,
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(command.data()),
        byteCount);
    if (writeResult != ERROR_SUCCESS)
    {
        LogRegistryFailure(L"registry value write", writeResult);
        return false;
    }
    return true;
}

bool RemoveRunCommand() noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return false;
    HKEY rawKey = nullptr;
    const LSTATUS openResult = RegOpenKeyExW(
        HKEY_CURRENT_USER,
        RunKeyPath,
        0,
        KEY_SET_VALUE,
        &rawKey);
    if (openResult == ERROR_FILE_NOT_FOUND
        || openResult == ERROR_PATH_NOT_FOUND)
    {
        return true;
    }
    if (openResult != ERROR_SUCCESS)
    {
        LogRegistryFailure(L"registry open for removal", openResult);
        return false;
    }
    RegistryKey key(rawKey);

    const LSTATUS deleteResult = RegDeleteValueW(key.Get(), RunValueName);
    if (deleteResult != ERROR_SUCCESS && deleteResult != ERROR_FILE_NOT_FOUND)
    {
        LogRegistryFailure(L"registry value removal", deleteResult);
        return false;
    }
    return true;
}

AutoStartupSystemOperations CreateRegistryOperations()
{
    return {
        [](std::optional<std::wstring>& command) { return ReadRunCommand(command); },
        WriteRunCommand,
        RemoveRunCommand,
    };
}
}

AutoStartupStatus AutoStartup::ReadStatus(
    const std::filesystem::path& executablePath) noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return {};
    try
    {
        std::optional<std::wstring> command;
        if (!ReadRunCommand(command, false)) return {};
        return {true, command.has_value(), command == BuildCommandLine(executablePath)};
    }
    catch (...)
    {
        return {};
    }
}

std::wstring AutoStartup::BuildCommandLine(
    const std::filesystem::path& executablePath)
{
    const std::wstring path = executablePath.wstring();
    if (path.empty() || path.find(L'"') != std::wstring::npos)
    {
        throw std::invalid_argument("Auto startup executable path is invalid.");
    }
    return L"\"" + path + L"\"";
}

bool AutoStartup::Apply(
    bool enabled,
    const std::filesystem::path& executablePath) noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return false;
    return Apply(enabled, executablePath, CreateRegistryOperations());
}

bool AutoStartup::Reconcile(
    bool enabled,
    const std::filesystem::path& executablePath) noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return false;
    const bool reconciled = Apply(enabled, executablePath);
    DesktopPresentationDebugLog::Write(
        reconciled
            ? L"Auto startup system state matches the saved setting."
            : L"Auto startup system state could not be reconciled with the saved setting.");
    return reconciled;
}

bool AutoStartup::Apply(
    bool enabled,
    const std::filesystem::path& executablePath,
    const AutoStartupSystemOperations& operations) noexcept
{
    if (aifriends::platform::IsProcessIsolated()) return false;
    try
    {
        if (!operations.readCommand || !operations.writeCommand
            || !operations.removeCommand)
        {
            return false;
        }

        const std::wstring desiredCommand = BuildCommandLine(executablePath);
        std::optional<std::wstring> currentCommand;
        if (!operations.readCommand(currentCommand))
        {
            return false;
        }

        if (enabled)
        {
            if (currentCommand != desiredCommand
                && !operations.writeCommand(desiredCommand))
            {
                return false;
            }
        }
        else if (currentCommand.has_value() && !operations.removeCommand())
        {
            return false;
        }

        currentCommand.reset();
        if (!operations.readCommand(currentCommand))
        {
            return false;
        }
        return enabled
            ? currentCommand == desiredCommand
            : !currentCommand.has_value();
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Auto startup update failed before system state could be verified.");
        return false;
    }
}
