#include "app/CharacterApplication.h"
#include "platform/windows/FloatingToolVisuals.h"
#include "diagnostics/LocalProductEvents.h"

#include <Windows.h>
#include <objbase.h>

#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>

namespace
{
constexpr wchar_t CharacterHostRunningMutexName[] =
    L"Local\\AIFriendsNext.CharacterHost";

// The native installer and uninstaller use this mutex to detect every running
// CharacterHost instance. Let Windows release it only after the process exits.
HANDLE characterHostRunningMutex = nullptr;

void CreateCharacterHostRunningMutex() noexcept
{
    characterHostRunningMutex = CreateMutexW(
        nullptr,
        FALSE,
        CharacterHostRunningMutexName);
    if (characterHostRunningMutex == nullptr)
    {
        OutputDebugStringW(
            L"CharacterHost running mutex creation failed; application startup will continue.\n");
    }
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

void ReportFatalError(const char* message) noexcept
{
    const char* safeMessage = message != nullptr ? message : "Unknown fatal error.";
    wchar_t wideMessage[4096]{};
    if (MultiByteToWideChar(
            CP_ACP,
            0,
            safeMessage,
            -1,
            wideMessage,
            static_cast<int>(_countof(wideMessage))) == 0)
    {
        constexpr wchar_t FallbackMessage[] = L"The character host failed to start.";
        CopyMemory(wideMessage, FallbackMessage, sizeof(FallbackMessage));
    }

    OutputDebugStringW(wideMessage);
    OutputDebugStringW(L"\n");
    MessageBoxW(
        nullptr,
        wideMessage,
        L"AI Friends Character Host",
        MB_OK | MB_ICONERROR);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand)
{
    try
    {
        CreateCharacterHostRunningMutex();
        EnablePerMonitorDpiAwareness();
        int exitCode = EXIT_FAILURE;
        {
            ComApartment comApartment;
            CharacterApplication application;
            exitCode = application.Run(instance, showCommand);
        }
        LocalProductEvents::Instance().Finish(exitCode == EXIT_SUCCESS);
        LocalProductEvents::Instance().Shutdown();
        return exitCode;
    }
    catch (const std::exception& exception)
    {
        LocalProductEvents::Instance().Finish(false, ProductEventReason::MainStdException);
        ReportFatalError(exception.what());
        LocalProductEvents::Instance().Shutdown();
        return EXIT_FAILURE;
    }
    catch (...)
    {
        LocalProductEvents::Instance().Finish(false, ProductEventReason::MainUnknownException);
        ReportFatalError("The character host failed with an unknown error.");
        LocalProductEvents::Instance().Shutdown();
        return EXIT_FAILURE;
    }
}
