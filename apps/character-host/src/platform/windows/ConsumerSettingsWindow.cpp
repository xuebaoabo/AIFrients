#include "platform/windows/ConsumerSettingsWindow.h"

#include "chat/DialogueCredentialStore.h"
#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/RuntimeUiTheme.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsConsumerSettingsWindow";
constexpr wchar_t WindowTitle[] = L"AI Friends 设置";
constexpr int InitialClientWidthDip = 620;
constexpr int InitialClientHeightDip = 680;
constexpr int MarginDip = 24;

constexpr int LocalAiRadioId = 101;
constexpr int ByokAiRadioId = 102;
constexpr int VoiceOffRadioId = 201;
constexpr int VoiceDefaultRadioId = 202;
constexpr int VoiceCustomRadioId = 203;
constexpr int ProactiveQuietRadioId = 301;
constexpr int ProactiveNormalRadioId = 302;
constexpr int ProactiveActiveRadioId = 303;
constexpr int ProactiveCustomRadioId = 304;
constexpr int DisplayFloatingRadioId = 401;
constexpr int DisplayDesktopRadioId = 402;
constexpr int StartupCheckBoxId = 403;
constexpr int FloatingAlwaysOnTopCheckBoxId = 404;
constexpr int AdvancedButtonId = 501;
constexpr int SaveButtonId = 502;
constexpr int CancelButtonId = 503;
constexpr int DataManagementButtonId = 504;

int Dip(int value, unsigned int dpi) noexcept
{
    return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

void ThrowLastError(const char* stage)
{
    throw std::system_error(
        static_cast<int>(GetLastError()), std::system_category(), stage);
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
        ThrowLastError("CreateWindowExW for Consumer Settings control failed");
    }
    return control;
}

BOOL CALLBACK SetChildFont(HWND child, LPARAM font) noexcept
{
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}

bool IsChecked(HWND control) noexcept
{
    return SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

template<std::size_t Size>
void SelectRadioButton(
    const std::array<HWND, Size>& radioButtons,
    std::size_t selectedIndex) noexcept
{
    for (std::size_t index = 0; index < radioButtons.size(); ++index)
    {
        SendMessageW(
            radioButtons[index],
            BM_SETCHECK,
            index == selectedIndex ? BST_CHECKED : BST_UNCHECKED,
            0);
    }
}
}

ConsumerSettingsWindow::~ConsumerSettingsWindow()
{
    Destroy();
}

void ConsumerSettingsWindow::Create(HINSTANCE instance)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("Consumer Settings Window already owns an HWND.");
    }

    instance_ = instance;
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &ConsumerSettingsWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for Consumer Settings Window failed");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        WindowClassName,
        WindowTitle,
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
        const DWORD error = GetLastError();
        Destroy();
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "CreateWindowExW for Consumer Settings Window failed");
    }
    PositionInitialWindow();
}

void ConsumerSettingsWindow::Destroy() noexcept
{
    loadCallback_ = {};
    saveCallback_ = {};
    advancedCallback_ = {};
    dataManagementCallback_ = {};
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    title_ = nullptr;
    character_ = nullptr;
    aiHeading_ = nullptr;
    aiRadioButtons_.fill(nullptr);
    credentialStatus_ = nullptr;
    voiceHeading_ = nullptr;
    voiceRadioButtons_.fill(nullptr);
    voiceDescription_ = nullptr;
    proactiveHeading_ = nullptr;
    proactiveRadioButtons_.fill(nullptr);
    proactiveDescription_ = nullptr;
    displayHeading_ = nullptr;
    displayRadioButtons_.fill(nullptr);
    floatingAlwaysOnTopCheckBox_ = nullptr;
    startupCheckBox_ = nullptr;
    advancedButton_ = nullptr;
    dataManagementButton_ = nullptr;
    saveButton_ = nullptr;
    cancelButton_ = nullptr;
    if (controlFont_ != nullptr) DeleteObject(controlFont_);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (sectionFont_ != nullptr) DeleteObject(sectionFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    if (iconFont_ != nullptr) DeleteObject(iconFont_);
    if (backgroundBrush_ != nullptr) DeleteObject(backgroundBrush_);
    if (surfaceBrush_ != nullptr) DeleteObject(surfaceBrush_);
    controlFont_ = nullptr;
    titleFont_ = nullptr;
    sectionFont_ = nullptr;
    smallFont_ = nullptr;
    iconFont_ = nullptr;
    backgroundBrush_ = nullptr;
    surfaceBrush_ = nullptr;
    refreshWhenActivated_ = false;
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void ConsumerSettingsWindow::Show() noexcept
{
    if (windowHandle_ == nullptr)
    {
        return;
    }
    if (!IsVisible())
    {
        RefreshFromSource();
    }
    else if (refreshWhenActivated_)
    {
        refreshWhenActivated_ = false;
        RefreshFromSource();
    }
    ShowWindow(windowHandle_, SW_SHOWNORMAL);
    SetForegroundWindow(windowHandle_);
}

void ConsumerSettingsWindow::Hide() noexcept
{
    editingSettings_ = {};
    refreshWhenActivated_ = false;
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, SW_HIDE);
    }
}

