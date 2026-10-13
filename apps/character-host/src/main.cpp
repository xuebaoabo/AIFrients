#include "app/CharacterApplication.h"
#include "platform/windows/FloatingToolVisuals.h"
#include "platform/windows/ApplicationPaths.h"
#include "platform/windows/IsolatedSessionOptions.h"
#include "platform/windows/HostWriteProtection.h"
#include "platform/windows/LocalAppDataPaths.h"
#include "platform/windows/ProcessIsolationPolicy.h"
#include "diagnostics/LocalProductEvents.h"
#include "../../../shared/platform/WindowsMaintenanceLock.h"

#include <Windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <cstdlib>
#include <iomanip>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
constexpr wchar_t CharacterHostRunningMutexName[] =
    L"Local\\AIFriendsNext.CharacterHost";

// The native installer and uninstaller use this mutex to detect every running
// CharacterHost instance. Let Windows release it only after the process exits.
HANDLE characterHostRunningMutex = nullptr;
HANDLE characterHostUserRunningMutex = nullptr;

void CreateCharacterHostRunningMutex()
{
    // Publish our running marker before releasing the same lock that protects
    // installer commits. A startup cannot slip between its check and rename.
    aifriends::platform::WindowsMaintenanceLock startupGate;
    characterHostRunningMutex = CreateMutexW(
        nullptr,
        FALSE,
        CharacterHostRunningMutexName);
    const DWORD markerError = GetLastError();
    if (characterHostRunningMutex == nullptr)
    {
        throw std::system_error(markerError, std::system_category(),
            "Could not publish the application running state");
    }
    const std::wstring userMutexName =
        aifriends::platform::ProductMutexName(L"CharacterHost.Active");
    characterHostUserRunningMutex = aifriends::platform::AcquireRunningMarker(userMutexName);
}

class ComApartment final
{
public:
    ComApartment()
    {
        const HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (FAILED(result))
        {
            std::ostringstream message;
            message << "COM initialization failed (HRESULT 0x"
                    << std::hex << std::uppercase << static_cast<unsigned long>(result) << ").";
            throw std::runtime_error(message.str());
        }

        initialized_ = true;
    }

    ~ComApartment()
    {
        if (initialized_)
        {
            FloatingToolVisuals::ReleaseResources();
            CoUninitialize();
        }
    }

    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

private:
    bool initialized_ = false;
};

void EnablePerMonitorDpiAwareness()
{
    if (SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
    {
        return;
    }

    const DWORD error = GetLastError();
    if (error == ERROR_ACCESS_DENIED)
    {
        OutputDebugStringW(
            L"DPI awareness was already configured before application startup.\n");
        return;
    }

    std::ostringstream message;
    message << "Per-monitor V2 DPI initialization failed (Win32 error " << error << ").";
    throw std::runtime_error(message.str());
}

void ReportFatalError(const char* message, bool showDialog = true) noexcept
{
    const char* safeMessage = message != nullptr ? message : "Unknown fatal error.";
    wchar_t wideMessage[4096]{};
    if (MultiByteToWideChar(
            CP_UTF8,
            MB_ERR_INVALID_CHARS,
            safeMessage,
            -1,
            wideMessage,
            static_cast<int>(_countof(wideMessage))) == 0)
    {
        if (MultiByteToWideChar(CP_ACP, 0, safeMessage, -1,
                wideMessage, static_cast<int>(_countof(wideMessage))) == 0)
        {
            constexpr wchar_t FallbackMessage[] = L"小棉暂时无法启动，请稍后重试。";
            CopyMemory(wideMessage, FallbackMessage, sizeof(FallbackMessage));
        }
    }

    OutputDebugStringW(wideMessage);
    OutputDebugStringW(L"\n");
    if (showDialog) MessageBoxW(
        nullptr,
        wideMessage,
        L"AI Friends Character Host",
        MB_OK | MB_ICONERROR);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    bool applicationStarted = false;
    bool startupCheck = false;
    std::unique_ptr<IsolatedSessionLock> isolatedLock;
    std::unique_ptr<aifriends::platform::HostProfileWriteLock> normalWriteLock;
    try
    {
        int argumentCount = 0;
        wchar_t** rawArguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
        if (!rawArguments) throw std::runtime_error("Command line could not be parsed.");
        std::vector<std::wstring> arguments;
        try
        {
            for (int index = 1; index < argumentCount; ++index)
                arguments.emplace_back(rawArguments[index]);
        }
        catch (...) { LocalFree(rawArguments); throw; }
        LocalFree(rawArguments);
        for (const auto& argument : arguments)
        {
            for (const std::wstring_view checkArgument :
                {std::wstring_view(L"--isolated-startup-check"), std::wstring_view(L"--isolated-resource-check"),
                 std::wstring_view(L"--isolated-display-check")})
            {
                const auto checkLength = static_cast<int>(checkArgument.size());
                if (argument.size() >= checkArgument.size() && CompareStringOrdinal(
                    argument.data(), checkLength, checkArgument.data(), checkLength, TRUE) == CSTR_EQUAL)
                    startupCheck = true;
            }
        }
        const auto executablePath = GetApplicationExecutablePath();
        HostLaunchOptions options = ParseHostLaunchOptions(arguments, executablePath);
        startupCheck = options.isolatedStartupCheck;
        if (options.IsIsolated())
        {
            isolatedLock = std::make_unique<IsolatedSessionLock>(options, executablePath);
            options.isolatedDataRoot = isolatedLock->GetDataRoot();
            aifriends::platform::EnableProcessIsolation();
            if (startupCheck) showCommand = SW_HIDE;
        }
        else
        {
            CreateCharacterHostRunningMutex();
            normalWriteLock = std::make_unique<aifriends::platform::HostProfileWriteLock>(
                GetAIFriendsAppDataLayout().rootDirectory);
        }
        EnablePerMonitorDpiAwareness();
        int exitCode = EXIT_FAILURE;
        {
            ComApartment comApartment;
            CharacterApplication application;
            applicationStarted = true;
            exitCode = application.Run(instance, showCommand, options,
                normalWriteLock
                    ? std::optional<std::filesystem::path>(normalWriteLock->GetPhysicalDataRoot())
                    : std::nullopt);
        }
        LocalProductEvents::Instance().Finish(exitCode == EXIT_SUCCESS);
        LocalProductEvents::Instance().Shutdown();
        return exitCode;
    }
    catch (const std::exception& exception)
    {
        if (applicationStarted)
            LocalProductEvents::Instance().Finish(false, ProductEventReason::MainStdException);
        ReportFatalError(exception.what(), !startupCheck);
        if (applicationStarted) LocalProductEvents::Instance().Shutdown();
        return EXIT_FAILURE;
    }
    catch (...)
    {
        if (applicationStarted)
            LocalProductEvents::Instance().Finish(false, ProductEventReason::MainUnknownException);
        ReportFatalError("The character host failed with an unknown error.", !startupCheck);
        if (applicationStarted) LocalProductEvents::Instance().Shutdown();
        return EXIT_FAILURE;
    }
}
