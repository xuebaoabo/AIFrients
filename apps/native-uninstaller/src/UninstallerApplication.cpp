#include "UninstallerApplication.h"

#include "CharacterHostProcess.h"
#include "installer/InstallerProductModel.h"
#include "UninstallerOperations.h"

#include <Windows.h>

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <system_error>

namespace aifriends::installer
{
namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsNextUninstallerWindow";
constexpr int InitialClientWidthDip = 580;
constexpr int InitialClientHeightDip = 300;
constexpr int MarginDip = 30;
constexpr int UninstallButtonId = 101;
constexpr int CancelButtonId = 102;

constexpr COLORREF BackgroundColor = RGB(249, 251, 252);
constexpr COLORREF TextColor = RGB(31, 42, 48);
constexpr COLORREF MutedTextColor = RGB(105, 119, 127);

int Dip(int value, unsigned int dpi) noexcept
{
    return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

[[noreturn]] void ThrowLastError(const char* operation)
{
    throw std::system_error(
        static_cast<int>(GetLastError()), std::system_category(), operation);
}

HWND CreateControl(
    HINSTANCE instance,
    HWND parent,
    const wchar_t* className,
    const wchar_t* text,
    DWORD style,
    int id = 0)
{
    HWND control = CreateWindowExW(
        0,
        className,
        text,
        WS_CHILD | WS_VISIBLE | style,
        0,
        0,
        1,
        1,
        parent,
        id == 0 ? nullptr : reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        instance,
        nullptr);
    if (control == nullptr)
    {
        ThrowLastError("Could not create an uninstaller control");
    }
    return control;
}

HFONT CreateUiFont(unsigned int dpi, int heightDip, int weight)
{
    HFONT font = CreateFontW(
        -Dip(heightDip, dpi),
        0,
        0,
        0,
        weight,
        FALSE,
        FALSE,
        FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE,
        L"Segoe UI");
    if (font == nullptr)
    {
        ThrowLastError("Could not create an uninstaller font");
    }
    return font;
}

std::wstring ExceptionMessage(const std::exception& exception)
{
    const char* text = exception.what();
    if (text == nullptr || *text == '\0')
    {
        return L"卸载程序遇到未知错误。";
    }
    int length = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    UINT codePage = CP_UTF8;
    DWORD flags = MB_ERR_INVALID_CHARS;
    if (length <= 0)
    {
        codePage = CP_ACP;
        flags = 0;
        length = MultiByteToWideChar(codePage, flags, text, -1, nullptr, 0);
    }
    if (length <= 0)
    {
        return L"卸载程序遇到未知错误。";
    }
    std::wstring result(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(codePage, flags, text, -1, result.data(), length);
    if (!result.empty() && result.back() == L'\0') result.pop_back();
    return result;
}
}

UninstallerApplication::~UninstallerApplication()
{
    DestroyResources();
}

int UninstallerApplication::Run(HINSTANCE instance, int showCommand)
{
    instance_ = instance;
    paths_ = ResolveProductPaths();
    CreateMainWindow(showCommand);

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        if (windowHandle_ == nullptr
            || IsDialogMessageW(windowHandle_, &message) == FALSE)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return static_cast<int>(message.wParam);
}

void UninstallerApplication::CreateMainWindow(int showCommand)
{
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &UninstallerApplication::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("Could not register the uninstaller window class");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        WindowClassName,
        L"卸载 AI Friends Next",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        1,
        1,
        nullptr,
        nullptr,
        instance_,
        this);
    if (windowHandle_ == nullptr)
    {
        ThrowLastError("Could not create the uninstaller window");
    }

    layoutDpi_ = GetDpiForWindow(windowHandle_);
    RECT rectangle{0, 0,
        Dip(InitialClientWidthDip, layoutDpi_),
        Dip(InitialClientHeightDip, layoutDpi_)};
    AdjustWindowRectExForDpi(
        &rectangle,
        static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_STYLE)),
        FALSE,
        static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE)),
        layoutDpi_);
    const int width = rectangle.right - rectangle.left;
    const int height = rectangle.bottom - rectangle.top;
    const int x = (GetSystemMetrics(SM_CXSCREEN) - width) / 2;
    const int y = (GetSystemMetrics(SM_CYSCREEN) - height) / 2;
    SetWindowPos(
        windowHandle_, nullptr, x, y, width, height,
        SWP_NOACTIVATE | SWP_NOZORDER);

    ShowWindow(windowHandle_, showCommand == 0 ? SW_SHOWNORMAL : showCommand);
    UpdateWindow(windowHandle_);
}

LRESULT CALLBACK UninstallerApplication::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    UninstallerApplication* application =
        reinterpret_cast<UninstallerApplication*>(
            GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        application = static_cast<UninstallerApplication*>(create->lpCreateParams);
        application->windowHandle_ = windowHandle;
        SetWindowLongPtrW(
            windowHandle,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(application));
    }
    if (application == nullptr)
    {
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    }

    try
    {
        const LRESULT result = application->HandleMessage(message, wParam, lParam);
        if (message == WM_NCDESTROY)
        {
            SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
            application->windowHandle_ = nullptr;
        }
        return result;
    }
    catch (const std::exception& exception)
    {
        application->ReportError(ExceptionMessage(exception));
        return message == WM_CREATE ? -1 : 0;
    }
    catch (...)
    {
        application->ReportError(L"卸载程序遇到未知错误。");
        return message == WM_CREATE ? -1 : 0;
    }
}

