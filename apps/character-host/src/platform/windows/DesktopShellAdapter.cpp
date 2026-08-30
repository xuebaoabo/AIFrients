#include "platform/windows/DesktopShellAdapter.h"

#include "platform/windows/DesktopPresentationDebugLog.h"

#include <cstdint>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>

namespace
{
constexpr wchar_t ProgmanClassName[] = L"Progman";
constexpr wchar_t DefViewClassName[] = L"SHELLDLL_DefView";
constexpr wchar_t WorkerWClassName[] = L"WorkerW";

// Undocumented Windows Shell implementation detail used to request the
// desktop WorkerW hierarchy. SendMessageTimeout prevents a hung Explorer
// process from blocking the character host indefinitely.
constexpr UINT WorkerWInitializationMessage = 0x052C;
constexpr WPARAM WorkerWInitializationRequest = 0x0D;
constexpr UINT WorkerWInitializationTimeoutMilliseconds = 1000;

struct DefViewSearch final
{
    HWND host = nullptr;
    HWND defView = nullptr;
};

BOOL CALLBACK FindDefViewHost(HWND windowHandle, LPARAM parameter)
{
    auto* search = reinterpret_cast<DefViewSearch*>(parameter);
    const HWND defView = FindWindowExW(
        windowHandle,
        nullptr,
        DefViewClassName,
        nullptr);
    if (defView == nullptr)
    {
        return TRUE;
    }

    search->host = windowHandle;
    search->defView = defView;
    return FALSE;
}

LONG_PTR GetWindowLongChecked(HWND windowHandle, int index, const char* stage)
{
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR value = GetWindowLongPtrW(windowHandle, index);
    const DWORD error = GetLastError();
    if (value == 0 && error != ERROR_SUCCESS)
    {
        DesktopPresentationDebugLog::WriteWin32Failure(
            L"GetWindowLongPtrW while resolving Desktop Shell",
            error);
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            stage);
    }
    return value;
}

HWND FindWallpaperWorkerAfter(HWND defViewHost)
{
    HWND worker = FindWindowExW(nullptr, defViewHost, WorkerWClassName, nullptr);
    while (worker != nullptr)
    {
        const HWND nestedDefView = FindWindowExW(
            worker,
            nullptr,
            DefViewClassName,
            nullptr);
        if (nestedDefView == nullptr)
        {
            return worker;
        }

        worker = FindWindowExW(nullptr, worker, WorkerWClassName, nullptr);
    }

    return nullptr;
}

void DebugShellContext(const DesktopShellContext& context)
{
    const wchar_t* modeName = context.mode == DesktopShellMode::RaisedDesktop
        ? L"RaisedDesktop"
        : L"LegacyWorkerW";
    std::wostringstream message;
    message << L"Detected shell mode: " << modeName
            << L"\nProgman HWND: 0x" << std::hex
            << reinterpret_cast<std::uintptr_t>(context.progman)
            << L"\nDefView HWND: 0x"
            << reinterpret_cast<std::uintptr_t>(context.defView)
            << L"\nWorkerW HWND: 0x"
            << reinterpret_cast<std::uintptr_t>(context.workerW)
            << L"\nDesktopParent HWND: 0x"
            << reinterpret_cast<std::uintptr_t>(context.desktopParent)
            << L"\n";
    DesktopPresentationDebugLog::Write(message.str());
    DesktopPresentationDebugLog::LogWindowState(L"DesktopShell Progman", context.progman);
    DesktopPresentationDebugLog::LogWindowState(L"DesktopShell DefView", context.defView);
    DesktopPresentationDebugLog::LogWindowState(L"DesktopShell WorkerW", context.workerW);
    DesktopPresentationDebugLog::LogWindowState(
        L"DesktopShell DesktopParent",
        context.desktopParent);
}

