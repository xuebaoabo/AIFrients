#include "InstallerApplication.h"

#include "CharacterHostProcess.h"
#include "InstallerFileOperations.h"
#include "InstallerRegistry.h"
#include "Version.h"
#include "installer/InstallerProductModel.h"

#include <Windows.h>
#include <CommCtrl.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <cwchar>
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
constexpr int InitialClientWidthDip = 780;
constexpr int InitialClientHeightDip = 548;
constexpr int DesktopShortcutCheckBoxId = 101;
constexpr int InstallButtonId = 102;
constexpr int LaunchCheckBoxId = 103;
constexpr int FinishButtonId = 104;
constexpr int CancelButtonId = 105;
constexpr int ErrorDetailsButtonId = 106;
constexpr UINT InstallProgressMessage = WM_APP + 1;
constexpr UINT InstallCompleteMessage = WM_APP + 2;
constexpr COLORREF BackgroundColor = RGB(248, 247, 241);
constexpr COLORREF CardColor = RGB(255, 255, 252);
constexpr COLORREF SidebarColor = RGB(233, 240, 229);
constexpr COLORREF TextColor = RGB(44, 65, 57);
constexpr COLORREF MutedTextColor = RGB(104, 119, 107);
constexpr COLORREF AccentColor = RGB(48, 111, 89);
constexpr COLORREF AccentSoftColor = RGB(218, 235, 219);
constexpr COLORREF TrackColor = RGB(232, 238, 230);
constexpr COLORREF ErrorColor = RGB(168, 78, 63);

int Dip(int value, unsigned int dpi) noexcept
{
    return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

[[noreturn]] void ThrowLastError(const char* operation)
{
    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), operation);
}

HWND CreateControl(HINSTANCE instance, HWND parent, const wchar_t* className,
    const wchar_t* text, DWORD style, int id = 0)
{
    HWND control = CreateWindowExW(0, className, text, WS_CHILD | WS_VISIBLE | style,
        0, 0, 1, 1, parent,
        id == 0 ? nullptr : reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    if (control == nullptr) ThrowLastError("Could not create an installer control");
    return control;
}

HFONT CreateUiFont(unsigned int dpi, int heightDip, int weight)
{
    HFONT font = CreateFontW(-Dip(heightDip, dpi), 0, 0, 0, weight, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    if (font == nullptr) ThrowLastError("Could not create an installer font");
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
    if (text == nullptr || *text == '\0') return L"安装过程中发生未知错误。";
    const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, nullptr, 0);
    const UINT codePage = required > 0 ? CP_UTF8 : CP_ACP;
    const DWORD flags = required > 0 ? MB_ERR_INVALID_CHARS : 0;
    const int count = MultiByteToWideChar(codePage, flags, text, -1, nullptr, 0);
    if (count <= 0) return L"安装过程中发生未知错误。";
    std::wstring result(static_cast<std::size_t>(count), L'\0');
    MultiByteToWideChar(codePage, flags, text, -1, result.data(), count);
    if (!result.empty() && result.back() == L'\0') result.pop_back();
    return result;
}

bool IsChecked(HWND control) noexcept
{
    return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

void SetProgressPosition(HWND control, int position, bool indeterminate = false) noexcept
{
    const LONG_PTR style = GetWindowLongPtrW(control, GWL_STYLE);
    if (indeterminate)
    {
        SetWindowLongPtrW(control, GWL_STYLE, style | PBS_MARQUEE);
        SendMessageW(control, PBM_SETMARQUEE, TRUE, 35);
    }
    else
    {
        SendMessageW(control, PBM_SETMARQUEE, FALSE, 0);
        SetWindowLongPtrW(control, GWL_STYLE, style & ~static_cast<LONG_PTR>(PBS_MARQUEE));
        SendMessageW(control, PBM_SETPOS, position, 0);
    }
}

void FillRounded(HDC dc, RECT rectangle, int radius, COLORREF color) noexcept
{
    const HBRUSH brush = CreateSolidBrush(color);
    const HGDIOBJ oldBrush = SelectObject(dc, brush);
    const HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    RoundRect(dc, rectangle.left, rectangle.top, rectangle.right, rectangle.bottom, radius, radius);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(brush);
}

void FillCircle(HDC dc, RECT rectangle, COLORREF color) noexcept
{
    const HBRUSH brush = CreateSolidBrush(color);
    const HGDIOBJ oldBrush = SelectObject(dc, brush);
    const HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    Ellipse(dc, rectangle.left, rectangle.top, rectangle.right, rectangle.bottom);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(brush);
}

void DrawLabel(HDC dc, HFONT font, COLORREF color, RECT rectangle,
    const wchar_t* text, UINT format = DT_LEFT | DT_SINGLELINE | DT_VCENTER) noexcept
{
    const HGDIOBJ previous = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text, -1, &rectangle, format | DT_NOPREFIX);
    SelectObject(dc, previous);
}

std::array<unsigned int, 4> VersionParts(const std::wstring& version) noexcept
{
    std::array<unsigned int, 4> parts{};
    swscanf_s(version.c_str(), L"%u.%u.%u.%u", &parts[0], &parts[1], &parts[2], &parts[3]);
    return parts;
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
    if (worker_.joinable()) worker_.join();
    DestroyResources();
}

int InstallerApplication::Run(HINSTANCE instance, int showCommand)
{
    instance_ = instance;
    paths_ = ResolveProductPaths();
    targetVersion_ = std::to_wstring(AIFRIENDS_VERSION_MAJOR) + L"."
        + std::to_wstring(AIFRIENDS_VERSION_MINOR) + L"." + std::to_wstring(AIFRIENDS_VERSION_PATCH);
    std::wstring previewState;
    int argumentCount = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &argumentCount);
    if (arguments != nullptr)
    {
        for (int index = 1; index < argumentCount; ++index)
        {
            const std::wstring_view argument(arguments[index]);
            if (argument == L"--preview" || argument.starts_with(L"--preview="))
            {
                preview_ = true;
                previewState = argument == L"--preview" ? L"ready" : std::wstring(argument.substr(10));
            }
        }
        LocalFree(arguments);
    }
    // Preview is isolated from both installation and product launch.
    if (!preview_) DetectInstallation();
    CreateMainWindow(showCommand);
    if (preview_) ApplyPreviewState(previewState);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0)
    {
        if (windowHandle_ == nullptr || IsDialogMessageW(windowHandle_, &message) == FALSE)
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return static_cast<int>(message.wParam);
}