void ConsumerSettingsWindow::Refresh() noexcept
{
    if (IsVisible())
    {
        RefreshFromSource();
    }
}

bool ConsumerSettingsWindow::IsVisible() const noexcept
{
    return windowHandle_ != nullptr && IsWindowVisible(windowHandle_);
}

bool ConsumerSettingsWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible()
        || (message.hwnd != windowHandle_
            && !IsChild(windowHandle_, message.hwnd)))
    {
        return false;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        Hide();
        return true;
    }
    if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN)
    {
        return false;
    }
    MSG dialogMessage = message;
    return IsDialogMessageW(windowHandle_, &dialogMessage) != FALSE;
}

void ConsumerSettingsWindow::SetLoadCallback(LoadCallback callback) noexcept
{
    loadCallback_ = std::move(callback);
}

void ConsumerSettingsWindow::SetSaveCallback(SaveCallback callback) noexcept
{
    saveCallback_ = std::move(callback);
}

void ConsumerSettingsWindow::SetAdvancedCallback(
    ActionCallback callback) noexcept
{
    advancedCallback_ = std::move(callback);
}

void ConsumerSettingsWindow::SetDataManagementCallback(
    ActionCallback callback) noexcept
{
    dataManagementCallback_ = std::move(callback);
}

LRESULT CALLBACK ConsumerSettingsWindow::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    ConsumerSettingsWindow* window =
        reinterpret_cast<ConsumerSettingsWindow*>(
            GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<ConsumerSettingsWindow*>(create->lpCreateParams);
        window->windowHandle_ = windowHandle;
        SetWindowLongPtrW(
            windowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (window == nullptr)
    {
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    }

    LRESULT result = 0;
    try
    {
        result = window->HandleMessage(message, wParam, lParam);
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Consumer Settings Window callback failed.");
        result = message == WM_CREATE ? -1 : 0;
    }
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
        window->windowHandle_ = nullptr;
    }
    return result;
}

