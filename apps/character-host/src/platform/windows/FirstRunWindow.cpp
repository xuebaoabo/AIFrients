#include "platform/windows/FirstRunWindow.h"

#include "platform/windows/DesktopPresentationDebugLog.h"
#include "platform/windows/RuntimeUiTheme.h"

#include <algorithm>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsFirstRunWindow";
constexpr wchar_t WindowTitle[] = L"欢迎使用 AI Friends";
constexpr int InitialClientWidthDip = 620;
constexpr int InitialClientHeightDip = 520;
constexpr int MarginDip = 28;

constexpr int LocalAiRadioId = 101;
constexpr int ByokAiRadioId = 102;
constexpr int ApiKeyEditId = 103;
constexpr int VoiceOffRadioId = 201;
constexpr int VoiceDefaultRadioId = 202;
constexpr int DisplayFloatingRadioId = 301;
constexpr int DisplayDesktopRadioId = 302;
constexpr int ProactiveQuietRadioId = 401;
constexpr int ProactiveNormalRadioId = 402;
constexpr int ProactiveActiveRadioId = 403;
constexpr int StartupCheckBoxId = 501;
constexpr int BackButtonId = 601;
constexpr int NextButtonId = 602;
constexpr int CancelButtonId = 603;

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
    int id = 0,
    DWORD extendedStyle = 0)
{
    HWND control = CreateWindowExW(
        extendedStyle,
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
        ThrowLastError("CreateWindowExW for First Run control failed");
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
    const std::array<HWND, Size>& controls,
    std::size_t selectedIndex) noexcept
{
    for (std::size_t index = 0; index < controls.size(); ++index)
    {
        SendMessageW(
            controls[index],
            BM_SETCHECK,
            index == selectedIndex ? BST_CHECKED : BST_UNCHECKED,
            0);
    }
}

template<std::size_t Size>
void SetControlsVisible(
    const std::array<HWND, Size>& controls,
    bool visible) noexcept
{
    for (HWND control : controls)
    {
        ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
    }
}

std::wstring ReadControlText(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    if (length <= 0)
    {
        return {};
    }
    std::vector<wchar_t> buffer(static_cast<std::size_t>(length) + 1U, L'\0');
    const int copied = GetWindowTextW(
        control,
        buffer.data(),
        static_cast<int>(buffer.size()));
    return copied > 0
        ? std::wstring(buffer.data(), static_cast<std::size_t>(copied))
        : std::wstring{};
}

void SecureClear(std::wstring& value) noexcept
{
    if (!value.empty())
    {
        SecureZeroMemory(value.data(), value.size() * sizeof(wchar_t));
        value.clear();
    }
}

const wchar_t* VoiceName(ConsumerVoiceMode mode) noexcept
{
    return mode == ConsumerVoiceMode::Off ? L"暂时不用声音" : L"小棉默认声音";
}

const wchar_t* DisplayName(ConsumerDisplayMode mode) noexcept
{
    return mode == ConsumerDisplayMode::Desktop ? L"桌面" : L"浮窗";
}

const wchar_t* ProactiveName(ConsumerProactiveLevel level) noexcept
{
    switch (level)
    {
    case ConsumerProactiveLevel::Quiet: return L"安静";
    case ConsumerProactiveLevel::Active: return L"主动";
    case ConsumerProactiveLevel::Normal:
    case ConsumerProactiveLevel::Custom:
    default:
        return L"普通";
    }
}
}

FirstRunWindow::~FirstRunWindow()
{
    Destroy();
}

void FirstRunWindow::Create(HINSTANCE instance)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("First Run Window already owns an HWND.");
    }

    instance_ = instance;
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &FirstRunWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for First Run Window failed");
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
            "CreateWindowExW for First Run Window failed");
    }
    PositionInitialWindow();
}

