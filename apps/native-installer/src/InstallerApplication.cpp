#include "InstallerApplication.h"

#include "CharacterHostProcess.h"
#include "InstallerFileOperations.h"
#include "installer/InstallerProductModel.h"

#include <Windows.h>
#include <CommCtrl.h>

#include <algorithm>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>

namespace aifriends::installer
{
namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsNextInstallerWindow";
constexpr int InitialClientWidthDip = 640;
constexpr int InitialClientHeightDip = 390;
constexpr int MarginDip = 32;

constexpr int DesktopShortcutCheckBoxId = 101;
constexpr int InstallButtonId = 102;
constexpr int LaunchCheckBoxId = 103;
constexpr int FinishButtonId = 104;
constexpr UINT InstallProgressMessage = WM_APP + 1;
constexpr UINT InstallCompleteMessage = WM_APP + 2;

constexpr COLORREF BackgroundColor = RGB(249, 251, 252);
constexpr COLORREF TextColor = RGB(31, 42, 48);
constexpr COLORREF MutedTextColor = RGB(105, 119, 127);
constexpr COLORREF AccentColor = RGB(0, 148, 166);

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
        ThrowLastError("Could not create an installer control");
    }
    return control;
}

HWND CreateOptionalProgressBar(HINSTANCE instance, HWND parent) noexcept
{
    SetLastError(ERROR_SUCCESS);
    HWND control = CreateWindowExW(
        0,
        PROGRESS_CLASSW,
        L"",
        WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
        0,
        0,
        1,
        1,
        parent,
        nullptr,
        instance,
        nullptr);
    if (control == nullptr)
    {
        const DWORD error = GetLastError();
        wchar_t diagnostic[256]{};
        swprintf_s(
            diagnostic,
            _countof(diagnostic),
            L"Could not create the installer progress bar.\r\n"
            L"GetLastError=%lu\r\n",
            error);
        OutputDebugStringW(diagnostic);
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
        ThrowLastError("Could not create an installer font");
    }
    return font;
}

BOOL CALLBACK SetChildFont(HWND child, LPARAM font) noexcept
{
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}

std::wstring ExceptionMessage(const std::exception& exception)
{
    const char* text = exception.what();
    if (text == nullptr || *text == '\0')
    {
        return L"安装过程中发生未知错误。";
    }
    const int required = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    const UINT codePage = required > 0 ? CP_UTF8 : CP_ACP;
    const DWORD flags = required > 0 ? MB_ERR_INVALID_CHARS : 0;
    const int fallbackRequired = MultiByteToWideChar(
        codePage, flags, text, -1, nullptr, 0);
    if (fallbackRequired <= 0)
    {
        return L"安装过程中发生未知错误。";
    }
    std::wstring result(static_cast<std::size_t>(fallbackRequired), L'\0');
    MultiByteToWideChar(
        codePage, flags, text, -1, result.data(), fallbackRequired);
    if (!result.empty() && result.back() == L'\0')
    {
        result.pop_back();
    }
    return result;
}

bool IsChecked(HWND control) noexcept
{
    return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}
}

struct InstallerApplication::ProgressMessage final
{
    InstallationProgress progress;
};

struct InstallerApplication::CompletionMessage final
{
    bool succeeded = false;
    std::wstring error;
};

InstallerApplication::~InstallerApplication()
{
    if (worker_.joinable())
    {
        worker_.join();
    }
    DestroyResources();
}

int InstallerApplication::Run(HINSTANCE instance, int showCommand)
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

void InstallerApplication::CreateMainWindow(int showCommand)
{
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &InstallerApplication::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("Could not register the installer window class");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        WindowClassName,
        ProductDisplayName,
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
        ThrowLastError("Could not create the installer window");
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

LRESULT CALLBACK InstallerApplication::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    InstallerApplication* application =
        reinterpret_cast<InstallerApplication*>(
            GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        application = static_cast<InstallerApplication*>(create->lpCreateParams);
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
        application->ReportError(L"安装程序遇到未知错误。");
        return message == WM_CREATE ? -1 : 0;
    }
}