LRESULT ConsumerSettingsWindow::HandleMessage(
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        layoutDpi_ = GetDpiForWindow(windowHandle_);
        RuntimeUiTheme::SetLayoutDpi(windowHandle_, layoutDpi_);
        backgroundBrush_ = CreateSolidBrush(RuntimeUiTheme::Background);
        surfaceBrush_ = CreateSolidBrush(RuntimeUiTheme::Surface);
        if (backgroundBrush_ == nullptr || surfaceBrush_ == nullptr)
        {
            ThrowLastError("CreateSolidBrush for Consumer Settings failed");
        }
        CreateControls();
        RecreateFonts(layoutDpi_);
        UpdateControlsFromSettings();
        return 0;
    case WM_SIZE:
        if (wParam != SIZE_MINIMIZED)
        {
            LayoutControls(
                static_cast<int>(LOWORD(lParam)),
                static_cast<int>(HIWORD(lParam)));
            InvalidateRect(windowHandle_, nullptr, TRUE);
        }
        return 0;
    case WM_DPICHANGED:
    {
        layoutDpi_ = HIWORD(wParam);
        RuntimeUiTheme::SetLayoutDpi(windowHandle_, layoutDpi_);
        RecreateFonts(layoutDpi_);
        const auto* rectangle = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(
            windowHandle_,
            nullptr,
            rectangle->left,
            rectangle->top,
            rectangle->right - rectangle->left,
            rectangle->bottom - rectangle->top,
            SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }
    case WM_ACTIVATE:
        if (LOWORD(wParam) != WA_INACTIVE && refreshWhenActivated_)
        {
            refreshWhenActivated_ = false;
            RefreshFromSource();
        }
        return 0;
    case WM_ERASEBKGND:
    {
        RECT client{};
        GetClientRect(windowHandle_, &client);
        FillRect(
            reinterpret_cast<HDC>(wParam),
            &client,
            backgroundBrush_ != nullptr
                ? backgroundBrush_
                : GetSysColorBrush(COLOR_WINDOW));
        return 1;
    }
    case WM_PAINT:
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(windowHandle_, &paint);
        Paint(deviceContext);
        EndPaint(windowHandle_, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        SetBkMode(deviceContext, TRANSPARENT);
        COLORREF color = RuntimeUiTheme::Text;
        if (control == character_ || control == voiceDescription_
            || control == proactiveDescription_)
        {
            color = RuntimeUiTheme::MutedText;
        }
        else if (control == credentialStatus_)
        {
            color = credentialConfigured_
                ? RuntimeUiTheme::Success
                : RuntimeUiTheme::MutedText;
        }
        SetTextColor(deviceContext, color);
        return reinterpret_cast<LRESULT>(
            control == title_ || control == character_
                ? backgroundBrush_
                : surfaceBrush_);
    }
    case WM_CTLCOLORBTN:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        return reinterpret_cast<LRESULT>(surfaceBrush_);
    }
    case WM_DRAWITEM:
        DrawOwnerDrawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    case WM_COMMAND:
    {
        const int id = LOWORD(wParam);
        if (HIWORD(wParam) != BN_CLICKED)
        {
            break;
        }
        if ((id >= LocalAiRadioId && id <= ByokAiRadioId)
            || (id >= VoiceOffRadioId && id <= VoiceCustomRadioId)
            || (id >= ProactiveQuietRadioId
                && id <= ProactiveCustomRadioId)
            || (id >= DisplayFloatingRadioId
                && id <= DisplayDesktopRadioId)
            || id == StartupCheckBoxId
            || id == FloatingAlwaysOnTopCheckBoxId)
        {
            UpdateEditingSettingsFromControls();
            UpdateCredentialStatus();
            return 0;
        }
        if (id == SaveButtonId)
        {
            UpdateEditingSettingsFromControls();
            if (saveCallback_ && saveCallback_(editingSettings_))
            {
                Hide();
            }
            else
            {
                MessageBoxW(
                    windowHandle_,
                    L"设置保存失败。原有设置未更改，请检查本机存储或 Windows 启动项权限后重试。",
                    L"保存失败",
                    MB_OK | MB_ICONERROR);
                RefreshFromSource();
            }
            return 0;
        }
        if (id == CancelButtonId)
        {
            Hide();
            return 0;
        }
        if (id == AdvancedButtonId && advancedCallback_)
        {
            refreshWhenActivated_ = true;
            advancedCallback_();
            return 0;
        }
        if (id == DataManagementButtonId && dataManagementCallback_)
        {
            dataManagementCallback_();
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        Hide();
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void ConsumerSettingsWindow::CreateControls()
{
    title_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"设置", SS_LEFT);
    character_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"角色：小棉", SS_LEFT);

    aiHeading_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"AI", SS_LEFT);
    aiRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"使用本机 AI",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, LocalAiRadioId);
    aiRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"使用自己的 API",
        BS_AUTORADIOBUTTON | WS_TABSTOP, ByokAiRadioId);
    credentialStatus_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"", SS_LEFT);

    voiceHeading_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"声音", SS_LEFT);
    voiceRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"关闭声音",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, VoiceOffRadioId);
    voiceRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"默认声音",
        BS_AUTORADIOBUTTON | WS_TABSTOP, VoiceDefaultRadioId);
    voiceRadioButtons_[2] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"自定义（高级设置）",
        BS_AUTORADIOBUTTON | WS_TABSTOP, VoiceCustomRadioId);
    voiceDescription_ = CreateControl(
        instance_, windowHandle_, L"STATIC",
        L"关闭声音不会清除高级语音参数。", SS_LEFT);

    proactiveHeading_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"主动陪伴", SS_LEFT);
    proactiveRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"安静",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP,
        ProactiveQuietRadioId);
    proactiveRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"普通",
        BS_AUTORADIOBUTTON | WS_TABSTOP, ProactiveNormalRadioId);
    proactiveRadioButtons_[2] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"主动",
        BS_AUTORADIOBUTTON | WS_TABSTOP, ProactiveActiveRadioId);
    proactiveRadioButtons_[3] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"自定义",
        BS_AUTORADIOBUTTON | WS_TABSTOP, ProactiveCustomRadioId);
    proactiveDescription_ = CreateControl(
        instance_, windowHandle_, L"STATIC",
        L"自定义表示高级设置与预设不完全一致。", SS_LEFT);

    displayHeading_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"显示与启动", SS_LEFT);
    displayRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"浮窗模式",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP,
        DisplayFloatingRadioId);
    displayRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"桌面模式",
        BS_AUTORADIOBUTTON | WS_TABSTOP, DisplayDesktopRadioId);
    floatingAlwaysOnTopCheckBox_ = CreateControl(
        instance_, windowHandle_, L"BUTTON",
        L"Floating 始终置顶（仅浮窗模式生效）",
        BS_AUTOCHECKBOX | WS_GROUP | WS_TABSTOP,
        FloatingAlwaysOnTopCheckBoxId);
    startupCheckBox_ = CreateControl(
        instance_, windowHandle_, L"BUTTON",
        L"登录 Windows 时自动启动 AI Friends",
        BS_AUTOCHECKBOX | WS_GROUP | WS_TABSTOP,
        StartupCheckBoxId);

    advancedButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"高级设置...",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, AdvancedButtonId);
    dataManagementButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"数据管理...",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, DataManagementButtonId);
    saveButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"保存",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, SaveButtonId);
    cancelButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"取消",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, CancelButtonId);
    RuntimeUiTheme::StyleOwnerDrawButton(advancedButton_);
    RuntimeUiTheme::StyleOwnerDrawButton(dataManagementButton_);
    RuntimeUiTheme::StyleOwnerDrawButton(saveButton_);
    RuntimeUiTheme::StyleOwnerDrawButton(cancelButton_);
}

