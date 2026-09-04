#include "UninstallerOperations.h"

#include "CharacterHostProcess.h"
#include "InstallerFileOperations.h"
#include "InstallerRegistry.h"
#include "InstallerShortcut.h"
#include "installer/InstallerSafetyPolicy.h"
#include "installer/InstallerProductModel.h"

#include <Windows.h>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <system_error>
#include <vector>

namespace aifriends::installer
{
namespace
{
[[noreturn]] void ThrowLastError(const char* operation)
{
    throw std::system_error(
        static_cast<int>(GetLastError()), std::system_category(), operation);
}

bool EqualsIgnoreCase(std::wstring_view left, std::wstring_view right) noexcept
{
    if (left.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)())
        || right.size() > static_cast<std::size_t>((std::numeric_limits<int>::max)()))
    {
        return false;
    }
    return CompareStringOrdinal(
        left.data(),
        static_cast<int>(left.size()),
        right.data(),
        static_cast<int>(right.size()),
        TRUE) == CSTR_EQUAL;
}

std::wstring QuoteArgument(std::wstring_view argument)
{
    if (argument.empty())
    {
        return L"\"\"";
    }
    if (argument.find_first_of(L" \t\n\v\"") == std::wstring_view::npos)
    {
        return std::wstring(argument);
    }

    std::wstring quoted(1, L'\"');
    std::size_t backslashes = 0;
    for (const wchar_t character : argument)
    {
        if (character == L'\\')
        {
            ++backslashes;
            continue;
        }
        if (character == L'\"')
        {
            quoted.append(backslashes * 2U + 1U, L'\\');
            quoted.push_back(L'\"');
            backslashes = 0;
            continue;
        }
        quoted.append(backslashes, L'\\');
        backslashes = 0;
        quoted.push_back(character);
    }
    quoted.append(backslashes * 2U, L'\\');
    quoted.push_back(L'\"');
    return quoted;
}

DWORD ParseProcessId(std::wstring_view value)
{
    if (value.empty())
    {
        throw std::invalid_argument("The cleanup process id is empty.");
    }
    unsigned long long result = 0;
    for (const wchar_t character : value)
    {
        if (character < L'0' || character > L'9')
        {
            throw std::invalid_argument("The cleanup process id is invalid.");
        }
        const unsigned int digit = static_cast<unsigned int>(character - L'0');
        if (result
            > ((std::numeric_limits<DWORD>::max)() - digit) / 10ULL)
        {
            throw std::out_of_range("The cleanup process id is too large.");
        }
        result = result * 10ULL + digit;
    }
    if (result == 0)
    {
        throw std::invalid_argument("The cleanup process id must not be zero.");
    }
    return static_cast<DWORD>(result);
}

void ValidateRegisteredRoot(
    const std::filesystem::path& installRoot,
    const ProductPaths& paths)
{
    ValidateInstallRoot(installRoot, paths.localAppData);
    const std::optional<std::filesystem::path> registered =
        ReadRegisteredInstallLocation();
    if (!registered.has_value() || !PathsEqual(*registered, installRoot))
    {
        throw std::invalid_argument(
            "The requested cleanup root does not match the registered installation.");
    }
}

void ValidateInstalledUninstaller(
    const std::filesystem::path& executable,
    const ProductPaths& paths)
{
    if (!PathsEqual(executable.parent_path(), paths.installRoot)
        || !EqualsIgnoreCase(
            executable.filename().native(), UninstallerExecutableName))
    {
        throw std::invalid_argument(
            "The uninstaller is not running from the registered product directory.");
    }
    ValidateRegisteredRoot(paths.installRoot, paths);
}