void InstallerApplication::DetectInstallation()
{
    const InstalledAppRegistrySnapshot snapshot = CaptureInstalledAppRegistry();
    std::error_code error;
    existingInstallation_ = snapshot.existed || std::filesystem::exists(paths_.characterHostExecutable, error);
    for (const RegistryValueSnapshot& value : snapshot.values)
    {
        if (value.name == L"DisplayVersion" && value.type == REG_SZ
            && !value.data.empty() && value.data.size() % sizeof(wchar_t) == 0)
        {
            installedVersion_.resize(value.data.size() / sizeof(wchar_t));
            std::memcpy(installedVersion_.data(), value.data.data(), value.data.size());
            const auto terminator = installedVersion_.find(L'\0');
            if (terminator != std::wstring::npos) installedVersion_.resize(terminator);
            break;
        }
    }
    repair_ = existingInstallation_ && !installedVersion_.empty()
        && VersionParts(installedVersion_) == VersionParts(targetVersion_);
    downgrade_ = existingInstallation_ && !installedVersion_.empty()
        && VersionParts(installedVersion_) > VersionParts(targetVersion_);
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
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0) ThrowLastError("Could not register the installer window class");
    windowClassRegistered_ = true;
    windowHandle_ = CreateWindowExW(WS_EX_APPWINDOW | WS_EX_CONTROLPARENT, WindowClassName,
        preview_ ? L"AI Friends Next · 安装界面预览" : L"AI Friends Next · 安装与更新",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1, 1, nullptr, nullptr, instance_, this);
    if (windowHandle_ == nullptr) ThrowLastError("Could not create the installer window");
    layoutDpi_ = GetDpiForWindow(windowHandle_);
    RECT rectangle{0, 0, Dip(InitialClientWidthDip, layoutDpi_), Dip(InitialClientHeightDip, layoutDpi_)};
    AdjustWindowRectExForDpi(&rectangle,
        static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_STYLE)), FALSE,
        static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE)), layoutDpi_);
    const int width = rectangle.right - rectangle.left;
    const int height = rectangle.bottom - rectangle.top;
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(windowHandle_, MONITOR_DEFAULTTONEAREST), &monitor);
    const int x = monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2;
    const int y = monitor.rcWork.top + (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2;
    SetWindowPos(windowHandle_, nullptr, std::max(x, static_cast<int>(monitor.rcWork.left)),
        std::max(y, static_cast<int>(monitor.rcWork.top)), width, height, SWP_NOACTIVATE | SWP_NOZORDER);
    ShowWindow(windowHandle_, showCommand == 0 ? SW_SHOWNORMAL : showCommand);
    UpdateWindow(windowHandle_);
    SetFocus(installButton_);
}

LRESULT CALLBACK InstallerApplication::WindowProcedure(HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam)
{
    InstallerApplication* application = reinterpret_cast<InstallerApplication*>(GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        application = static_cast<InstallerApplication*>(create->lpCreateParams);
        application->windowHandle_ = windowHandle;
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(application));
    }
    if (application == nullptr) return DefWindowProcW(windowHandle, message, wParam, lParam);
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