void ConsumerSettingsWindow::LayoutControls(int width, int) noexcept
{
    if (title_ == nullptr)
    {
        return;
    }
    const unsigned int dpi = layoutDpi_;
    const int margin = Dip(MarginDip, dpi);
    const int contentWidth = std::max(1, width - margin * 2);
    const int cardLeft = margin;
    const int cardRight = margin + contentWidth;

    MoveWindow(title_, margin, Dip(18, dpi), contentWidth, Dip(36, dpi), TRUE);
    MoveWindow(
        character_, margin, Dip(57, dpi), contentWidth, Dip(24, dpi), TRUE);

    cardRectangles_[0] = RECT{
        cardLeft, Dip(90, dpi), cardRight, Dip(196, dpi)};
    cardRectangles_[1] = RECT{
        cardLeft, Dip(208, dpi), cardRight, Dip(324, dpi)};
    cardRectangles_[2] = RECT{
        cardLeft, Dip(336, dpi), cardRight, Dip(452, dpi)};
    cardRectangles_[3] = RECT{
        cardLeft, Dip(464, dpi), cardRight, Dip(584, dpi)};

    const int innerLeft = cardLeft + Dip(20, dpi);
    MoveWindow(aiHeading_, innerLeft, Dip(102, dpi), Dip(120, dpi), Dip(25, dpi), TRUE);
    MoveWindow(
        aiRadioButtons_[0], innerLeft, Dip(133, dpi), Dip(180, dpi), Dip(28, dpi), TRUE);
    MoveWindow(
        aiRadioButtons_[1], innerLeft + Dip(210, dpi), Dip(133, dpi),
        Dip(210, dpi), Dip(28, dpi), TRUE);
    MoveWindow(
        credentialStatus_, innerLeft + Dip(210, dpi), Dip(165, dpi),
        contentWidth - Dip(250, dpi), Dip(22, dpi), TRUE);

    MoveWindow(
        voiceHeading_, innerLeft, Dip(220, dpi), Dip(160, dpi), Dip(25, dpi), TRUE);
    MoveWindow(
        voiceRadioButtons_[0], innerLeft, Dip(251, dpi), Dip(130, dpi), Dip(28, dpi), TRUE);
    MoveWindow(
        voiceRadioButtons_[1], innerLeft + Dip(140, dpi), Dip(251, dpi),
        Dip(130, dpi), Dip(28, dpi), TRUE);
    MoveWindow(
        voiceRadioButtons_[2], innerLeft + Dip(280, dpi), Dip(251, dpi),
        Dip(230, dpi), Dip(28, dpi), TRUE);
    MoveWindow(
        voiceDescription_, innerLeft, Dip(288, dpi),
        contentWidth - Dip(40, dpi), Dip(22, dpi), TRUE);

    MoveWindow(
        proactiveHeading_, innerLeft, Dip(348, dpi),
        Dip(160, dpi), Dip(25, dpi), TRUE);
    for (std::size_t index = 0; index < proactiveRadioButtons_.size(); ++index)
    {
        MoveWindow(
            proactiveRadioButtons_[index],
            innerLeft + static_cast<int>(index) * Dip(125, dpi),
            Dip(379, dpi),
            Dip(115, dpi),
            Dip(28, dpi),
            TRUE);
    }
    MoveWindow(
        proactiveDescription_, innerLeft, Dip(416, dpi),
        contentWidth - Dip(40, dpi), Dip(22, dpi), TRUE);

    MoveWindow(
        displayHeading_, innerLeft, Dip(476, dpi),
        Dip(180, dpi), Dip(25, dpi), TRUE);
    MoveWindow(
        displayRadioButtons_[0], innerLeft, Dip(505, dpi),
        Dip(150, dpi), Dip(26, dpi), TRUE);
    MoveWindow(
        displayRadioButtons_[1], innerLeft + Dip(160, dpi), Dip(505, dpi),
        Dip(150, dpi), Dip(26, dpi), TRUE);
    MoveWindow(
        floatingAlwaysOnTopCheckBox_, innerLeft, Dip(532, dpi),
        contentWidth - Dip(40, dpi), Dip(24, dpi), TRUE);
    MoveWindow(
        startupCheckBox_, innerLeft, Dip(558, dpi),
        contentWidth - Dip(40, dpi), Dip(24, dpi), TRUE);

    MoveWindow(
        advancedButton_, margin, Dip(618, dpi),
        Dip(140, dpi), Dip(44, dpi), TRUE);
    MoveWindow(
        dataManagementButton_, margin + Dip(150, dpi), Dip(618, dpi),
        Dip(140, dpi), Dip(44, dpi), TRUE);
    MoveWindow(
        cancelButton_, width - margin - Dip(270, dpi), Dip(618, dpi),
        Dip(120, dpi), Dip(44, dpi), TRUE);
    MoveWindow(
        saveButton_, width - margin - Dip(132, dpi), Dip(618, dpi),
        Dip(132, dpi), Dip(44, dpi), TRUE);
}