LRESULT InstallerApplication::HandleMessage(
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
            ThrowLastError("Could not create the installer background");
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
    case WM_CTLCOLORBTN:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, TRANSPARENT);
        const HWND control = reinterpret_cast<HWND>(lParam);
        SetTextColor(
            deviceContext,
            control == tagline_ || control == locationLabel_ || control == status_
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
        switch (LOWORD(wParam))
        {
        case InstallButtonId:
            if (HIWORD(wParam) == BN_CLICKED)
            {
                StartInstallation();
            }
            return 0;
        case FinishButtonId:
            if (HIWORD(wParam) == BN_CLICKED)
            {
                Finish();
            }
            return 0;
        default:
            break;
        }
        break;
    case InstallProgressMessage:
        ApplyProgress(reinterpret_cast<ProgressMessage*>(lParam));
        return 0;
    case InstallCompleteMessage:
        CompleteInstallation(reinterpret_cast<CompletionMessage*>(lParam));
        return 0;
    case WM_CLOSE:
        if (installing_)
        {
            MessageBoxW(
                windowHandle_,
                L"安装正在进行，请等待当前操作完成。",
                ProductDisplayName,
                MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        DestroyWindow(windowHandle_);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(completed_ ? EXIT_SUCCESS : EXIT_FAILURE);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void InstallerApplication::CreateControls()
{
    title_ = CreateControl(
        instance_, windowHandle_, L"STATIC", ProductDisplayName,
        SS_LEFT | SS_NOPREFIX);
    tagline_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"把小棉带到你的桌面。",
        SS_LEFT | SS_NOPREFIX);
    locationLabel_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"安装位置",
        SS_LEFT | SS_NOPREFIX);
    locationValue_ = CreateControl(
        instance_, windowHandle_, L"STATIC", paths_.installRoot.c_str(),
        SS_LEFT | SS_PATHELLIPSIS | SS_NOPREFIX);
    desktopShortcutCheckBox_ = CreateControl(
        instance_,
        windowHandle_,
        L"BUTTON",
        L"Create desktop shortcut",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        DesktopShortcutCheckBoxId);
    SendMessageW(desktopShortcutCheckBox_, BM_SETCHECK, BST_UNCHECKED, 0);

    status_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"准备安装",
        SS_LEFT | SS_NOPREFIX);
    progressBar_ = CreateOptionalProgressBar(instance_, windowHandle_);
    if (progressBar_ != nullptr)
    {
        SendMessageW(progressBar_, PBM_SETRANGE32, 0, 1000);
        SendMessageW(progressBar_, PBM_SETBARCOLOR, 0, AccentColor);
        SendMessageW(progressBar_, PBM_SETBKCOLOR, 0, RGB(226, 234, 238));
    }

    installButton_ = CreateControl(
        instance_,
        windowHandle_,
        L"BUTTON",
        L"Install",
        BS_DEFPUSHBUTTON | WS_TABSTOP,
        InstallButtonId);
    launchCheckBox_ = CreateControl(
        instance_,
        windowHandle_,
        L"BUTTON",
        L"Launch AI Friends Next",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        LaunchCheckBoxId);
    SendMessageW(launchCheckBox_, BM_SETCHECK, BST_CHECKED, 0);
    finishButton_ = CreateControl(
        instance_,
        windowHandle_,
        L"BUTTON",
        L"Finish",
        BS_DEFPUSHBUTTON | WS_TABSTOP,
        FinishButtonId);
    ShowWindow(launchCheckBox_, SW_HIDE);
    ShowWindow(finishButton_, SW_HIDE);
}