void FirstRunWindow::Destroy() noexcept
{
    aiValidationCallback_ = {};
    completeCallback_ = {};
    cancelCallback_ = {};
    ClearApiKey();
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    title_ = nullptr;
    body_ = nullptr;
    aiRadioButtons_.fill(nullptr);
    apiKeyLabel_ = nullptr;
    apiKeyEdit_ = nullptr;
    voiceRadioButtons_.fill(nullptr);
    displayRadioButtons_.fill(nullptr);
    proactiveRadioButtons_.fill(nullptr);
    startupCheckBox_ = nullptr;
    summary_ = nullptr;
    backButton_ = nullptr;
    nextButton_ = nullptr;
    cancelButton_ = nullptr;
    if (controlFont_ != nullptr) DeleteObject(controlFont_);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (bodyFont_ != nullptr) DeleteObject(bodyFont_);
    if (backgroundBrush_ != nullptr) DeleteObject(backgroundBrush_);
    if (surfaceBrush_ != nullptr) DeleteObject(surfaceBrush_);
    controlFont_ = nullptr;
    titleFont_ = nullptr;
    bodyFont_ = nullptr;
    backgroundBrush_ = nullptr;
    surfaceBrush_ = nullptr;
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void FirstRunWindow::Show() noexcept
{
    if (windowHandle_ == nullptr)
    {
        return;
    }
    try
    {
        UpdatePage();
        ShowWindow(windowHandle_, SW_SHOWNORMAL);
        SetForegroundWindow(windowHandle_);
    }
    catch (...)
    {
        DesktopPresentationDebugLog::Write(
            L"First Run Window could not refresh its current page.");
    }
}

void FirstRunWindow::Hide() noexcept
{
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, SW_HIDE);
    }
}

bool FirstRunWindow::IsVisible() const noexcept
{
    return windowHandle_ != nullptr && IsWindowVisible(windowHandle_);
}

bool FirstRunWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible()
        || (message.hwnd != windowHandle_
            && !IsChild(windowHandle_, message.hwnd)))
    {
        return false;
    }
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        Cancel();
        return true;
    }
    if (message.message != WM_KEYDOWN && message.message != WM_SYSKEYDOWN)
    {
        return false;
    }
    MSG dialogMessage = message;
    return IsDialogMessageW(windowHandle_, &dialogMessage) != FALSE;
}

void FirstRunWindow::SetAiValidationCallback(
    AiValidationCallback callback) noexcept
{
    aiValidationCallback_ = std::move(callback);
}

void FirstRunWindow::SetCompleteCallback(CompleteCallback callback) noexcept
{
    completeCallback_ = std::move(callback);
}

void FirstRunWindow::SetCancelCallback(CancelCallback callback) noexcept
{
    cancelCallback_ = std::move(callback);
}

LRESULT CALLBACK FirstRunWindow::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    FirstRunWindow* window = reinterpret_cast<FirstRunWindow*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<FirstRunWindow*>(create->lpCreateParams);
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
        DesktopPresentationDebugLog::Write(L"First Run Window callback failed.");
        result = message == WM_CREATE ? -1 : 0;
    }
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
        window->windowHandle_ = nullptr;
    }
    return result;
}

