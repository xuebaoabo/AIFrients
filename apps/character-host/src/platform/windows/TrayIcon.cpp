#include "platform/windows/TrayIcon.h"

#include "platform/windows/DesktopPresentationDebugLog.h"

#include <shellapi.h>

#include <algorithm>
#include <cwchar>
#include <stdexcept>
#include <utility>

namespace
{
constexpr wchar_t TrayWindowClassName[] = L"AIFriendsTrayIconWindow";
constexpr wchar_t TrayTooltip[] = L"AI Friends Next";
constexpr UINT TrayCallbackMessage = WM_APP + 20;
constexpr UINT TrayIconId = 1;
constexpr UINT FloatingCommandId = 1;
constexpr UINT DesktopCommandId = 2;
constexpr UINT ExitCommandId = 3;
constexpr UINT ChatCommandId = 4;
constexpr UINT OnlineApiUsageCommandId = 5;
constexpr UINT SettingsCommandId = 6;
constexpr UINT DesktopLifeCommandId = 7;
constexpr UINT DesktopNotesCommandId = 8;

NOTIFYICONDATAW CreateIconData(HWND windowHandle)
{
    NOTIFYICONDATAW iconData{};
    iconData.cbSize = sizeof(iconData);
    iconData.hWnd = windowHandle;
    iconData.uID = TrayIconId;
    iconData.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    iconData.uCallbackMessage = TrayCallbackMessage;
    iconData.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wcscpy_s(iconData.szTip, TrayTooltip);
    return iconData;
}
}

TrayIcon::~TrayIcon()
{
    Destroy();
}

void TrayIcon::Create(
    HINSTANCE instance,
    CommandCallback commandCallback)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("TrayIcon already owns a callback HWND.");
    }

    instance_ = instance;
    commandCallback_ = std::move(commandCallback);
    taskbarCreatedMessage_ = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = &TrayIcon::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.lpszClassName = TrayWindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        Destroy();
        throw std::runtime_error("RegisterClassExW for TrayIcon failed.");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        TrayWindowClassName,
        TrayTooltip,
        WS_POPUP,
        0,
        0,
        0,
        0,
        nullptr,
        nullptr,
        instance_,
        this);
    if (windowHandle_ == nullptr)
    {
        Destroy();
        throw std::runtime_error("CreateWindowExW for TrayIcon failed.");
    }

    AddIcon(true);
}

void TrayIcon::Destroy() noexcept
{
    commandCallback_ = {};
    if (iconAdded_ && windowHandle_ != nullptr)
    {
        NOTIFYICONDATAW iconData = CreateIconData(windowHandle_);
        static_cast<void>(Shell_NotifyIconW(NIM_DELETE, &iconData));
    }
    iconAdded_ = false;

    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;

    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(TrayWindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    taskbarCreatedMessage_ = 0;
    instance_ = nullptr;
}

void TrayIcon::NotifyFocusCompleted() noexcept
{
    if (!iconAdded_ || !windowHandle_) return;
    auto data = CreateIconData(windowHandle_);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;
    wcscpy_s(data.szInfoTitle, L"专注完成");
    wcscpy_s(data.szInfo, L"25 分钟专注已完成，休息一下吧。可以从小棉菜单重新打开专注条。");
    static_cast<void>(Shell_NotifyIconW(NIM_MODIFY, &data));
}

void TrayIcon::NotifyCompanionActionUnavailable(std::wstring_view text) noexcept
{
    if (!iconAdded_ || !windowHandle_ || text.empty()) return;
    auto data = CreateIconData(windowHandle_);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;
    wcscpy_s(data.szInfoTitle, L"小棉");
    auto length = std::min(text.size(), static_cast<std::size_t>(_countof(data.szInfo) - 1));
    // A truncated UTF-16 message must not leave half a surrogate pair at its end.
    if (length < text.size() && length > 0 && text[length - 1] >= 0xD800
        && text[length - 1] <= 0xDBFF) --length;
    std::copy_n(text.begin(), length, data.szInfo);
    data.szInfo[length] = L'\0';
    static_cast<void>(Shell_NotifyIconW(NIM_MODIFY, &data));
}

LRESULT CALLBACK TrayIcon::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    TrayIcon* trayIcon = reinterpret_cast<TrayIcon*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* createStructure = reinterpret_cast<CREATESTRUCTW*>(lParam);
        trayIcon = static_cast<TrayIcon*>(createStructure->lpCreateParams);
        trayIcon->windowHandle_ = windowHandle;
        SetWindowLongPtrW(
            windowHandle,
            GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(trayIcon));
    }

    if (trayIcon == nullptr)
    {
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    }

    try
    {
        const LRESULT result = trayIcon->HandleMessage(message, wParam, lParam);
        if (message == WM_NCDESTROY)
        {
            SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
            trayIcon->windowHandle_ = nullptr;
        }
        return result;
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"TrayIcon callback failed with an unexpected error.");
        return 0;
    }
}