void SendWorkerWInitializationMessage(HWND progman, LPARAM phase)
{
    DWORD_PTR result = 0;
    SetLastError(ERROR_SUCCESS);
    if (SendMessageTimeoutW(
            progman,
            WorkerWInitializationMessage,
            WorkerWInitializationRequest,
            phase,
            SMTO_ABORTIFHUNG | SMTO_NORMAL,
            WorkerWInitializationTimeoutMilliseconds,
            &result) == 0)
    {
        DWORD error = GetLastError();
        if (error == ERROR_SUCCESS)
        {
            error = ERROR_TIMEOUT;
        }
        DesktopPresentationDebugLog::WriteWin32Failure(
            L"SendMessageTimeoutW WorkerW initialization",
            error);
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "WorkerW initialization message failed");
    }
}
}

bool DesktopShellContext::IsValid() const noexcept
{
    return IsWindow(progman)
        && IsWindow(defView)
        && IsWindow(workerW)
        && IsWindow(desktopParent);
}

DesktopShellContext DesktopShellAdapter::Resolve() const
{
    DesktopShellContext context;
    if (TryResolve(context))
    {
        DebugShellContext(context);
        return context;
    }

    const HWND progman = FindWindowW(ProgmanClassName, nullptr);
    if (!IsWindow(progman))
    {
        DesktopPresentationDebugLog::Write(
            L"Desktop Shell resolve failed: Progman was not found.");
        throw std::runtime_error("Desktop Shell resolve failed: Progman was not found.");
    }

    RequestWorkerWInitialization(progman);
    if (!TryResolve(context))
    {
        DesktopPresentationDebugLog::Write(
            L"Desktop Shell resolve failed after WorkerW initialization.");
        throw std::runtime_error(
            "Desktop Shell resolve failed after WorkerW initialization.");
    }

    DebugShellContext(context);
    return context;
}

bool DesktopShellAdapter::TryResolve(DesktopShellContext& context)
{
    const HWND progman = FindWindowW(ProgmanClassName, nullptr);
    if (!IsWindow(progman))
    {
        return false;
    }

    return TryResolveRaisedDesktop(progman, context)
        || TryResolveLegacyWorkerW(progman, context);
}

bool DesktopShellAdapter::TryResolveRaisedDesktop(
    HWND progman,
    DesktopShellContext& context)
{
    const HWND defView = FindWindowExW(progman, nullptr, DefViewClassName, nullptr);
    const HWND workerW = FindWindowExW(progman, nullptr, WorkerWClassName, nullptr);
    if (!IsWindow(defView) || !IsWindow(workerW))
    {
        return false;
    }

    const DWORD extendedStyle = static_cast<DWORD>(GetWindowLongChecked(
        progman,
        GWL_EXSTYLE,
        "GetWindowLongPtrW for Progman extended style failed"));
    if ((extendedStyle & WS_EX_NOREDIRECTIONBITMAP) == 0)
    {
        return false;
    }

    context = DesktopShellContext{
        DesktopShellMode::RaisedDesktop,
        progman,
        defView,
        workerW,
        progman};
    return context.IsValid();
}

bool DesktopShellAdapter::TryResolveLegacyWorkerW(
    HWND progman,
    DesktopShellContext& context)
{
    DefViewSearch search;
    EnumWindows(&FindDefViewHost, reinterpret_cast<LPARAM>(&search));
    if (!IsWindow(search.host) || !IsWindow(search.defView))
    {
        return false;
    }

    const HWND wallpaperWorker = FindWallpaperWorkerAfter(search.host);
    if (!IsWindow(wallpaperWorker) || wallpaperWorker == search.host)
    {
        return false;
    }

    context = DesktopShellContext{
        DesktopShellMode::LegacyWorkerW,
        progman,
        search.defView,
        wallpaperWorker,
        wallpaperWorker};
    return context.IsValid();
}

void DesktopShellAdapter::RequestWorkerWInitialization(HWND progman)
{
    SendWorkerWInitializationMessage(progman, 0);
    SendWorkerWInitializationMessage(progman, 1);
}