LRESULT FirstRunWindow::HandleMessage(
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
            ThrowLastError("CreateSolidBrush for First Run failed");
        }
        CreateControls();
        RecreateFonts(layoutDpi_);
        UpdateControlsFromDraft();
        UpdatePage();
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
            windowHandle_, nullptr,
            rectangle->left, rectangle->top,
            rectangle->right - rectangle->left,
            rectangle->bottom - rectangle->top,
            SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }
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
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORBTN:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RuntimeUiTheme::Text);
        return reinterpret_cast<LRESULT>(surfaceBrush_);
    }
    case WM_COMMAND:
    {
        if (HIWORD(wParam) != BN_CLICKED)
        {
            break;
        }
        const int id = LOWORD(wParam);
        if (id == BackButtonId)
        {
            HandleBack();
            return 0;
        }
        if (id == NextButtonId)
        {
            HandleNext();
            return 0;
        }
        if (id == CancelButtonId)
        {
            Cancel();
            return 0;
        }
        if (id == LocalAiRadioId || id == ByokAiRadioId)
        {
            UpdateDraftFromControls();
            UpdatePage();
            return 0;
        }
        if ((id >= VoiceOffRadioId && id <= VoiceDefaultRadioId)
            || (id >= DisplayFloatingRadioId
                && id <= DisplayDesktopRadioId)
            || (id >= ProactiveQuietRadioId
                && id <= ProactiveActiveRadioId)
            || id == StartupCheckBoxId)
        {
            UpdateDraftFromControls();
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        Cancel();
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void FirstRunWindow::CreateControls()
{
    title_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"", SS_LEFT);
    body_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"", SS_LEFT);

    aiRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"使用本机 AI",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, LocalAiRadioId);
    aiRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"使用自己的 API",
        BS_AUTORADIOBUTTON | WS_TABSTOP, ByokAiRadioId);
    apiKeyLabel_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"DeepSeek API Key", SS_LEFT);
    apiKeyEdit_ = CreateControl(
        instance_, windowHandle_, L"EDIT", L"",
        ES_LEFT | ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP,
        ApiKeyEditId,
        WS_EX_CLIENTEDGE);
    SendMessageW(apiKeyEdit_, EM_SETLIMITTEXT, 2048, 0);

    voiceRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"暂时不用声音",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP, VoiceOffRadioId);
    voiceRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"使用小棉默认声音",
        BS_AUTORADIOBUTTON | WS_TABSTOP, VoiceDefaultRadioId);

    displayRadioButtons_[0] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"Floating / 浮窗",
        BS_AUTORADIOBUTTON | WS_GROUP | WS_TABSTOP,
        DisplayFloatingRadioId);
    displayRadioButtons_[1] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"Desktop / 桌面",
        BS_AUTORADIOBUTTON | WS_TABSTOP, DisplayDesktopRadioId);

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

    startupCheckBox_ = CreateControl(
        instance_, windowHandle_, L"BUTTON",
        L"登录 Windows 时自动启动 AI Friends",
        BS_AUTOCHECKBOX | WS_GROUP | WS_TABSTOP,
        StartupCheckBoxId);
    summary_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"", SS_LEFT);

    backButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"返回",
        BS_PUSHBUTTON | WS_TABSTOP, BackButtonId);
    nextButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"下一步",
        BS_DEFPUSHBUTTON | WS_TABSTOP, NextButtonId);
    cancelButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"取消",
        BS_PUSHBUTTON | WS_TABSTOP, CancelButtonId);
}

void FirstRunWindow::LayoutControls(int width, int) noexcept
{
    if (title_ == nullptr)
    {
        return;
    }
    const unsigned int dpi = layoutDpi_;
    const int margin = Dip(MarginDip, dpi);
    const int contentWidth = std::max(1, width - margin * 2);
    cardRectangle_ = RECT{
        margin,
        Dip(24, dpi),
        width - margin,
        Dip(424, dpi)};
    const int left = margin + Dip(28, dpi);
    const int innerWidth = contentWidth - Dip(56, dpi);

    MoveWindow(title_, left, Dip(52, dpi), innerWidth, Dip(44, dpi), TRUE);
    MoveWindow(body_, left, Dip(108, dpi), innerWidth, Dip(100, dpi), TRUE);
    MoveWindow(
        aiRadioButtons_[0], left, Dip(220, dpi), Dip(220, dpi), Dip(30, dpi), TRUE);
    MoveWindow(
        aiRadioButtons_[1], left + Dip(240, dpi), Dip(220, dpi),
        Dip(230, dpi), Dip(30, dpi), TRUE);
    MoveWindow(apiKeyLabel_, left, Dip(274, dpi), innerWidth, Dip(24, dpi), TRUE);
    MoveWindow(apiKeyEdit_, left, Dip(304, dpi), innerWidth, Dip(34, dpi), TRUE);

    MoveWindow(
        voiceRadioButtons_[0], left, Dip(230, dpi), Dip(220, dpi), Dip(32, dpi), TRUE);
    MoveWindow(
        voiceRadioButtons_[1], left, Dip(282, dpi), Dip(260, dpi), Dip(32, dpi), TRUE);
    MoveWindow(
        displayRadioButtons_[0], left, Dip(230, dpi), Dip(220, dpi), Dip(32, dpi), TRUE);
    MoveWindow(
        displayRadioButtons_[1], left, Dip(282, dpi), Dip(220, dpi), Dip(32, dpi), TRUE);
    for (std::size_t index = 0; index < proactiveRadioButtons_.size(); ++index)
    {
        MoveWindow(
            proactiveRadioButtons_[index],
            left + static_cast<int>(index) * Dip(155, dpi),
            Dip(246, dpi),
            Dip(140, dpi),
            Dip(32, dpi),
            TRUE);
    }
    MoveWindow(
        startupCheckBox_, left, Dip(246, dpi), innerWidth, Dip(34, dpi), TRUE);
    MoveWindow(summary_, left, Dip(208, dpi), innerWidth, Dip(170, dpi), TRUE);

    MoveWindow(
        cancelButton_, margin, Dip(452, dpi), Dip(110, dpi), Dip(42, dpi), TRUE);
    MoveWindow(
        backButton_, width - margin - Dip(238, dpi), Dip(452, dpi),
        Dip(104, dpi), Dip(42, dpi), TRUE);
    MoveWindow(
        nextButton_, width - margin - Dip(122, dpi), Dip(452, dpi),
        Dip(122, dpi), Dip(42, dpi), TRUE);
}