void InstallerApplication::RecreateFonts(unsigned int dpi)
{
    HFONT newTitle = CreateUiFont(dpi, 27, FW_SEMIBOLD);
    HFONT newBody = CreateUiFont(dpi, 15, FW_NORMAL);
    HFONT newSmall = CreateUiFont(dpi, 13, FW_NORMAL);

    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (bodyFont_ != nullptr) DeleteObject(bodyFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    titleFont_ = newTitle;
    bodyFont_ = newBody;
    smallFont_ = newSmall;

    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
    EnumChildWindows(
        windowHandle_,
        SetChildFont,
        reinterpret_cast<LPARAM>(bodyFont_));
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
    SendMessageW(tagline_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(locationLabel_, WM_SETFONT, reinterpret_cast<WPARAM>(smallFont_), TRUE);
    SendMessageW(status_, WM_SETFONT, reinterpret_cast<WPARAM>(smallFont_), TRUE);
    InvalidateRect(windowHandle_, nullptr, TRUE);
}

void InstallerApplication::LayoutControls(int width, int height) noexcept
{
    const int margin = Dip(MarginDip, layoutDpi_);
    const int contentWidth = std::max(1, width - margin * 2);
    const int buttonWidth = Dip(112, layoutDpi_);
    const int buttonHeight = Dip(36, layoutDpi_);

    MoveWindow(title_, margin, Dip(28, layoutDpi_),
        contentWidth, Dip(42, layoutDpi_), TRUE);
    MoveWindow(tagline_, margin, Dip(70, layoutDpi_),
        contentWidth, Dip(28, layoutDpi_), TRUE);
    MoveWindow(locationLabel_, margin, Dip(124, layoutDpi_),
        contentWidth, Dip(23, layoutDpi_), TRUE);
    MoveWindow(locationValue_, margin, Dip(150, layoutDpi_),
        contentWidth, Dip(27, layoutDpi_), TRUE);
    MoveWindow(desktopShortcutCheckBox_, margin, Dip(194, layoutDpi_),
        contentWidth, Dip(28, layoutDpi_), TRUE);
    MoveWindow(status_, margin, Dip(240, layoutDpi_),
        contentWidth, Dip(24, layoutDpi_), TRUE);
    if (progressBar_ != nullptr)
    {
        MoveWindow(progressBar_, margin, Dip(270, layoutDpi_),
            contentWidth, Dip(12, layoutDpi_), TRUE);
    }
    MoveWindow(launchCheckBox_, margin, height - margin - buttonHeight,
        contentWidth - buttonWidth - Dip(20, layoutDpi_),
        buttonHeight, TRUE);
    MoveWindow(installButton_, width - margin - buttonWidth,
        height - margin - buttonHeight, buttonWidth, buttonHeight, TRUE);
    MoveWindow(finishButton_, width - margin - buttonWidth,
        height - margin - buttonHeight, buttonWidth, buttonHeight, TRUE);
}

void InstallerApplication::StartInstallation()
{
    if (installing_ || completed_)
    {
        return;
    }
    if (!ConfirmCharacterHostStopped(windowHandle_))
    {
        return;
    }
    if (worker_.joinable())
    {
        worker_.join();
    }

    InstallationRequest request;
    request.paths = paths_;
    request.setupExecutable = GetCurrentExecutablePath();
    request.createDesktopShortcut = IsChecked(desktopShortcutCheckBox_);
    SetInstallState(true);
    try
    {
        worker_ = std::thread(
            &InstallerApplication::RunInstallationWorker,
            this,
            std::move(request),
            windowHandle_);
    }
    catch (...)
    {
        SetInstallState(false);
        throw;
    }
}

void InstallerApplication::RunInstallationWorker(
    InstallationRequest request,
    HWND notificationWindow) noexcept
{
    auto completion = std::make_unique<CompletionMessage>();
    try
    {
        InstallEmbeddedPayload(
            request,
            [notificationWindow](const InstallationProgress& progress) {
                auto message = std::make_unique<ProgressMessage>();
                message->progress = progress;
                if (PostMessageW(
                        notificationWindow,
                        InstallProgressMessage,
                        0,
                        reinterpret_cast<LPARAM>(message.get())) != FALSE)
                {
                    static_cast<void>(message.release());
                }
            });
        completion->succeeded = true;
    }
    catch (const std::exception& exception)
    {
        completion->error = ExceptionMessage(exception);
    }
    catch (...)
    {
        completion->error = L"安装过程中发生未知错误。";
    }

    if (PostMessageW(
            notificationWindow,
            InstallCompleteMessage,
            0,
            reinterpret_cast<LPARAM>(completion.get())) != FALSE)
    {
        static_cast<void>(completion.release());
    }
}

void InstallerApplication::ApplyProgress(ProgressMessage* rawMessage) noexcept
{
    std::unique_ptr<ProgressMessage> message(rawMessage);
    if (message == nullptr)
    {
        return;
    }
    SetWindowTextW(status_, message->progress.status.c_str());
    int position = 0;
    if (message->progress.totalBytes > 0)
    {
        position = static_cast<int>(std::min<std::uint64_t>(
            1000,
            (message->progress.completedBytes * 1000ULL)
                / message->progress.totalBytes));
    }
    if (progressBar_ != nullptr)
    {
        SendMessageW(progressBar_, PBM_SETPOS, position, 0);
    }
}

void InstallerApplication::CompleteInstallation(
    CompletionMessage* rawMessage) noexcept
{
    std::unique_ptr<CompletionMessage> message(rawMessage);
    if (worker_.joinable())
    {
        worker_.join();
    }
    SetInstallState(false);
    if (message == nullptr || !message->succeeded)
    {
        SetWindowTextW(status_, L"安装失败，可以修正问题后重试。");
        if (progressBar_ != nullptr)
        {
            SendMessageW(progressBar_, PBM_SETPOS, 0, 0);
        }
        ReportError(
            message != nullptr && !message->error.empty()
                ? message->error
                : L"安装失败。");
        return;
    }

    completed_ = true;
    ShowCompletedState();
}

void InstallerApplication::Finish()
{
    if (!completed_)
    {
        return;
    }
    if (IsChecked(launchCheckBox_))
    {
        try
        {
            LaunchCharacterHost(paths_);
        }
        catch (const std::exception& exception)
        {
            ReportError(ExceptionMessage(exception));
            return;
        }
    }
    DestroyWindow(windowHandle_);
}

void InstallerApplication::SetInstallState(bool installing) noexcept
{
    installing_ = installing;
    EnableWindow(installButton_, installing ? FALSE : TRUE);
    EnableWindow(desktopShortcutCheckBox_, installing ? FALSE : TRUE);
    if (installing)
    {
        SetWindowTextW(status_, L"正在验证安装包…");
        if (progressBar_ != nullptr)
        {
            SendMessageW(progressBar_, PBM_SETPOS, 0, 0);
        }
    }
}

void InstallerApplication::ShowCompletedState() noexcept
{
    SetWindowTextW(status_, L"安装完成");
    if (progressBar_ != nullptr)
    {
        SendMessageW(progressBar_, PBM_SETPOS, 1000, 0);
    }
    ShowWindow(desktopShortcutCheckBox_, SW_HIDE);
    ShowWindow(installButton_, SW_HIDE);
    ShowWindow(launchCheckBox_, SW_SHOW);
    ShowWindow(finishButton_, SW_SHOW);
    SetFocus(finishButton_);
}

void InstallerApplication::ReportError(std::wstring_view message) noexcept
{
    const std::wstring ownedMessage(message);
    MessageBoxW(
        windowHandle_,
        ownedMessage.c_str(),
        ProductDisplayName,
        MB_OK | MB_ICONERROR);
}

void InstallerApplication::DestroyResources() noexcept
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