void ConsumerSettingsWindow::Paint(HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(windowHandle_, &client);
    RuntimeUiTheme::Fill(deviceContext, client, RuntimeUiTheme::Background);
    for (const RECT& rectangle : cardRectangles_)
    {
        RuntimeUiTheme::DrawCard(deviceContext, rectangle, layoutDpi_);
    }
    RECT separator{
        Dip(MarginDip, layoutDpi_),
        Dip(602, layoutDpi_),
        client.right - Dip(MarginDip, layoutDpi_),
        Dip(603, layoutDpi_)};
    RuntimeUiTheme::Fill(deviceContext, separator, RuntimeUiTheme::Border);
}

void ConsumerSettingsWindow::RecreateFonts(unsigned int dpi) noexcept
{
    if (controlFont_ != nullptr) DeleteObject(controlFont_);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (sectionFont_ != nullptr) DeleteObject(sectionFont_);
    if (smallFont_ != nullptr) DeleteObject(smallFont_);
    if (iconFont_ != nullptr) DeleteObject(iconFont_);
    controlFont_ = RuntimeUiTheme::CreateUiFont(dpi, 15, FW_NORMAL);
    titleFont_ = RuntimeUiTheme::CreateUiFont(dpi, 26, FW_SEMIBOLD);
    sectionFont_ = RuntimeUiTheme::CreateUiFont(dpi, 17, FW_SEMIBOLD);
    smallFont_ = RuntimeUiTheme::CreateUiFont(dpi, 13, FW_NORMAL);
    iconFont_ = RuntimeUiTheme::CreateIconFont(dpi, 15);
    EnumChildWindows(
        windowHandle_, SetChildFont, reinterpret_cast<LPARAM>(controlFont_));
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
    SendMessageW(aiHeading_, WM_SETFONT, reinterpret_cast<WPARAM>(sectionFont_), TRUE);
    SendMessageW(
        voiceHeading_, WM_SETFONT, reinterpret_cast<WPARAM>(sectionFont_), TRUE);
    SendMessageW(
        proactiveHeading_, WM_SETFONT,
        reinterpret_cast<WPARAM>(sectionFont_), TRUE);
    SendMessageW(
        displayHeading_, WM_SETFONT,
        reinterpret_cast<WPARAM>(sectionFont_), TRUE);
    SendMessageW(
        character_, WM_SETFONT, reinterpret_cast<WPARAM>(smallFont_), TRUE);
    SendMessageW(
        credentialStatus_, WM_SETFONT,
        reinterpret_cast<WPARAM>(smallFont_), TRUE);
    SendMessageW(
        voiceDescription_, WM_SETFONT,
        reinterpret_cast<WPARAM>(smallFont_), TRUE);
    SendMessageW(
        proactiveDescription_, WM_SETFONT,
        reinterpret_cast<WPARAM>(smallFont_), TRUE);
}