bool IsTemporaryUninstallerName(std::wstring_view name) noexcept
{
    constexpr std::wstring_view Prefix = L"AIFriendsNext-Uninstall-";
    constexpr std::wstring_view Extension = L".exe";
    if (!name.starts_with(Prefix) || !name.ends_with(Extension)
        || name.size() <= Prefix.size() + Extension.size())
    {
        return false;
    }
    const std::wstring_view token = name.substr(
        Prefix.size(), name.size() - Prefix.size() - Extension.size());
    const std::size_t separator = token.find(L'-');
    if (separator == std::wstring_view::npos
        || token.find(L'-', separator + 1U) != std::wstring_view::npos)
    {
        return false;
    }
    const auto isNonzeroDecimal = [](std::wstring_view value) noexcept {
        bool nonzero = false;
        if (value.empty()) return false;
        for (const wchar_t character : value)
        {
            if (character < L'0' || character > L'9') return false;
            nonzero = nonzero || character != L'0';
        }
        return nonzero;
    };
    return isNonzeroDecimal(token.substr(0, separator))
        && isNonzeroDecimal(token.substr(separator + 1U));
}

void ValidateTemporaryCleanupProcess()
{
    const std::filesystem::path executable = GetCurrentExecutablePath();
    const std::filesystem::path temporaryDirectory = GetTemporaryDirectory();
    if (!PathsEqual(executable.parent_path(), temporaryDirectory)
        || !IsTemporaryUninstallerName(executable.filename().native()))
    {
        throw std::invalid_argument(
            "Cleanup mode is restricted to the staged temporary uninstaller.");
    }
}

void WaitForOriginalProcess(DWORD processId)
{
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, processId);
    if (process == nullptr)
    {
        if (GetLastError() == ERROR_INVALID_PARAMETER)
        {
            return;
        }
        ThrowLastError("Could not wait for the installed uninstaller");
    }
    const DWORD waitResult = WaitForSingleObject(process, 60'000);
    const DWORD waitError = waitResult == WAIT_FAILED
        ? GetLastError()
        : ERROR_SUCCESS;
    CloseHandle(process);
    if (waitResult == WAIT_TIMEOUT)
    {
        throw std::runtime_error(
            "The installed uninstaller did not exit within 60 seconds.");
    }
    if (waitResult != WAIT_OBJECT_0)
    {
        SetLastError(waitResult == WAIT_FAILED ? waitError : ERROR_GEN_FAILURE);
        ThrowLastError("Could not wait for the installed uninstaller");
    }
}