void FirstRunWindow::Paint(HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(windowHandle_, &client);
    RuntimeUiTheme::Fill(deviceContext, client, RuntimeUiTheme::Background);
    RuntimeUiTheme::DrawCard(deviceContext, cardRectangle_, layoutDpi_);
}

void FirstRunWindow::RecreateFonts(unsigned int dpi) noexcept
{
    if (controlFont_ != nullptr) DeleteObject(controlFont_);
    if (titleFont_ != nullptr) DeleteObject(titleFont_);
    if (bodyFont_ != nullptr) DeleteObject(bodyFont_);
    controlFont_ = RuntimeUiTheme::CreateUiFont(dpi, 15, FW_NORMAL);
    titleFont_ = RuntimeUiTheme::CreateUiFont(dpi, 27, FW_SEMIBOLD);
    bodyFont_ = RuntimeUiTheme::CreateUiFont(dpi, 15, FW_NORMAL);
    EnumChildWindows(
        windowHandle_, SetChildFont, reinterpret_cast<LPARAM>(controlFont_));
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(titleFont_), TRUE);
    SendMessageW(body_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
    SendMessageW(summary_, WM_SETFONT, reinterpret_cast<WPARAM>(bodyFont_), TRUE);
}

void FirstRunWindow::PositionInitialWindow()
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
        ThrowLastError("AdjustWindowRectExForDpi for First Run failed");
    }
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(
            MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY),
            &monitor))
    {
        ThrowLastError("GetMonitorInfoW for First Run failed");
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

void FirstRunWindow::UpdatePage()
{
    SetControlsVisible(aiRadioButtons_, false);
    ShowWindow(apiKeyLabel_, SW_HIDE);
    ShowWindow(apiKeyEdit_, SW_HIDE);
    SetControlsVisible(voiceRadioButtons_, false);
    SetControlsVisible(displayRadioButtons_, false);
    SetControlsVisible(proactiveRadioButtons_, false);
    ShowWindow(startupCheckBox_, SW_HIDE);
    ShowWindow(summary_, SW_HIDE);

    const FirstRunPage page = flow_.GetPage();
    const wchar_t* title = L"";
    const wchar_t* body = L"";
    const wchar_t* nextText = L"下一步";
    switch (page)
    {
    case FirstRunPage::Welcome:
        title = L"你好，我是小棉";
        body = L"小棉会生活在 Windows 桌面上，可以聊天、记住互动，并在合适的时候主动陪伴。";
        nextText = L"开始设置";
        break;
    case FirstRunPage::Ai:
        title = L"选择 AI";
        body = L"本机 AI 通过 Ollama 运行；也可以使用你自己的 DeepSeek API。这里不会显示技术参数。";
        SetControlsVisible(aiRadioButtons_, true);
        if (flow_.GetDraft().settings.aiMode == ConsumerAiMode::Byok)
        {
            body = L"使用 DeepSeek 时，对话及生成回复所需的必要上下文会发送给在线模型。API Key 保存在 Windows Credential Manager。";
            ShowWindow(apiKeyLabel_, SW_SHOW);
            ShowWindow(apiKeyEdit_, SW_SHOW);
        }
        break;
    case FirstRunPage::Voice:
        title = L"声音";
        body = L"可以暂时关闭声音，或使用小棉的默认声音。高级语音参数以后仍可在高级设置中调整。";
        SetControlsVisible(voiceRadioButtons_, true);
        break;
    case FirstRunPage::Display:
        title = L"显示方式";
        body = L"浮窗会停留在普通桌面窗口层；桌面模式会让小棉生活在桌面背景中。";
        SetControlsVisible(displayRadioButtons_, true);
        break;
    case FirstRunPage::Proactive:
        title = L"主动陪伴";
        body = L"选择小棉主动发起互动的频率。安静更克制，普通适合大多数人，主动会更常出现。";
        SetControlsVisible(proactiveRadioButtons_, true);
        break;
    case FirstRunPage::Privacy:
        title = L"隐私说明";
        body =
            L"对话和 Memory 主要保存在本地。使用本机 AI 时，AI 推理可以留在本机；使用自己的 API 时，对话所需内容会发送给 DeepSeek。\r\n\r\nAPI Key 保存在 Windows Credential Manager。默认诊断不记录 API Key，也不上传完整对话正文。";
        nextText = L"我了解并继续";
        break;
    case FirstRunPage::Startup:
        title = L"开机启动";
        body = L"建议登录 Windows 时自动启动，让小棉随时都在。你也可以关闭此选项。";
        ShowWindow(startupCheckBox_, SW_SHOW);
        break;
    case FirstRunPage::Complete:
        title = L"准备好了";
        body = L"确认下面的选择，然后进入 AI Friends。";
        SetWindowTextW(summary_, BuildSummary().c_str());
        ShowWindow(summary_, SW_SHOW);
        nextText = L"完成设置";
        break;
    }

    SetWindowTextW(title_, title);
    SetWindowTextW(body_, body);
    SetWindowTextW(nextButton_, nextText);
    EnableWindow(backButton_, page != FirstRunPage::Welcome);
    UpdateControlsFromDraft();
}

void FirstRunWindow::UpdateDraftFromControls()
{
    FirstRunDraft& draft = flow_.GetDraft();
    draft.settings.aiMode = IsChecked(aiRadioButtons_[1])
        ? ConsumerAiMode::Byok
        : ConsumerAiMode::Local;
    if (draft.settings.aiMode == ConsumerAiMode::Byok)
    {
        std::wstring value = ReadControlText(apiKeyEdit_);
        SecureClear(stagedApiKey_);
        stagedApiKey_ = std::move(value);
    }
    draft.settings.voiceMode = IsChecked(voiceRadioButtons_[0])
        ? ConsumerVoiceMode::Off
        : ConsumerVoiceMode::Default;
    draft.settings.displayMode = IsChecked(displayRadioButtons_[1])
        ? ConsumerDisplayMode::Desktop
        : ConsumerDisplayMode::Floating;
    if (IsChecked(proactiveRadioButtons_[0]))
        draft.settings.proactiveLevel = ConsumerProactiveLevel::Quiet;
    else if (IsChecked(proactiveRadioButtons_[2]))
        draft.settings.proactiveLevel = ConsumerProactiveLevel::Active;
    else
        draft.settings.proactiveLevel = ConsumerProactiveLevel::Normal;
    draft.settings.startupMode = IsChecked(startupCheckBox_)
        ? ConsumerStartupMode::Enabled
        : ConsumerStartupMode::Disabled;
}

void FirstRunWindow::UpdateControlsFromDraft() noexcept
{
    const ConsumerSettings& settings = flow_.GetDraft().settings;
    SelectRadioButton(
        aiRadioButtons_, settings.aiMode == ConsumerAiMode::Byok ? 1U : 0U);
    SelectRadioButton(
        voiceRadioButtons_, settings.voiceMode == ConsumerVoiceMode::Off ? 0U : 1U);
    SelectRadioButton(
        displayRadioButtons_,
        settings.displayMode == ConsumerDisplayMode::Desktop ? 1U : 0U);
    std::size_t proactiveIndex = 1;
    if (settings.proactiveLevel == ConsumerProactiveLevel::Quiet)
        proactiveIndex = 0;
    else if (settings.proactiveLevel == ConsumerProactiveLevel::Active)
        proactiveIndex = 2;
    SelectRadioButton(proactiveRadioButtons_, proactiveIndex);
    SendMessageW(
        startupCheckBox_,
        BM_SETCHECK,
        settings.startupMode == ConsumerStartupMode::Enabled
            ? BST_CHECKED
            : BST_UNCHECKED,
        0);
    if (apiKeyEdit_ != nullptr
        && GetWindowTextLengthW(apiKeyEdit_) == 0
        && !stagedApiKey_.empty())
    {
        SetWindowTextW(apiKeyEdit_, stagedApiKey_.c_str());
    }
}

void FirstRunWindow::HandleNext()
{
    UpdateDraftFromControls();
    FirstRunDraft& draft = flow_.GetDraft();
    if (flow_.GetPage() == FirstRunPage::Ai && aiValidationCallback_)
    {
        const std::optional<std::wstring> validationError =
            aiValidationCallback_(draft.settings.aiMode, stagedApiKey_);
        if (validationError.has_value())
        {
            MessageBoxW(
                windowHandle_,
                validationError->c_str(),
                L"无法继续",
                MB_OK | MB_ICONWARNING);
            return;
        }
    }
    if (flow_.GetPage() == FirstRunPage::Privacy)
    {
        draft.privacyAccepted = true;
    }
    if (flow_.GetPage() != FirstRunPage::Complete)
    {
        static_cast<void>(flow_.MoveNext());
        UpdatePage();
        return;
    }
    if (!draft.privacyAccepted || !completeCallback_)
    {
        return;
    }

    const FirstRunCompletionResult result =
        completeCallback_(draft, stagedApiKey_);
    if (result == FirstRunCompletionResult::Success)
    {
        ClearApiKey();
        Hide();
        return;
    }

    const wchar_t* message = L"设置无法保存。请检查程序目录权限后重试。";
    switch (result)
    {
    case FirstRunCompletionResult::CredentialSaveFailed:
        message = L"API Key 无法安全保存到 Windows Credential Manager，请重试。";
        break;
    case FirstRunCompletionResult::StartupUpdateFailed:
        message = L"无法更新 Windows 开机启动项。请检查当前用户权限后重试，或返回关闭开机启动。";
        break;
    case FirstRunCompletionResult::DisplayUpdateFailed:
        message = L"无法切换到所选显示模式。请返回修改后重试。";
        break;
    case FirstRunCompletionResult::ConfigSaveFailed:
    case FirstRunCompletionResult::Success:
        break;
    }
    MessageBoxW(
        windowHandle_, message, L"无法完成设置", MB_OK | MB_ICONERROR);
}

void FirstRunWindow::HandleBack()
{
    UpdateDraftFromControls();
    if (flow_.MoveBack())
    {
        UpdatePage();
    }
}

void FirstRunWindow::Cancel() noexcept
{
    ClearApiKey();
    Hide();
    if (cancelCallback_)
    {
        cancelCallback_();
    }
}

void FirstRunWindow::ClearApiKey() noexcept
{
    SecureClear(stagedApiKey_);
    if (apiKeyEdit_ != nullptr && IsWindow(apiKeyEdit_))
    {
        SetWindowTextW(apiKeyEdit_, L"");
    }
}

std::wstring FirstRunWindow::BuildSummary() const
{
    const ConsumerSettings& settings = flow_.GetDraft().settings;
    std::wstring summary = L"AI：";
    summary += settings.aiMode == ConsumerAiMode::Byok
        ? L"自己的 DeepSeek API"
        : L"本机 Ollama";
    summary += L"\r\n声音：";
    summary += VoiceName(settings.voiceMode);
    summary += L"\r\n显示：";
    summary += DisplayName(settings.displayMode);
    summary += L"\r\n主动陪伴：";
    summary += ProactiveName(settings.proactiveLevel);
    summary += L"\r\n开机启动：";
    summary += settings.startupMode == ConsumerStartupMode::Enabled
        ? L"开启"
        : L"关闭";
    return summary;
}