void ConsumerSettingsWindow::PositionInitialWindow()
{
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    RECT rectangle{
        0,
        0,
        Dip(InitialClientWidthDip, dpi),
        Dip(InitialClientHeightDip, dpi)};
    const DWORD style = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_STYLE));
    const DWORD extendedStyle = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
    if (!AdjustWindowRectExForDpi(
            &rectangle, style, FALSE, extendedStyle, dpi))
    {
        ThrowLastError("AdjustWindowRectExForDpi for Consumer Settings failed");
    }
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(
            MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY),
            &monitor))
    {
        ThrowLastError("GetMonitorInfoW for Consumer Settings failed");
    }
    const int width = rectangle.right - rectangle.left;
    const int height = rectangle.bottom - rectangle.top;
    SetWindowPos(
        windowHandle_,
        nullptr,
        monitor.rcWork.left + (monitor.rcWork.right - monitor.rcWork.left - width) / 2,
        monitor.rcWork.top + (monitor.rcWork.bottom - monitor.rcWork.top - height) / 2,
        width,
        height,
        SWP_NOACTIVATE | SWP_NOZORDER | SWP_HIDEWINDOW);
}

void ConsumerSettingsWindow::RefreshFromSource() noexcept
{
    try
    {
        if (loadCallback_)
        {
            editingSettings_ = loadCallback_();
        }
        credentialConfigured_ = DialogueCredentialStore::HasDeepSeekApiKey();
        UpdateControlsFromSettings();
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"Consumer Settings could not refresh current values.");
    }
}