void ScheduleTemporarySelfCleanup() noexcept
{
    try
    {
        const std::filesystem::path executable = GetCurrentExecutablePath();
        if (DeleteFileW(executable.c_str()) != FALSE)
        {
            return;
        }
        MoveFileExW(
            executable.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    catch (...)
    {
    }
}

std::wstring DescribeException(const std::exception& exception)
{
    const char* text = exception.what();
    if (text == nullptr || *text == '\0')
    {
        return L"未知错误";
    }
    const int required = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    const UINT codePage = required > 0 ? CP_UTF8 : CP_ACP;
    const int length = MultiByteToWideChar(
        codePage, 0, text, -1, nullptr, 0);
    if (length <= 0)
    {
        return L"未知错误";
    }
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(codePage, 0, text, -1, result.data(), length);
    if (!result.empty() && result.back() == L'\0')
    {
        result.pop_back();
    }
    return result;
}
}

std::optional<CleanupInvocation> ParseCleanupInvocation(
    std::span<const std::wstring> arguments)
{
    if (arguments.size() <= 1U)
    {
        return std::nullopt;
    }
    if (arguments.size() != 5U
        || arguments[1] != L"--cleanup"
        || arguments[3] != L"--wait-pid")
    {
        throw std::invalid_argument("The uninstaller command line is invalid.");
    }
    if (arguments[2].empty())
    {
        throw std::invalid_argument("The cleanup install root is empty.");
    }
    return CleanupInvocation{
        std::filesystem::path(arguments[2]),
        ParseProcessId(arguments[4])};
}

void StartCleanupProcess(const ProductPaths& paths)
{
    const std::filesystem::path executable = GetCurrentExecutablePath();
    ValidateInstalledUninstaller(executable, paths);

    std::filesystem::path temporary;
    for (unsigned int attempt = 0; attempt < 20U; ++attempt)
    {
        temporary = CreateTemporaryUninstallerPath();
        if (CopyFileW(executable.c_str(), temporary.c_str(), TRUE) != FALSE)
        {
            break;
        }
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
        {
            SetLastError(error);
            ThrowLastError("Could not stage the temporary uninstaller");
        }
        temporary.clear();
    }
    if (temporary.empty())
    {
        throw std::runtime_error(
            "Could not reserve a unique temporary uninstaller file.");
    }

    const std::wstring commandLine = QuoteArgument(temporary.native())
        + L" --cleanup " + QuoteArgument(paths.installRoot.native())
        + L" --wait-pid " + std::to_wstring(GetCurrentProcessId());
    std::vector<wchar_t> mutableCommandLine(
        commandLine.begin(), commandLine.end());
    mutableCommandLine.push_back(L'\0');

    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (CreateProcessW(
            temporary.c_str(),
            mutableCommandLine.data(),
            nullptr,
            nullptr,
            FALSE,
            0,
            nullptr,
            GetTemporaryDirectory().c_str(),
            &startup,
            &process) == FALSE)
    {
        const DWORD error = GetLastError();
        DeleteFileW(temporary.c_str());
        SetLastError(error);
        ThrowLastError("Could not start the temporary uninstaller");
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
}

int RunCleanupStage(const CleanupInvocation& invocation)
{
    const ProductPaths paths = ResolveProductPaths();
    bool movedFromInstallRoot = false;
    try
    {
        ValidateTemporaryCleanupProcess();
        ValidateRegisteredRoot(invocation.installRoot, paths);
        WaitForOriginalProcess(invocation.originalProcessId);
        if (!ConfirmCharacterHostStopped(nullptr))
        {
            ScheduleTemporarySelfCleanup();
            return ERROR_CANCELLED;
        }

        // Re-read Installed Apps after the wait and mutex prompt so neither a
        // stale command line nor a changed registration can authorize cleanup.
        ValidateRegisteredRoot(invocation.installRoot, paths);
        const InstallerTransactionPaths transaction =
            CreateUniqueTransactionPaths(paths);
        MoveDirectory(invocation.installRoot, transaction.removalRoot);
        movedFromInstallRoot = true;

        std::wstring cleanupWarning;
        try
        {
            RemoveInstallerWorkingDirectory(
                transaction.removalRoot,
                paths,
                InstallerOwnedDirectoryKind::RemovalStaging);
        }
        catch (const std::exception& exception)
        {
            cleanupWarning += L"\n部分程序文件将在隐藏的清理目录中保留："
                + DescribeException(exception);
        }
        try
        {
            RemoveProductShortcuts(paths);
        }
        catch (const std::exception& exception)
        {
            cleanupWarning += L"\n快捷方式清理失败：" + DescribeException(exception);
        }
        try
        {
            DeleteAutoStartupEntry();
        }
        catch (const std::exception& exception)
        {
            cleanupWarning += L"\n自动启动项清理失败：" + DescribeException(exception);
        }
        try
        {
            DeleteInstalledAppRegistry();
        }
        catch (const std::exception& exception)
        {
            cleanupWarning += L"\nInstalled Apps 清理失败："
                + DescribeException(exception);
        }

        ScheduleTemporarySelfCleanup();
        if (!cleanupWarning.empty())
        {
            const std::wstring message =
                L"AI Friends Next 已从正式安装位置移除，但有清理警告："
                + cleanupWarning;
            MessageBoxW(
                nullptr,
                message.c_str(),
                ProductDisplayName,
                MB_OK | MB_ICONWARNING);
            return EXIT_FAILURE;
        }

        MessageBoxW(
            nullptr,
            L"AI Friends Next 已卸载。\n\n"
            L"你的设置、对话和陪伴数据已保留，以后重新安装可以继续使用。",
            ProductDisplayName,
            MB_OK | MB_ICONINFORMATION);
        return EXIT_SUCCESS;
    }
    catch (const std::exception& exception)
    {
        ScheduleTemporarySelfCleanup();
        const std::wstring message = movedFromInstallRoot
            ? L"卸载未完整结束。应用已离开正式安装位置，但可能仍有程序文件或系统入口需要手动清理。\n\n"
                + DescribeException(exception)
            : L"卸载未开始删除程序目录。你的个人数据没有被触碰。\n\n"
                + DescribeException(exception);
        MessageBoxW(
            nullptr,
            message.c_str(),
            ProductDisplayName,
            MB_OK | MB_ICONERROR);
        return EXIT_FAILURE;
    }
}
}