LRESULT InstallerApplication::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        layoutDpi_ = GetDpiForWindow(windowHandle_);
        backgroundBrush_ = CreateSolidBrush(BackgroundColor);
        cardBrush_ = CreateSolidBrush(CardColor);
        if (backgroundBrush_ == nullptr || cardBrush_ == nullptr) ThrowLastError("Could not create the installer background");
        CreateControls();
        RecreateFonts(layoutDpi_);
        ApplyReadyState();
        return 0;
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED) LayoutControls(static_cast<int>(LOWORD(lParam)), static_cast<int>(HIWORD(lParam)));
        return 0;
    case WM_DPICHANGED:
    {
        layoutDpi_ = HIWORD(wParam);
        RecreateFonts(layoutDpi_);
        const auto* suggested = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(windowHandle_, nullptr, suggested->left, suggested->top,
            suggested->right - suggested->left, suggested->bottom - suggested->top, SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
    {
        HDC dc = reinterpret_cast<HDC>(wParam);
        SetBkMode(dc, TRANSPARENT);
        const HWND control = reinterpret_cast<HWND>(lParam);
        SetTextColor(dc, control == status_ && failed_ ? ErrorColor
            : control == tagline_ || control == locationLabel_ || control == locationValue_ || control == detail_ ? MutedTextColor : TextColor);
        SetBkColor(dc, CardColor);
        return reinterpret_cast<LRESULT>(cardBrush_);
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(windowHandle_, &paint);
        PaintWindow(dc);
        EndPaint(windowHandle_, &paint);
        return 0;
    }
    case WM_DRAWITEM:
        DrawButton(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case DM_GETDEFID:
        return MAKELRESULT(completed_ ? FinishButtonId : InstallButtonId, DC_HASDEFID);
    case WM_COMMAND:
        if (HIWORD(wParam) != BN_CLICKED) break;
        switch (LOWORD(wParam))
        {
        case IDOK: if (completed_) Finish(); else StartInstallation(); return 0;
        case InstallButtonId: StartInstallation(); return 0;
        case FinishButtonId: Finish(); return 0;
        case IDCANCEL:
        case CancelButtonId: SendMessageW(windowHandle_, WM_CLOSE, 0, 0); return 0;
        case ErrorDetailsButtonId: ReportError(error_); return 0;
        default: break;
        }
        break;
    case InstallProgressMessage: ApplyProgress(reinterpret_cast<ProgressMessage*>(lParam)); return 0;
    case InstallCompleteMessage: CompleteInstallation(reinterpret_cast<CompletionMessage*>(lParam)); return 0;
    case WM_CLOSE:
        if (installing_ && !preview_)
        {
            MessageBoxW(windowHandle_, L"正在安放小棉的文件，请等待当前操作完成后再关闭。", ProductDisplayName, MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        DestroyWindow(windowHandle_);
        return 0;
    case WM_DESTROY: PostQuitMessage(completed_ || preview_ ? EXIT_SUCCESS : EXIT_FAILURE); return 0;
    default: break;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void InstallerApplication::CreateControls()
{
    title_ = CreateControl(instance_, windowHandle_, L"STATIC", L"", SS_LEFT | SS_NOPREFIX);
    tagline_ = CreateControl(instance_, windowHandle_, L"STATIC", L"", SS_LEFT | SS_NOPREFIX);
    locationLabel_ = CreateControl(instance_, windowHandle_, L"STATIC", L"安装位置", SS_LEFT | SS_NOPREFIX);
    locationValue_ = CreateControl(instance_, windowHandle_, L"STATIC", paths_.installRoot.c_str(), SS_LEFT | SS_PATHELLIPSIS | SS_NOPREFIX);
    desktopShortcutCheckBox_ = CreateControl(instance_, windowHandle_, L"BUTTON", L"在桌面创建快捷方式(&D)", BS_AUTOCHECKBOX | WS_TABSTOP, DesktopShortcutCheckBoxId);
    std::error_code shortcutError;
    const bool hasDesktopShortcut = existingInstallation_ && std::filesystem::exists(paths_.desktopShortcut, shortcutError);
    SendMessageW(desktopShortcutCheckBox_, BM_SETCHECK, hasDesktopShortcut ? BST_CHECKED : BST_UNCHECKED, 0);
    status_ = CreateControl(instance_, windowHandle_, L"STATIC", L"", SS_LEFT | SS_NOPREFIX | SS_ENDELLIPSIS);
    detail_ = CreateControl(instance_, windowHandle_, L"STATIC", L"", SS_LEFT | SS_NOPREFIX);
    // Standard controls retain their keyboard navigation and accessibility peers.
    progressBar_ = CreateControl(instance_, windowHandle_, PROGRESS_CLASSW, L"安装进度", PBS_SMOOTH);
    SendMessageW(progressBar_, PBM_SETRANGE32, 0, 1000);
    SendMessageW(progressBar_, PBM_SETBARCOLOR, 0, AccentColor);
    SendMessageW(progressBar_, PBM_SETBKCOLOR, 0, TrackColor);
    installButton_ = CreateControl(instance_, windowHandle_, L"BUTTON", L"开始安装(&I)", BS_OWNERDRAW | WS_TABSTOP, InstallButtonId);
    launchCheckBox_ = CreateControl(instance_, windowHandle_, L"BUTTON", L"完成后与小棉见面(&L)", BS_AUTOCHECKBOX | WS_TABSTOP, LaunchCheckBoxId);
    SendMessageW(launchCheckBox_, BM_SETCHECK, BST_CHECKED, 0);
    finishButton_ = CreateControl(instance_, windowHandle_, L"BUTTON", L"完成(&F)", BS_OWNERDRAW | WS_TABSTOP, FinishButtonId);
    cancelButton_ = CreateControl(instance_, windowHandle_, L"BUTTON", L"取消(&C)", BS_OWNERDRAW | WS_TABSTOP, CancelButtonId);
    errorDetailsButton_ = CreateControl(instance_, windowHandle_, L"BUTTON", L"查看错误详情(&E)", BS_OWNERDRAW | WS_TABSTOP, ErrorDetailsButtonId);
    ShowWindow(launchCheckBox_, SW_HIDE);
    ShowWindow(finishButton_, SW_HIDE);
    ShowWindow(errorDetailsButton_, SW_HIDE);
}

void InstallerApplication::RecreateFonts(unsigned int dpi)
{
    HFONT newTitle = CreateUiFont(dpi, 26, FW_SEMIBOLD);
    HFONT newBrand = CreateUiFont(dpi, 25, FW_SEMIBOLD);
    HFONT newBody = CreateUiFont(dpi, 14, FW_NORMAL);
    HFONT newSmall = CreateUiFont(dpi, 12, FW_NORMAL);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (brandFont_ != nullptr) DeleteObject(brandFont_);
    if (bodyFont_ != nullptr) DeleteObject(bodyFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    titleFont_ = newTitle; brandFont_ = newBrand; bodyFont_ = newBody; smallFont_ = newSmall;
    EnumChildWindows(windowHandle_, SetChildFont, reinterpret_cast<LPARAM>(bodyFont_));
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
    SendMessageW(locationLabel_, WM_SETFONT, reinterpret_cast<WPARAM>(smallFont_), TRUE);
    SendMessageW(locationValue_, WM_SETFONT, reinterpret_cast<WPARAM>(smallFont_), TRUE);
    SendMessageW(detail_, WM_SETFONT, reinterpret_cast<WPARAM>(smallFont_), TRUE);
    InvalidateRect(windowHandle_, nullptr, TRUE);
}

void InstallerApplication::LayoutControls(int width, int height) noexcept
{
    const int left = Dip(282, layoutDpi_);
    const int contentWidth = std::max(1, width - left - Dip(46, layoutDpi_));
    const auto move = [&](HWND control, int y, int h) {
        MoveWindow(control, left, Dip(y, layoutDpi_), contentWidth, Dip(h, layoutDpi_), TRUE);
    };
    move(title_, 86, 40); move(tagline_, 134, 44);
    move(locationLabel_, 276, 20); move(locationValue_, 299, 22);
    move(desktopShortcutCheckBox_, 334, 30); move(launchCheckBox_, 334, 30);
    MoveWindow(status_, left, Dip(390, layoutDpi_), contentWidth - Dip(56, layoutDpi_), Dip(23, layoutDpi_), TRUE);
    MoveWindow(progressBar_, left, Dip(424, layoutDpi_), contentWidth, Dip(7, layoutDpi_), TRUE);
    move(detail_, 440, 24);
    const int bottom = height - Dip(74, layoutDpi_);
    const int buttonWidth = Dip(146, layoutDpi_);
    MoveWindow(installButton_, left + contentWidth - buttonWidth, bottom, buttonWidth, Dip(40, layoutDpi_), TRUE);
    MoveWindow(finishButton_, left + contentWidth - buttonWidth, bottom, buttonWidth, Dip(40, layoutDpi_), TRUE);
    MoveWindow(cancelButton_, left - Dip(12, layoutDpi_), bottom, Dip(86, layoutDpi_), Dip(40, layoutDpi_), TRUE);
    MoveWindow(errorDetailsButton_, left - Dip(10, layoutDpi_), completed_ ? bottom : Dip(437, layoutDpi_),
        Dip(166, layoutDpi_), completed_ ? Dip(40, layoutDpi_) : Dip(28, layoutDpi_), TRUE);
    InvalidateRect(windowHandle_, nullptr, FALSE);
}

void InstallerApplication::PaintWindow(HDC deviceContext)
{
    RECT client{}; GetClientRect(windowHandle_, &client);
    const HDC dc = CreateCompatibleDC(deviceContext);
    const HBITMAP bitmap = CreateCompatibleBitmap(deviceContext, std::max(1L, client.right), std::max(1L, client.bottom));
    const HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
    FillRect(dc, &client, backgroundBrush_);
    const auto r = [&](int x, int y, int w, int h) -> RECT {
        return {Dip(x, layoutDpi_), Dip(y, layoutDpi_), Dip(x + w, layoutDpi_), Dip(y + h, layoutDpi_)};
    };
    FillRounded(dc, {0, 0, Dip(232, layoutDpi_), client.bottom}, 0, SidebarColor);
    FillRounded(dc, {Dip(254, layoutDpi_), Dip(24, layoutDpi_), client.right - Dip(22, layoutDpi_), client.bottom - Dip(20, layoutDpi_)}, Dip(28, layoutDpi_), RGB(237, 239, 231));
    FillRounded(dc, {Dip(254, layoutDpi_), Dip(22, layoutDpi_), client.right - Dip(22, layoutDpi_), client.bottom - Dip(22, layoutDpi_)}, Dip(28, layoutDpi_), CardColor);
    DrawLabel(dc, brandFont_, TextColor, r(28, 29, 184, 38), L"AI Friends");
    DrawLabel(dc, smallFont_, AccentColor, r(30, 70, 178, 23), L"NEXT  /  你的桌面伙伴");
    // A cotton friend painted with local shapes, without extra assets or runtimes.
    FillCircle(dc, r(27, 135, 179, 179), RGB(220, 230, 213));
    FillCircle(dc, r(42, 147, 157, 157), RGB(237, 242, 229));
    FillCircle(dc, r(34, 166, 15, 15), RGB(247, 252, 240));
    FillCircle(dc, r(180, 278, 11, 11), RGB(191, 214, 186));
    FillCircle(dc, r(175, 139, 8, 8), RGB(213, 186, 129));
    FillCircle(dc, r(63, 275, 111, 22), RGB(207, 222, 199));
    FillCircle(dc, r(68, 193, 53, 60), RGB(209, 221, 200));
    FillCircle(dc, r(119, 193, 53, 60), RGB(209, 221, 200));
    FillCircle(dc, r(64, 179, 55, 64), RGB(255, 253, 242));
    FillCircle(dc, r(116, 179, 55, 64), RGB(255, 253, 242));
    FillCircle(dc, r(53, 205, 128, 77), RGB(255, 253, 242));
    FillCircle(dc, r(81, 169, 74, 81), RGB(255, 253, 242));
    FillCircle(dc, r(87, 226, 7, 10), TextColor);
    FillCircle(dc, r(140, 226, 7, 10), TextColor);
    FillCircle(dc, r(74, 241, 18, 8), RGB(240, 217, 192));
    FillCircle(dc, r(143, 241, 18, 8), RGB(240, 217, 192));
    FillRounded(dc, r(111, 242, 14, 4), Dip(4, layoutDpi_), RGB(157, 127, 99));
    FillRounded(dc, r(93, 271, 50, 14), Dip(14, layoutDpi_), RGB(119, 167, 132));
    FillRounded(dc, r(132, 275, 13, 18), Dip(8, layoutDpi_), RGB(119, 167, 132));
    DrawLabel(dc, bodyFont_, TextColor, r(28, 328, 181, 27), L"让陪伴，发生在日常。", DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    DrawLabel(dc, smallFont_, MutedTextColor, r(23, 363, 190, 40), L"一句回应，一点温暖。\n小棉会在桌面上等你。", DT_CENTER | DT_WORDBREAK);
    const int activeStep = completed_ ? 2 : installing_ || failed_ ? 1 : 0;
    const wchar_t* steps[] = {L"准备相遇", L"安放小棉", L"一起出发"};
    for (int index = 0; index < 3; ++index)
    {
        const int y = 426 + index * 31;
        const bool active = index <= activeStep;
        FillCircle(dc, r(34, y + 5, 18, 18), active ? AccentColor : RGB(216, 226, 209));
        const wchar_t* mark = index == 0 ? L"1" : index == 1 ? L"2" : L"3";
        DrawLabel(dc, smallFont_, active ? CardColor : MutedTextColor, r(34, y + 3, 18, 20), mark, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        DrawLabel(dc, smallFont_, active ? TextColor : MutedTextColor, r(64, y, 140, 28), steps[index]);
    }
    FillRounded(dc, r(282, 45, 86, 25), Dip(25, layoutDpi_), failed_ ? RGB(251, 233, 226) : AccentSoftColor);
    const wchar_t* badge = failed_ ? L"需要重试" : completed_ ? L"准备就绪" : installing_ ? L"正在准备"
        : downgrade_ ? L"版本切换" : repair_ ? L"修复安装" : existingInstallation_ ? L"版本更新" : L"初次见面";
    DrawLabel(dc, smallFont_, failed_ ? ErrorColor : AccentColor, r(282, 45, 86, 25), badge, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    if (preview_) DrawLabel(dc, smallFont_, MutedTextColor, r(622, 45, 112, 25), L"仅预览 · 不会安装", DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    FillRounded(dc, {Dip(282, layoutDpi_), Dip(191, layoutDpi_), client.right - Dip(46, layoutDpi_), Dip(258, layoutDpi_)}, Dip(16, layoutDpi_), RGB(243, 246, 239));
    if (existingInstallation_ && !completed_)
    {
        DrawLabel(dc, smallFont_, MutedTextColor, r(300, 199, 170, 22), L"当前版本");
        DrawLabel(dc, bodyFont_, TextColor, r(300, 224, 163, 25), installedVersion_.empty() ? L"已安装" : installedVersion_.c_str());
        const auto arrow = r(485, 210, 35, 31);
        const int centerY = (arrow.top + arrow.bottom) / 2;
        const HPEN arrowPen = CreatePen(PS_SOLID, Dip(2, layoutDpi_), AccentColor);
        const auto previousPen = SelectObject(dc, arrowPen);
        MoveToEx(dc, arrow.left + Dip(6, layoutDpi_), centerY, nullptr);
        LineTo(dc, arrow.right - Dip(6, layoutDpi_), centerY);
        MoveToEx(dc, arrow.right - Dip(13, layoutDpi_), centerY - Dip(6, layoutDpi_), nullptr);
        LineTo(dc, arrow.right - Dip(6, layoutDpi_), centerY);
        LineTo(dc, arrow.right - Dip(13, layoutDpi_), centerY + Dip(6, layoutDpi_));
        SelectObject(dc, previousPen); DeleteObject(arrowPen);
        DrawLabel(dc, smallFont_, MutedTextColor, r(551, 199, 163, 22), repair_ ? L"修复至" : L"即将安装");
        DrawLabel(dc, bodyFont_, AccentColor, r(551, 224, 163, 25), targetVersion_.c_str());
    }
    else
    {
        DrawLabel(dc, smallFont_, MutedTextColor, r(300, 199, 260, 22), L"AI Friends Next");
        DrawLabel(dc, bodyFont_, TextColor, r(300, 224, 170, 25), targetVersion_.c_str());
        DrawLabel(dc, smallFont_, AccentColor, r(569, 211, 145, 26), completed_ ? L"已安装到你的电脑" : L"安装到当前账户", DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    }
    wchar_t percentage[16]{}; swprintf_s(percentage, L"%d%%", progressPosition_ / 10);
    DrawLabel(dc, smallFont_, failed_ ? ErrorColor : AccentColor,
        {client.right - Dip(99, layoutDpi_), Dip(390, layoutDpi_), client.right - Dip(46, layoutDpi_), Dip(413, layoutDpi_)},
        percentage, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    BitBlt(deviceContext, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBitmap); DeleteObject(bitmap); DeleteDC(dc);
}

void InstallerApplication::DrawButton(const DRAWITEMSTRUCT& item) noexcept
{
    const bool primary = item.CtlID == InstallButtonId || item.CtlID == FinishButtonId;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    FillRect(item.hDC, &item.rcItem, cardBrush_);
    RECT rectangle = item.rcItem;
    InflateRect(&rectangle, -Dip(1, layoutDpi_), -Dip(1, layoutDpi_));
    const COLORREF fill = primary ? disabled ? RGB(192, 209, 192) : pressed ? RGB(35, 86, 68) : AccentColor
        : pressed ? RGB(239, 243, 234) : CardColor;
    FillRounded(item.hDC, rectangle, Dip(14, layoutDpi_), fill);
    wchar_t text[128]{}; GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, primary ? CardColor : disabled ? RGB(158, 170, 156) : MutedTextColor);
    const HGDIOBJ oldFont = SelectObject(item.hDC, item.CtlID == ErrorDetailsButtonId ? smallFont_ : bodyFont_);
    DrawTextW(item.hDC, text, -1, &rectangle, DT_CENTER | DT_SINGLELINE | DT_VCENTER | ((item.itemState & ODS_NOACCEL) ? DT_HIDEPREFIX : 0));
    SelectObject(item.hDC, oldFont);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT))
    {
        InflateRect(&rectangle, -Dip(5, layoutDpi_), -Dip(5, layoutDpi_));
        DrawFocusRect(item.hDC, &rectangle);
    }
}

void InstallerApplication::ApplyReadyState()
{
    SetWindowTextW(title_, repair_ ? L"让小棉恢复好状态。" : existingInstallation_ ? L"给陪伴，一次焕新。" : L"把小棉带到桌面。");
    SetWindowTextW(tagline_, downgrade_ ? L"当前已安装较新版本，继续将切换到此安装包版本。"
        : repair_ ? L"重新安装当前版本的程序文件。\n你的设置和聊天记录会继续保留。"
        : existingInstallation_ ? L"更新小棉，继续熟悉的陪伴。\n你的设置和聊天记录会继续保留。"
        : L"轻轻一点，为桌面添一位新朋友。\n安装完成后，就可以和小棉见面了。");
    SetWindowTextW(installButton_, downgrade_ ? L"安装此版本(&I)" : repair_ ? L"开始修复(&I)" : existingInstallation_ ? L"开始更新(&I)" : L"开始安装(&I)");
    SetWindowTextW(status_, repair_ ? L"准备修复" : existingInstallation_ ? L"准备更新" : L"一切就绪，等待出发");
    SetWindowTextW(detail_, existingInstallation_ ? L"已保留现有桌面快捷方式选项。" : L"安装期间请保持此窗口开启。");
    InvalidateRect(windowHandle_, nullptr, TRUE);
}

void InstallerApplication::ApplyPreviewState(std::wstring_view state)
{
    if (state == L"update" || state == L"progress" || state == L"error" || state == L"verifying" || state == L"recovering")
    {
        existingInstallation_ = true; installedVersion_ = L"0.0.9";
        SendMessageW(desktopShortcutCheckBox_, BM_SETCHECK, BST_CHECKED, 0);
    }
    if (state == L"repair")
    {
        existingInstallation_ = true; installedVersion_ = targetVersion_; repair_ = true;
    }
    ApplyReadyState();
    if (state == L"progress" || state == L"verifying" || state == L"recovering")
    {
        SetInstallState(true);
        auto progress = std::make_unique<ProgressMessage>();
        progress->progress = state == L"recovering" ? InstallationProgress{0, 1000, L"正在恢复安装前的状态…"}
            : state == L"verifying" ? InstallationProgress{15, 1000, L"正在验证安装包…"}
            : InstallationProgress{465, 1000, L"正在解包：preview-only"};
        ApplyProgress(progress.release());
    }
    else if (state == L"complete" || state == L"warning")
    {
        if (state == L"warning") completionWarning_ = L"安装已完成，部分旧文件将稍后清理。";
        completed_ = true; ShowCompletedState();
    }
    else if (state == L"error")
    {
        progressPosition_ = 465;
        SetProgressPosition(progressBar_, progressPosition_);
        ShowFailedState(L"这是错误状态的界面预览，没有执行安装或修改任何文件。\n\n真实安装失败时，此处显示便于排查的详细原因。");
    }
}

void InstallerApplication::StartInstallation()
{
    if (installing_ || completed_) return;
    if (preview_) { completed_ = true; ShowCompletedState(); return; }
    if (!ConfirmCharacterHostStopped(windowHandle_)) return;
    if (worker_.joinable()) worker_.join();
    InstallationRequest request;
    request.paths = paths_;
    request.setupExecutable = GetCurrentExecutablePath();
    request.createDesktopShortcut = IsChecked(desktopShortcutCheckBox_);
    SetInstallState(true);
    try
    {
        worker_ = std::thread(&InstallerApplication::RunInstallationWorker, this, std::move(request), windowHandle_);
    }
    catch (...)
    {
        SetInstallState(false);
        throw;
    }
}

void InstallerApplication::RunInstallationWorker(InstallationRequest request, HWND notificationWindow) noexcept
{
    auto completion = std::make_unique<CompletionMessage>();
    try
    {
        InstallEmbeddedPayload(request, [notificationWindow, lastExtractionNotification = ULONGLONG{0}](const InstallationProgress& progress) mutable {
            // Large payloads can emit a callback for every chunk. Keep the UI queue
            // responsive while always delivering phase changes and recovery warnings.
            if (!progress.warning && progress.status.starts_with(L"正在解包"))
            {
                const ULONGLONG now = GetTickCount64();
                if (now - lastExtractionNotification < 50) return;
                lastExtractionNotification = now;
            }
            auto message = std::make_unique<ProgressMessage>(); message->progress = progress;
            if (PostMessageW(notificationWindow, InstallProgressMessage, 0, reinterpret_cast<LPARAM>(message.get())) != FALSE)
                static_cast<void>(message.release());
        });
        completion->succeeded = true;
    }
    catch (const std::exception& exception) { completion->error = ExceptionMessage(exception); }
    catch (...) { completion->error = L"安装过程中发生未知错误。"; }
    if (PostMessageW(notificationWindow, InstallCompleteMessage, 0, reinterpret_cast<LPARAM>(completion.get())) != FALSE)
        static_cast<void>(completion.release());
}

void InstallerApplication::ApplyProgress(ProgressMessage* rawMessage) noexcept
{
    std::unique_ptr<ProgressMessage> message(rawMessage);
    if (message == nullptr) return;
    if (message->progress.warning) completionWarning_ = message->progress.status;
    if (message->progress.totalBytes > 0)
    {
        const long double ratio = static_cast<long double>(message->progress.completedBytes) / static_cast<long double>(message->progress.totalBytes);
        progressPosition_ = static_cast<int>(std::clamp(ratio, 0.0L, 1.0L) * 1000.0L);
    }
    const wchar_t* stage = progressPosition_ < 50 ? L"正在确认安装包" : progressPosition_ < 825 ? L"正在安放小棉的文件"
        : progressPosition_ < 860 ? L"正在检查文件完整性" : progressPosition_ < 910 ? L"正在应用新版本"
        : progressPosition_ < 955 ? L"正在配置应用" : L"正在完成最后的准备";
    // Preserve recovery and maintenance stages; hide only per-file extraction paths.
    const std::wstring& backendStatus = message->progress.status;
    if (!message->progress.warning && !backendStatus.empty() && backendStatus.size() < 80
        && !backendStatus.starts_with(L"正在解包") && backendStatus.find_first_of(L"\\/\r\n") == std::wstring::npos)
        stage = backendStatus.c_str();
    SetWindowTextW(status_, stage);
    SetWindowTextW(detail_, backendStatus.find(L"恢复") != std::wstring::npos ? L"正在保护已有安装，请保持窗口开启。"
        : progressPosition_ < 50 ? L"正在检查安装包和本机状态，这可能需要一些时间。"
        : progressPosition_ < 825 ? L"语音和角色资源较大，请耐心等待。" : L"即将完成，请保持窗口开启。");
    SetProgressPosition(progressBar_, progressPosition_, installing_ && progressPosition_ < 50);
    InvalidateRect(windowHandle_, nullptr, FALSE);
}

void InstallerApplication::CompleteInstallation(CompletionMessage* rawMessage) noexcept
{
    std::unique_ptr<CompletionMessage> message(rawMessage);
    if (worker_.joinable()) worker_.join();
    SetInstallState(false);
    if (message == nullptr || !message->succeeded)
    {
        ShowFailedState(message != nullptr && !message->error.empty() ? message->error : L"安装未完成，请检查可用磁盘空间后重试。");
        return;
    }
    completed_ = true; ShowCompletedState();
}

void InstallerApplication::ShowFailedState(std::wstring error)
{
    failed_ = true; error_ = std::move(error);
    SetWindowTextW(title_, repair_ ? L"修复暂未完成。" : existingInstallation_ ? L"更新暂未完成。" : L"安装暂未完成。");
    SetWindowTextW(tagline_, error_.find(L"恢复未完成") != std::wstring::npos
        ? L"自动恢复尚未完成，备份已保留。\n请查看详情，处理后重新运行安装器。"
        : L"这次安装未能完成。查看错误详情，\n处理后可以在这里重新尝试。");
    SetWindowTextW(status_, L"安装未完成，请重试");
    SetWindowTextW(installButton_, repair_ ? L"重试修复(&I)" : existingInstallation_ ? L"重试更新(&I)" : L"重试安装(&I)");
    SetWindowTextW(errorDetailsButton_, L"查看错误详情(&E)");
    ShowWindow(detail_, SW_HIDE); ShowWindow(errorDetailsButton_, SW_SHOW);
    SetProgressPosition(progressBar_, progressPosition_);
    SendMessageW(progressBar_, PBM_SETSTATE, PBST_ERROR, 0);
    SetFocus(installButton_);
    InvalidateRect(windowHandle_, nullptr, TRUE);
}

void InstallerApplication::Finish()
{
    if (!completed_) return;
    if (!preview_ && IsChecked(launchCheckBox_))
    {
        try { LaunchCharacterHost(paths_); }
        catch (const std::exception& exception) { ReportError(ExceptionMessage(exception)); return; }
    }
    DestroyWindow(windowHandle_);
}

void InstallerApplication::SetInstallState(bool installing) noexcept
{
    installing_ = installing;
    EnableWindow(installButton_, installing ? FALSE : TRUE);
    EnableWindow(desktopShortcutCheckBox_, installing ? FALSE : TRUE);
    EnableWindow(cancelButton_, installing ? FALSE : TRUE);
    if (installing)
    {
        failed_ = false; error_.clear(); completionWarning_.clear(); progressPosition_ = 0;
        ShowWindow(errorDetailsButton_, SW_HIDE); ShowWindow(detail_, SW_SHOW);
        SetWindowTextW(title_, repair_ ? L"让小棉恢复好状态。" : existingInstallation_ ? L"正在为陪伴焕新。" : L"小棉正在搬进来。");
        SetWindowTextW(tagline_, L"稍等片刻，正在准备你的桌面伙伴。\n安装完成后，就可以继续下一步了。");
        SetWindowTextW(installButton_, L"请稍候…");
        SetWindowTextW(status_, L"正在确认安装包");
        SetWindowTextW(detail_, L"安装期间请保持此窗口开启。");
        SendMessageW(progressBar_, PBM_SETSTATE, PBST_NORMAL, 0);
        SetProgressPosition(progressBar_, 0, true);
        SetFocus(windowHandle_);
    }
    InvalidateRect(windowHandle_, nullptr, TRUE);
}

void InstallerApplication::ShowCompletedState() noexcept
{
    failed_ = false; progressPosition_ = 1000;
    SetWindowTextW(title_, L"小棉，准备好啦。");
    SetWindowTextW(tagline_, existingInstallation_ ? L"程序已经准备就绪，熟悉的陪伴还在。\n你的设置和聊天记录会继续保留。"
        : L"新的桌面伙伴已经安顿好。\n现在就和小棉打个招呼吧。");
    SetWindowTextW(status_, repair_ ? L"修复完成" : existingInstallation_ ? L"更新完成" : L"安装完成");
    SetWindowTextW(detail_, completionWarning_.empty() ? L"以后也可以从开始菜单找到小棉。" : L"安装已完成，部分旧文件将稍后清理。");
    SendMessageW(progressBar_, PBM_SETSTATE, PBST_NORMAL, 0);
    SetProgressPosition(progressBar_, 1000);
    ShowWindow(desktopShortcutCheckBox_, SW_HIDE); ShowWindow(installButton_, SW_HIDE);
    ShowWindow(cancelButton_, SW_HIDE); ShowWindow(errorDetailsButton_, SW_HIDE);
    ShowWindow(detail_, SW_SHOW); ShowWindow(launchCheckBox_, SW_SHOW); ShowWindow(finishButton_, SW_SHOW);
    if (!completionWarning_.empty())
    {
        error_ = completionWarning_;
        SetWindowTextW(errorDetailsButton_, L"查看提示详情(&E)");
        ShowWindow(errorDetailsButton_, SW_SHOW);
    }
    RECT client{};
    GetClientRect(windowHandle_, &client);
    LayoutControls(client.right, client.bottom);
    SetFocus(finishButton_);
    InvalidateRect(windowHandle_, nullptr, TRUE);
}

void InstallerApplication::ReportError(std::wstring_view message) noexcept
{
    const std::wstring ownedMessage(message);
    const bool warning = completed_ && !completionWarning_.empty();
    MessageBoxW(windowHandle_, ownedMessage.c_str(), warning ? L"AI Friends Next · 安装提示" : L"AI Friends Next · 错误详情",
        MB_OK | (warning ? MB_ICONINFORMATION : MB_ICONERROR));
}

void InstallerApplication::DestroyResources() noexcept
{
    if (windowHandle_ != nullptr && IsWindow(windowHandle_)) DestroyWindow(windowHandle_);
    windowHandle_ = nullptr;
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (brandFont_ != nullptr) DeleteObject(brandFont_);
    if (bodyFont_ != nullptr) DeleteObject(bodyFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    if (backgroundBrush_ != nullptr) DeleteObject(backgroundBrush_);
    if (cardBrush_ != nullptr) DeleteObject(cardBrush_);
    titleFont_ = nullptr; brandFont_ = nullptr; bodyFont_ = nullptr; smallFont_ = nullptr;
    backgroundBrush_ = nullptr; cardBrush_ = nullptr;
    if (windowClassRegistered_ && instance_ != nullptr) UnregisterClassW(WindowClassName, instance_);
    windowClassRegistered_ = false; instance_ = nullptr;
}
}