void ConsumerSettingsWindow::UpdateControlsFromSettings() noexcept
{
    SelectRadioButton(
        aiRadioButtons_,
        editingSettings_.aiMode == ConsumerAiMode::Byok ? 1U : 0U);

    std::size_t voiceIndex = 0;
    switch (editingSettings_.voiceMode)
    {
    case ConsumerVoiceMode::Off: voiceIndex = 0; break;
    case ConsumerVoiceMode::Default: voiceIndex = 1; break;
    case ConsumerVoiceMode::Custom: voiceIndex = 2; break;
    }
    SelectRadioButton(voiceRadioButtons_, voiceIndex);

    std::size_t proactiveIndex = 0;
    switch (editingSettings_.proactiveLevel)
    {
    case ConsumerProactiveLevel::Quiet: proactiveIndex = 0; break;
    case ConsumerProactiveLevel::Normal: proactiveIndex = 1; break;
    case ConsumerProactiveLevel::Active: proactiveIndex = 2; break;
    case ConsumerProactiveLevel::Custom: proactiveIndex = 3; break;
    }
    SelectRadioButton(proactiveRadioButtons_, proactiveIndex);

    SelectRadioButton(
        displayRadioButtons_,
        editingSettings_.displayMode == ConsumerDisplayMode::Desktop
            ? 1U
            : 0U);
    SendMessageW(
        floatingAlwaysOnTopCheckBox_,
        BM_SETCHECK,
        editingSettings_.floatingAlwaysOnTop ? BST_CHECKED : BST_UNCHECKED,
        0);
    SendMessageW(
        startupCheckBox_,
        BM_SETCHECK,
        editingSettings_.startupMode == ConsumerStartupMode::Enabled
            ? BST_CHECKED
            : BST_UNCHECKED,
        0);
    UpdateCredentialStatus();
}

void ConsumerSettingsWindow::UpdateEditingSettingsFromControls() noexcept
{
    editingSettings_.aiMode = IsChecked(aiRadioButtons_[1])
        ? ConsumerAiMode::Byok
        : ConsumerAiMode::Local;
    if (IsChecked(voiceRadioButtons_[0]))
        editingSettings_.voiceMode = ConsumerVoiceMode::Off;
    else if (IsChecked(voiceRadioButtons_[1]))
        editingSettings_.voiceMode = ConsumerVoiceMode::Default;
    else
        editingSettings_.voiceMode = ConsumerVoiceMode::Custom;

    if (IsChecked(proactiveRadioButtons_[0]))
        editingSettings_.proactiveLevel = ConsumerProactiveLevel::Quiet;
    else if (IsChecked(proactiveRadioButtons_[1]))
        editingSettings_.proactiveLevel = ConsumerProactiveLevel::Normal;
    else if (IsChecked(proactiveRadioButtons_[2]))
        editingSettings_.proactiveLevel = ConsumerProactiveLevel::Active;
    else
        editingSettings_.proactiveLevel = ConsumerProactiveLevel::Custom;

    editingSettings_.displayMode = IsChecked(displayRadioButtons_[1])
        ? ConsumerDisplayMode::Desktop
        : ConsumerDisplayMode::Floating;
    editingSettings_.floatingAlwaysOnTop =
        IsChecked(floatingAlwaysOnTopCheckBox_);
    editingSettings_.startupMode = IsChecked(startupCheckBox_)
        ? ConsumerStartupMode::Enabled
        : ConsumerStartupMode::Disabled;
}

void ConsumerSettingsWindow::UpdateCredentialStatus() noexcept
{
    const bool showStatus = editingSettings_.aiMode == ConsumerAiMode::Byok;
    SetWindowTextW(
        credentialStatus_,
        credentialConfigured_
            ? L"● API Key 已配置"
            : L"API Key 尚未配置，请在高级设置中配置");
    ShowWindow(credentialStatus_, showStatus ? SW_SHOW : SW_HIDE);
}

void ConsumerSettingsWindow::DrawOwnerDrawButton(
    const DRAWITEMSTRUCT& item) noexcept
{
    if (item.CtlID == SaveButtonId)
    {
        RuntimeUiTheme::DrawOutlineButton(
            item, L"\xE74E", iconFont_, true);
    }
    else if (item.CtlID == AdvancedButtonId)
    {
        RuntimeUiTheme::DrawOutlineButton(item, L"\xE713", iconFont_);
    }
    else if (item.CtlID == DataManagementButtonId)
    {
        RuntimeUiTheme::DrawOutlineButton(item, L"\xE8B7", iconFont_);
    }
    else
    {
        RuntimeUiTheme::DrawOutlineButton(item, L"\xE711", iconFont_);
    }
}