LRESULT UninstallerApplication::HandleMessage(
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        layoutDpi_ = GetDpiForWindow(windowHandle_);
        backgroundBrush_ = CreateSolidBrush(BackgroundColor);
        if (backgroundBrush_ == nullptr)
        {
            ThrowLastError("Could not create the uninstaller background");
        }
        CreateControls();
        RecreateFonts(layoutDpi_);
        return 0;
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED)
        {
            LayoutControls(
                static_cast<int>(LOWORD(lParam)),
                static_cast<int>(HIWORD(lParam)));
        }
        return 0;
    case WM_DPICHANGED:
    {
        layoutDpi_ = HIWORD(wParam);
        RecreateFonts(layoutDpi_);
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(
            windowHandle_,
            nullptr,
            suggested->left,
            suggested->top,
            suggested->right - suggested->left,
            suggested->bottom - suggested->top,
            SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(
            deviceContext,
            reinterpret_cast<HWND>(lParam) == preservationNotice_
                ? MutedTextColor
                : TextColor);
        return reinterpret_cast<LRESULT>(backgroundBrush_);
    }
    case WM_ERASEBKGND:
    {
        RECT client{};
        GetClientRect(windowHandle_, &client);
        FillRect(reinterpret_cast<HDC>(wParam), &client, backgroundBrush_);
        return 1;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED)
        {
            if (LOWORD(wParam) == UninstallButtonId)
            {
                BeginUninstall();
                return 0;
            }
            if (LOWORD(wParam) == CancelButtonId)
            {
                DestroyWindow(windowHandle_);
                return 0;
            }
        }
        break;
    case WM_CLOSE:
        DestroyWindow(windowHandle_);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(EXIT_SUCCESS);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void UninstallerApplication::CreateControls()
{
    title_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"AI Friends Next",
        SS_LEFT | SS_NOPREFIX);
    question_ = CreateControl(
        instance_,
        windowHandle_,
        L"STATIC",
        L"确定要卸载 AI Friends Next 吗？",
        SS_LEFT | SS_NOPREFIX);
    preservationNotice_ = CreateControl(
        instance_,
        windowHandle_,
        L"STATIC",
        L"你的设置、对话和陪伴数据会保留，\n以后重新安装可以继续使用。",
        SS_LEFT | SS_NOPREFIX);
    uninstallButton_ = CreateControl(
        instance_,
        windowHandle_,
        L"BUTTON",
        L"Uninstall",
        BS_DEFPUSHBUTTON | WS_TABSTOP,
        UninstallButtonId);
    cancelButton_ = CreateControl(
        instance_,
        windowHandle_,
        L"BUTTON",
        L"Cancel",
        BS_PUSHBUTTON | WS_TABSTOP,
        CancelButtonId);
}

void UninstallerApplication::RecreateFonts(unsigned int dpi)
{
    HFONT newTitle = CreateUiFont(dpi, 25, FW_SEMIBOLD);
    HFONT newBody = CreateUiFont(dpi, 16, FW_NORMAL);
    HFONT newSmall = CreateUiFont(dpi, 14, FW_NORMAL);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (bodyFont_ != nullptr) DeleteObject(bodyFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    titleFont_ = newTitle;
    bodyFont_ = newBody;
    smallFont_ = newSmall;
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
    SendMessageW(question_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(
        preservationNotice_, WM_SETFONT,
        reinterpret_cast<WPARAM>(smallFont_), TRUE);
    SendMessageW(
        uninstallButton_, WM_SETFONT,
        reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(
        cancelButton_, WM_SETFONT,
        reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    InvalidateRect(windowHandle_, nullptr, TRUE);
}

void UninstallerApplication::LayoutControls(int width, int height) noexcept
{
    const int margin = Dip(MarginDip, layoutDpi_);
    const int contentWidth = std::max(1, width - margin * 2);
    const int buttonWidth = Dip(112, layoutDpi_);
    const int buttonHeight = Dip(36, layoutDpi_);
    const int gap = Dip(12, layoutDpi_);

    MoveWindow(title_, margin, Dip(27, layoutDpi_),
        contentWidth, Dip(40, layoutDpi_), TRUE);
    MoveWindow(question_, margin, Dip(82, layoutDpi_),
        contentWidth, Dip(30, layoutDpi_), TRUE);
    MoveWindow(preservationNotice_, margin, Dip(128, layoutDpi_),
        contentWidth, Dip(55, layoutDpi_), TRUE);
    MoveWindow(cancelButton_, width - margin - buttonWidth,
        height - margin - buttonHeight, buttonWidth, buttonHeight, TRUE);
    MoveWindow(uninstallButton_,
        width - margin - buttonWidth * 2 - gap,
        height - margin - buttonHeight,
        buttonWidth,
        buttonHeight,
        TRUE);
}

void UninstallerApplication::BeginUninstall()
{
    if (cleanupStarted_ || !ConfirmCharacterHostStopped(windowHandle_))
    {
        return;
    }
    EnableWindow(uninstallButton_, FALSE);
    EnableWindow(cancelButton_, FALSE);
    try
    {
        StartCleanupProcess(paths_);
        cleanupStarted_ = true;
        DestroyWindow(windowHandle_);
    }
    catch (const std::exception& exception)
    {
        EnableWindow(uninstallButton_, TRUE);
        EnableWindow(cancelButton_, TRUE);
        ReportError(ExceptionMessage(exception));
    }
}

void UninstallerApplication::ReportError(std::wstring_view message) noexcept
{
    const std::wstring owned(message);
    MessageBoxW(
        windowHandle_,
        owned.c_str(),
        ProductDisplayName,
        MB_OK | MB_ICONERROR);
}

void UninstallerApplication::DestroyResources() noexcept
{
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (bodyFont_ != nullptr) DeleteObject(bodyFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    if (backgroundBrush_ != nullptr) DeleteObject(backgroundBrush_);
    titleFont_ = nullptr;
    bodyFont_ = nullptr;
    smallFont_ = nullptr;
    backgroundBrush_ = nullptr;
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
}
}
