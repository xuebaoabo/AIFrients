#include "platform/windows/DesktopPresentationDebugLog.h"

#include <Windows.h>

#include <cstdint>
#include <cwchar>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

namespace
{
constexpr wchar_t DebugLogFileName[] = L"desktop-presentation-debug.txt";

HANDLE logFile = INVALID_HANDLE_VALUE;
std::mutex logMutex;

std::wstring GetWindowClass(HWND windowHandle)
{
    if (windowHandle == nullptr)
    {
        return L"<none>";
    }

    wchar_t className[256]{};
    if (GetClassNameW(windowHandle, className, static_cast<int>(_countof(className))) == 0)
    {
        return L"<unavailable>";
    }
    return className;
}

void AppendHandle(std::wostringstream& message, HWND windowHandle)
{
    message << L"0x" << std::hex << std::uppercase
            << reinterpret_cast<std::uintptr_t>(windowHandle) << std::dec;
}

void AppendRectangle(std::wostringstream& message, const RECT& rectangle)
{
    message << L"[" << rectangle.left << L", " << rectangle.top
            << L", " << rectangle.right << L", " << rectangle.bottom
            << L"] (" << rectangle.right - rectangle.left << L" x "
            << rectangle.bottom - rectangle.top << L")";
}

bool TryReadWindowLong(HWND windowHandle, int index, LONG_PTR& value, DWORD& error) noexcept
{
    SetLastError(ERROR_SUCCESS);
    value = GetWindowLongPtrW(windowHandle, index);
    error = GetLastError();
    return value != 0 || error == ERROR_SUCCESS;
}

std::wstring AddTimestamp(std::wstring_view message)
{
    SYSTEMTIME time{};
    GetLocalTime(&time);

    wchar_t timestamp[64]{};
    swprintf_s(
        timestamp,
        _countof(timestamp),
        L"[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
        time.wYear,
        time.wMonth,
        time.wDay,
        time.wHour,
        time.wMinute,
        time.wSecond,
        time.wMilliseconds);

    std::wstring line(timestamp);
    line.append(message);
    line += L"\r\n";
    return line;
}

void WriteUtf8(HANDLE file, std::wstring_view message) noexcept
{
    if (file == INVALID_HANDLE_VALUE || message.empty())
    {
        return;
    }

    const int byteCount = WideCharToMultiByte(
        CP_UTF8,
        0,
        message.data(),
        static_cast<int>(message.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (byteCount <= 0)
    {
        return;
    }

    std::string bytes(static_cast<std::size_t>(byteCount), '\0');
    if (WideCharToMultiByte(
            CP_UTF8,
            0,
            message.data(),
            static_cast<int>(message.size()),
            bytes.data(),
            byteCount,
            nullptr,
            nullptr) <= 0)
    {
        return;
    }

    DWORD bytesWritten = 0;
    WriteFile(
        file,
        bytes.data(),
        static_cast<DWORD>(bytes.size()),
        &bytesWritten,
        nullptr);
    FlushFileBuffers(file);
}
}

void DesktopPresentationDebugLog::Initialize() noexcept
{
    std::scoped_lock lock(logMutex);
    if (logFile != INVALID_HANDLE_VALUE)
    {
        CloseHandle(logFile);
        logFile = INVALID_HANDLE_VALUE;
    }

    std::vector<wchar_t> executablePath(MAX_PATH);
    DWORD length = 0;
    while (true)
    {
        length = GetModuleFileNameW(
            nullptr,
            executablePath.data(),
            static_cast<DWORD>(executablePath.size()));
        if (length == 0)
        {
            OutputDebugStringW(L"Desktop debug log initialization failed: GetModuleFileNameW.\n");
            return;
        }
        if (length < executablePath.size())
        {
            break;
        }
        executablePath.resize(executablePath.size() * 2);
    }

    std::wstring logPath(executablePath.data(), length);
    const std::size_t separator = logPath.find_last_of(L"\\/");
    if (separator == std::wstring::npos)
    {
        OutputDebugStringW(L"Desktop debug log initialization failed: executable directory missing.\n");
        return;
    }
    logPath.resize(separator + 1);
    logPath += DebugLogFileName;

    logFile = CreateFileW(
        logPath.c_str(),
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (logFile == INVALID_HANDLE_VALUE)
    {
        OutputDebugStringW(L"Desktop debug log initialization failed: CreateFileW.\n");
    }
}

void DesktopPresentationDebugLog::Shutdown() noexcept
{
    std::scoped_lock lock(logMutex);
    if (logFile != INVALID_HANDLE_VALUE)
    {
        CloseHandle(logFile);
        logFile = INVALID_HANDLE_VALUE;
    }
}

void DesktopPresentationDebugLog::Write(std::wstring_view message) noexcept
{
    const std::wstring line = AddTimestamp(message);
    OutputDebugStringW(line.c_str());

    std::scoped_lock lock(logMutex);
    WriteUtf8(logFile, line);
}

void DesktopPresentationDebugLog::WriteWin32Failure(
    std::wstring_view apiName,
    DWORD error) noexcept
{
    std::wostringstream message;
    message << L"Win32 failure: " << apiName << L"; GetLastError=" << error;
    Write(message.str());
}

void DesktopPresentationDebugLog::LogWindowState(
    std::wstring_view stage,
    HWND windowHandle) noexcept
{
    std::wostringstream message;
    message << stage << L"\n  HWND=";
    AppendHandle(message, windowHandle);
    message << L" IsWindow=" << (IsWindow(windowHandle) != FALSE)
            << L" visible=" << (IsWindowVisible(windowHandle) != FALSE)
            << L" enabled=" << (IsWindowEnabled(windowHandle) != FALSE)
            << L" dpi=" << GetDpiForWindow(windowHandle)
            << L" dpiContext=0x" << std::hex << std::uppercase
            << reinterpret_cast<std::uintptr_t>(GetWindowDpiAwarenessContext(windowHandle))
            << std::dec;

    if (!IsWindow(windowHandle))
    {
        Write(message.str());
        return;
    }

    const HWND parent = GetParent(windowHandle);
    const HWND owner = GetWindow(windowHandle, GW_OWNER);
    message << L"\n  class=" << GetWindowClass(windowHandle)
            << L"\n  parent=";
    AppendHandle(message, parent);
    message << L" class=" << GetWindowClass(parent)
            << L"\n  owner=";
    AppendHandle(message, owner);
    message << L" class=" << GetWindowClass(owner);

    LONG_PTR style = 0;
    LONG_PTR extendedStyle = 0;
    DWORD styleError = ERROR_SUCCESS;
    DWORD extendedStyleError = ERROR_SUCCESS;
    message << L"\n  GWL_STYLE=";
    if (TryReadWindowLong(windowHandle, GWL_STYLE, style, styleError))
    {
        message << L"0x" << std::hex << std::uppercase
                << static_cast<std::uintptr_t>(style) << std::dec;
    }
    else
    {
        message << L"<error " << styleError << L">";
    }
    message << L" GWL_EXSTYLE=";
    if (TryReadWindowLong(windowHandle, GWL_EXSTYLE, extendedStyle, extendedStyleError))
    {
        message << L"0x" << std::hex << std::uppercase
                << static_cast<std::uintptr_t>(extendedStyle) << std::dec;
    }
    else
    {
        message << L"<error " << extendedStyleError << L">";
    }

    RECT windowRectangle{};
    RECT clientRectangle{};
    message << L"\n  window rect=";
    if (GetWindowRect(windowHandle, &windowRectangle))
    {
        AppendRectangle(message, windowRectangle);
    }
    else
    {
        message << L"<error " << GetLastError() << L">";
    }
    message << L"\n  client rect=";
    if (GetClientRect(windowHandle, &clientRectangle))
    {
        AppendRectangle(message, clientRectangle);
    }
    else
    {
        message << L"<error " << GetLastError() << L">";
    }

    if ((style & WS_CHILD) != 0 && parent != nullptr)
    {
        RECT clientScreenRectangle = clientRectangle;
        SetLastError(ERROR_SUCCESS);
        const int mapResult = MapWindowPoints(
            windowHandle,
            nullptr,
            reinterpret_cast<POINT*>(&clientScreenRectangle),
            2);
        const DWORD mapError = GetLastError();
        message << L"\n  child client screen rect=";
        AppendRectangle(message, clientScreenRectangle);
        message << L" MapWindowPointsResult=" << mapResult
                << L" GetLastError=" << mapError;

        POINT parentClientOrigin{};
        if (ClientToScreen(parent, &parentClientOrigin))
        {
            message << L"\n  parent client screen origin=["
                    << parentClientOrigin.x << L", " << parentClientOrigin.y << L"]";
        }
        else
        {
            message << L"\n  parent client screen origin=<error "
                    << GetLastError() << L">";
        }
    }

    Write(message.str());
}

void DesktopPresentationDebugLog::LogRaisedSiblingZOrder(
    std::wstring_view stage,
    HWND parent,
    HWND defView,
    HWND character,
    HWND workerW) noexcept
{
    std::wostringstream message;
    message << stage << L" Raised sibling Z-order TOP -> BOTTOM; parent=";
    AppendHandle(message, parent);

    HWND child = GetWindow(parent, GW_CHILD);
    unsigned int childCount = 0;
    while (child != nullptr && childCount < 4096)
    {
        message << L"\n  ";
        AppendHandle(message, child);
        message << L" class=" << GetWindowClass(child)
                << L" visible=" << (IsWindowVisible(child) != FALSE);
        if (child == defView)
        {
            message << L" [DefView]";
        }
        if (child == character)
        {
            message << L" [Character]";
        }
        if (child == workerW)
        {
            message << L" [WorkerW]";
        }
        child = GetWindow(child, GW_HWNDNEXT);
        ++childCount;
    }
    message << L"\n  BOTTOM";
    if (childCount == 4096)
    {
        message << L" (traversal stopped at safety limit)";
    }
    Write(message.str());
}