LRESULT TrayIcon::HandleMessage(
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    static_cast<void>(wParam);
    if (message == TrayCallbackMessage)
    {
        const UINT notification = static_cast<UINT>(lParam);
        if (notification == WM_RBUTTONUP || notification == WM_CONTEXTMENU)
        {
            ShowContextMenu();
        }
        return 0;
    }

    if (taskbarCreatedMessage_ != 0 && message == taskbarCreatedMessage_)
    {
        iconAdded_ = false;
        AddIcon(false);
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void TrayIcon::AddIcon(bool throwOnFailure)
{
    NOTIFYICONDATAW iconData = CreateIconData(windowHandle_);
    if (Shell_NotifyIconW(NIM_ADD, &iconData))
    {
        iconAdded_ = true;
        return;
    }

    iconAdded_ = false;
    DesktopPresentationDebugLog::Write(
        L"Shell_NotifyIconW NIM_ADD failed for AI Friends Next.");
    if (throwOnFailure)
    {
        throw std::runtime_error("Shell_NotifyIconW NIM_ADD failed.");
    }
}

void TrayIcon::ShowContextMenu() noexcept
{
    HMENU menu = CreatePopupMenu();
    if (menu == nullptr)
    {
        DesktopPresentationDebugLog::Write(
            L"CreatePopupMenu failed for AI Friends Next tray icon.");
        return;
    }

    AppendMenuW(menu, MF_STRING, ChatCommandId, L"聊天");
    AppendMenuW(menu, MF_STRING, DesktopNotesCommandId, L"桌面便签\tCtrl+Alt+N");
    AppendMenuW(menu, MF_STRING, SettingsCommandId, L"设置");
    AppendMenuW(menu, MF_STRING, OnlineApiUsageCommandId, L"用量与费用");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, FloatingCommandId, L"浮窗模式");
    AppendMenuW(menu, MF_STRING, DesktopCommandId, L"桌面模式");
    AppendMenuW(menu, MF_STRING, DesktopLifeCommandId, L"真人桌面生活…");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, ExitCommandId, L"退出");

    POINT cursorPosition{};
    GetCursorPos(&cursorPosition);
    SetForegroundWindow(windowHandle_);
    const UINT selectedCommand = TrackPopupMenuEx(
        menu,
        TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
        cursorPosition.x,
        cursorPosition.y,
        windowHandle_,
        nullptr);
    PostMessageW(windowHandle_, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (!commandCallback_)
    {
        return;
    }
    switch (selectedCommand)
    {
    case ChatCommandId:
        commandCallback_(TrayIconCommand::Chat);
        break;
    case DesktopNotesCommandId:
        commandCallback_(TrayIconCommand::DesktopNotes);
        break;
    case SettingsCommandId:
        commandCallback_(TrayIconCommand::Settings);
        break;
    case OnlineApiUsageCommandId:
        commandCallback_(TrayIconCommand::OnlineApiUsage);
        break;
    case FloatingCommandId:
        commandCallback_(TrayIconCommand::Floating);
        break;
    case DesktopCommandId:
        commandCallback_(TrayIconCommand::Desktop);
        break;
    case DesktopLifeCommandId:
        commandCallback_(TrayIconCommand::DesktopLife);
        break;
    case ExitCommandId:
        commandCallback_(TrayIconCommand::Exit);
        break;
    default:
        break;
    }
}
