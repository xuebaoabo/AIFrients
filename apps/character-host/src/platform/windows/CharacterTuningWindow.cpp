#include "platform/windows/CharacterTuningWindow.h"

#include "platform/windows/CharacterTuningPage.h"
#include "platform/windows/DialogueTuningPage.h"
#include "platform/windows/RuntimeUiTheme.h"
#include "platform/windows/TtsTuningPage.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cwchar>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsRuntimeTuningWindow";
constexpr wchar_t WindowTitle[] = L"AIFriends 运行时调试面板 V4";
constexpr int DialogueNavigationButtonId = 100;
constexpr int CharacterNavigationButtonId = 107;
constexpr int VoiceNavigationButtonId = 108;
constexpr int SaveButtonId = 601;
constexpr int ReloadButtonId = 602;
constexpr int ResetButtonId = 603;
constexpr int ReferenceClientWidthDip = 1432;
constexpr int ReferenceClientHeightDip = 1047;
constexpr int MinimumLayoutScalePercent = 70;
constexpr int MarginDip = 12;
constexpr int NavigationWidthDip = 207;
constexpr int DialoguePage = 0;
constexpr int CharacterPage = 1;
constexpr int VoicePage = 2;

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
    int id)
{
    HWND control = CreateWindowExW(
        0, className, text, WS_CHILD | WS_VISIBLE | style,
        0, 0, 1, 1, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        instance, nullptr);
    if (control == nullptr)
    {
        ThrowLastError("CreateWindowExW for Runtime Tuning shell control failed");
    }
    assert(GetParent(control) == parent);
    return control;
}

BOOL CALLBACK SetChildFont(HWND child, LPARAM font) noexcept
{
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}
}

CharacterTuningWindow::CharacterTuningWindow()
    : dialoguePage_(std::make_unique<DialogueTuningPage>()),
      characterPage_(std::make_unique<CharacterTuningPage>()),
      ttsPage_(std::make_unique<TtsTuningPage>())
{
}

CharacterTuningWindow::~CharacterTuningWindow()
{
    Destroy();
}

void CharacterTuningWindow::Create(
    HINSTANCE instance,
    const std::filesystem::path& installRoot,
    const AIFriendsRuntimeConfig& config)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("Runtime Tuning Window already owns an HWND.");
    }
    instance_ = instance;
    installRoot_ = installRoot.lexically_normal();
    config_ = config;
    config_.Validate();

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &CharacterTuningWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for Runtime Tuning Window failed");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        WindowClassName,
        WindowTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME
            | WS_CLIPCHILDREN,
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
            "CreateWindowExW for Runtime Tuning Window failed");
    }
    PositionInitialWindow();
}

void CharacterTuningWindow::Destroy() noexcept
{
    saveCallback_ = {};
    reloadCallback_ = {};
    resetCallback_ = {};
    if (dialoguePage_ != nullptr)
    {
        dialoguePage_->SetDialogueChangedCallback({});
        dialoguePage_->SetProactiveChangedCallback({});
        dialoguePage_->SetReminderChangedCallback({});
        dialoguePage_->SetRefreshOllamaCallback({});
        dialoguePage_->Destroy();
    }
    if (characterPage_ != nullptr)
    {
        characterPage_->SetPlacementChangedCallback({});
        characterPage_->SetDesktopChangedCallback({});
        characterPage_->SetMotionChangedCallback({});
        characterPage_->SetLifeChangedCallback({});
        characterPage_->SetRoamChangedCallback({});
        characterPage_->SetPreviewCallback({});
        characterPage_->SetResumeRuntimeCallback({});
        characterPage_->Destroy();
    }
    if (ttsPage_ != nullptr)
    {
        ttsPage_->SetVoiceChangedCallback({});
        ttsPage_->SetRefreshTtsCallback({});
        ttsPage_->SetApplyVoiceModelCallback({});
        ttsPage_->SetPreviewVoiceCallback({});
        ttsPage_->Destroy();
    }
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    navigationButtons_.fill(nullptr);
    pageTitle_ = nullptr;
    pageInfo_ = nullptr;
    pageSubtitle_ = nullptr;
    saveButton_ = nullptr;
    reloadButton_ = nullptr;
    resetButton_ = nullptr;
    if (controlFont_ != nullptr) DeleteObject(controlFont_);
    if (buttonFont_ != nullptr) DeleteObject(buttonFont_);
    if (pageTitleFont_ != nullptr) DeleteObject(pageTitleFont_);
    if (iconFont_ != nullptr) DeleteObject(iconFont_);
    if (backgroundBrush_ != nullptr) DeleteObject(backgroundBrush_);
    if (surfaceBrush_ != nullptr) DeleteObject(surfaceBrush_);
    controlFont_ = nullptr;
    buttonFont_ = nullptr;
    pageTitleFont_ = nullptr;
    iconFont_ = nullptr;
    backgroundBrush_ = nullptr;
    surfaceBrush_ = nullptr;
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
    installRoot_.clear();
}

void CharacterTuningWindow::Toggle() noexcept
{
    IsVisible() ? Hide() : Show();
}

void CharacterTuningWindow::Show() noexcept
{
    if (windowHandle_ != nullptr)
    {
        dialoguePage_->PrepareForShow();
        characterPage_->PrepareForShow();
        ShowWindow(windowHandle_, SW_SHOWNORMAL);
        AssertPageVisibility();
        SetForegroundWindow(windowHandle_);
    }
}

void CharacterTuningWindow::Hide() noexcept
{
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, SW_HIDE);
    }
}

void CharacterTuningWindow::SetConfig(
    const AIFriendsRuntimeConfig& config) noexcept
{
    config_ = config;
    config_.Validate();
    RefreshPagesFromConfig();
}

void CharacterTuningWindow::SetOllamaModels(
    const std::vector<std::wstring>& models,
    std::wstring_view error) noexcept
{
    dialoguePage_->SetOllamaModels(models, error);
}

void CharacterTuningWindow::SetTtsModels(
    const std::vector<SupportedTtsModel>& models,
    std::wstring_view error) noexcept
{
    ttsPage_->SetModels(models, error);
}

void CharacterTuningWindow::SetTtsRuntimeStatus(
    TtsRuntimeStatus status,
    const std::filesystem::path& effectiveModel,
    std::wstring_view diagnostic) noexcept
{
    ttsPage_->SetRuntimeStatus(status, effectiveModel, diagnostic);
}

void CharacterTuningWindow::SetTtsValidationError(
    std::wstring_view diagnostic) noexcept
{
    ttsPage_->SetValidationError(diagnostic);
}

void CharacterTuningWindow::SetPlaybackCapabilities(
    PcmPlayer::Capabilities capabilities) noexcept
{
    ttsPage_->SetPlaybackCapabilities(capabilities);
}

void CharacterTuningWindow::SetPlacementChangedCallback(
    PlacementChangedCallback callback) noexcept
{
    characterPage_->SetPlacementChangedCallback(std::move(callback));
}

void CharacterTuningWindow::SetDesktopChangedCallback(
    DesktopChangedCallback callback) noexcept
{
    characterPage_->SetDesktopChangedCallback(std::move(callback));
}

void CharacterTuningWindow::SetMotionChangedCallback(
    MotionChangedCallback callback) noexcept
{
    characterPage_->SetMotionChangedCallback(std::move(callback));
}

void CharacterTuningWindow::SetLifeChangedCallback(
    LifeChangedCallback callback) noexcept
{
    characterPage_->SetLifeChangedCallback(std::move(callback));
}

void CharacterTuningWindow::SetRoamChangedCallback(
    RoamChangedCallback callback) noexcept
{
    characterPage_->SetRoamChangedCallback(std::move(callback));
}

void CharacterTuningWindow::SetPreviewCallback(
    PreviewCallback callback) noexcept
{
    characterPage_->SetPreviewCallback(std::move(callback));
}

void CharacterTuningWindow::SetDialogueChangedCallback(
    DialogueChangedCallback callback) noexcept
{
    dialoguePage_->SetDialogueChangedCallback(std::move(callback));
}

void CharacterTuningWindow::SetProactiveChangedCallback(
    ProactiveChangedCallback callback) noexcept
{
    dialoguePage_->SetProactiveChangedCallback(std::move(callback));
}

void CharacterTuningWindow::SetReminderChangedCallback(
    ReminderChangedCallback callback) noexcept
{
    dialoguePage_->SetReminderChangedCallback(std::move(callback));
}

void CharacterTuningWindow::SetVoiceChangedCallback(
    VoiceChangedCallback callback) noexcept
{
    ttsPage_->SetVoiceChangedCallback(std::move(callback));
}

void CharacterTuningWindow::SetRefreshOllamaCallback(
    ActionCallback callback) noexcept
{
    dialoguePage_->SetRefreshOllamaCallback(std::move(callback));
}

void CharacterTuningWindow::SetRefreshTtsCallback(
    ActionCallback callback) noexcept
{
    ttsPage_->SetRefreshTtsCallback(std::move(callback));
}

void CharacterTuningWindow::SetApplyVoiceModelCallback(
    ActionCallback callback) noexcept
{
    ttsPage_->SetApplyVoiceModelCallback(std::move(callback));
}

void CharacterTuningWindow::SetPreviewVoiceCallback(
    ActionCallback callback) noexcept
{
    ttsPage_->SetPreviewVoiceCallback(std::move(callback));
}

void CharacterTuningWindow::SetResumeRuntimeCallback(
    ActionCallback callback) noexcept
{
    characterPage_->SetResumeRuntimeCallback(std::move(callback));
}

void CharacterTuningWindow::SetSaveCallback(SaveCallback callback) noexcept
{
    saveCallback_ = std::move(callback);
}

void CharacterTuningWindow::SetReloadCallback(ActionCallback callback) noexcept
{
    reloadCallback_ = std::move(callback);
}

void CharacterTuningWindow::SetResetCallback(ActionCallback callback) noexcept
{
    resetCallback_ = std::move(callback);
}

bool CharacterTuningWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (windowHandle_ == nullptr || message.message != WM_KEYDOWN
        || (message.hwnd != windowHandle_ && !IsChild(windowHandle_, message.hwnd)))
    {
        return false;
    }
    if (message.wParam == VK_ESCAPE)
    {
        Hide();
        return true;
    }
    return false;
}

bool CharacterTuningWindow::IsVisible() const noexcept
{
    return windowHandle_ != nullptr && IsWindowVisible(windowHandle_);
}

LRESULT CALLBACK CharacterTuningWindow::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    CharacterTuningWindow* window = reinterpret_cast<CharacterTuningWindow*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<CharacterTuningWindow*>(create->lpCreateParams);
        window->windowHandle_ = windowHandle;
        SetWindowLongPtrW(
            windowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (window == nullptr)
    {
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    }
    const LRESULT result = window->HandleMessage(message, wParam, lParam);
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
        window->windowHandle_ = nullptr;
    }
    return result;
}

LRESULT CharacterTuningWindow::HandleMessage(
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        try
        {
            layoutDpi_ = GetDpiForWindow(windowHandle_);
            RuntimeUiTheme::SetLayoutDpi(windowHandle_, layoutDpi_);
            CreateShellControls();
            dialoguePage_->Create(instance_, windowHandle_, config_);
            characterPage_->Create(instance_, windowHandle_, config_);
            ttsPage_->Create(
                instance_,
                windowHandle_,
                installRoot_,
                config_);
            assert(GetParent(dialoguePage_->Hwnd()) == windowHandle_);
            assert(GetParent(characterPage_->Hwnd()) == windowHandle_);
            assert(GetParent(ttsPage_->Hwnd()) == windowHandle_);
            assert((GetWindowLongPtrW(
                dialoguePage_->Hwnd(), GWL_STYLE) & WS_VISIBLE) == 0);
            assert((GetWindowLongPtrW(
                characterPage_->Hwnd(), GWL_STYLE) & WS_VISIBLE) == 0);
            assert((GetWindowLongPtrW(
                ttsPage_->Hwnd(), GWL_STYLE) & WS_VISIBLE) == 0);
            RecreateFonts(layoutDpi_);
            RefreshPagesFromConfig();
            SetActivePage(DialoguePage);
            return 0;
        }
        catch (...)
        {
            return -1;
        }
    case WM_SIZE:
        LayoutShell(
            static_cast<int>(LOWORD(lParam)),
            static_cast<int>(HIWORD(lParam)));
        InvalidateRect(windowHandle_, nullptr, TRUE);
        return 0;
    case WM_GETMINMAXINFO:
    {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
        const unsigned int dpi = GetDpiForWindow(windowHandle_);
        RECT minimumRectangle{
            0,
            0,
            MulDiv(
                ReferenceClientWidthDip * MinimumLayoutScalePercent,
                static_cast<int>(dpi),
                USER_DEFAULT_SCREEN_DPI * 100),
            MulDiv(
                ReferenceClientHeightDip * MinimumLayoutScalePercent,
                static_cast<int>(dpi),
                USER_DEFAULT_SCREEN_DPI * 100)};
        const DWORD style = static_cast<DWORD>(
            GetWindowLongPtrW(windowHandle_, GWL_STYLE));
        const DWORD exStyle = static_cast<DWORD>(
            GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
        if (AdjustWindowRectExForDpi(
                &minimumRectangle, style, FALSE, exStyle, dpi))
        {
            limits->ptMinTrackSize.x =
                minimumRectangle.right - minimumRectangle.left;
            limits->ptMinTrackSize.y =
                minimumRectangle.bottom - minimumRectangle.top;
        }
        return 0;
    }
    case WM_SIZING:
        ConstrainSizingRect(
            wParam, *reinterpret_cast<RECT*>(lParam));
        return TRUE;
    case WM_DPICHANGED:
    {
        const auto* rectangle = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(
            windowHandle_, nullptr,
            rectangle->left,
            rectangle->top,
            rectangle->right - rectangle->left,
            rectangle->bottom - rectangle->top,
            SWP_NOACTIVATE | SWP_NOZORDER);
        RECT client{};
        GetClientRect(windowHandle_, &client);
        LayoutShell(client.right, client.bottom);
        InvalidateRect(windowHandle_, nullptr, TRUE);
        return 0;
    }
    case WM_DISPLAYCHANGE:
        characterPage_->PrepareForShow();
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
        PaintWindow(deviceContext);
        EndPaint(windowHandle_, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, OPAQUE);
        SetBkColor(deviceContext, RuntimeUiTheme::Background);
        SetTextColor(
            deviceContext,
            reinterpret_cast<HWND>(lParam) == pageSubtitle_
                    || reinterpret_cast<HWND>(lParam) == pageInfo_
                ? RuntimeUiTheme::MutedText
                : RuntimeUiTheme::Text);
        return reinterpret_cast<LRESULT>(backgroundBrush_);
    }
    case WM_CTLCOLORBTN:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetBkColor(deviceContext, RuntimeUiTheme::Surface);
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
        if (id == DialogueNavigationButtonId)
        {
            SetActivePage(DialoguePage);
        }
        else if (id == CharacterNavigationButtonId)
        {
            SetActivePage(CharacterPage);
        }
        else if (id == VoiceNavigationButtonId)
        {
            SetActivePage(VoicePage);
        }
        else if (id == SaveButtonId && saveCallback_)
        {
            if (SyncPagesToConfig() && !saveCallback_())
            {
                MessageBoxW(
                    windowHandle_,
                    L"设置保存失败。原有配置未被覆盖，请检查程序目录权限后重试。",
                    L"保存失败",
                    MB_OK | MB_ICONERROR);
            }
        }
        else if (id == ReloadButtonId && reloadCallback_)
        {
            reloadCallback_();
            RefreshPagesFromConfig();
        }
        else if (id == ResetButtonId && resetCallback_)
        {
            resetCallback_();
            RefreshPagesFromConfig();
        }
        else
        {
            break;
        }
        return 0;
    }
    case WM_CLOSE:
        Hide();
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void CharacterTuningWindow::CreateShellControls()
{
    navigationButtons_[DialoguePage] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"对话 AI",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, DialogueNavigationButtonId);
    navigationButtons_[CharacterPage] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"角色",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, CharacterNavigationButtonId);
    navigationButtons_[VoicePage] = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"语音 / TTS",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, VoiceNavigationButtonId);
    pageTitle_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"对话 AI", SS_LEFT, 0);
    pageInfo_ = CreateControl(
        instance_, windowHandle_, L"STATIC", L"ⓘ", SS_CENTER, 0);
    pageSubtitle_ = CreateControl(
        instance_, windowHandle_, L"STATIC",
        L"配置对话模型、密钥与行为策略，实时调试与优化对话体验。",
        SS_LEFT, 0);
    saveButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"保存",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, SaveButtonId);
    reloadButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"重新加载",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ReloadButtonId);
    resetButton_ = CreateControl(
        instance_, windowHandle_, L"BUTTON", L"恢复默认",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ResetButtonId);
    for (HWND navigationButton : navigationButtons_)
        RuntimeUiTheme::StyleOwnerDrawButton(navigationButton);
    const std::array<HWND, 3> footerButtons{
        saveButton_, reloadButton_, resetButton_};
    for (HWND footerButton : footerButtons)
        RuntimeUiTheme::StyleOwnerDrawButton(footerButton);
    backgroundBrush_ = CreateSolidBrush(RuntimeUiTheme::Background);
    surfaceBrush_ = CreateSolidBrush(RuntimeUiTheme::Surface);
}

void CharacterTuningWindow::LayoutShell(int width, int height) noexcept
{
    if (pageTitle_ == nullptr)
    {
        return;
    }
    const unsigned int windowDpi = GetDpiForWindow(windowHandle_);
    const int referenceWidth = Dip(ReferenceClientWidthDip, windowDpi);
    const int referenceHeight = Dip(ReferenceClientHeightDip, windowDpi);
    const double widthScale = referenceWidth > 0
        ? static_cast<double>(width) / static_cast<double>(referenceWidth)
        : 1.0;
    const double heightScale = referenceHeight > 0
        ? static_cast<double>(height) / static_cast<double>(referenceHeight)
        : 1.0;
    const double layoutScale = std::max(
        0.01, std::min(widthScale, heightScale));
    const unsigned int newLayoutDpi = std::max(
        1U,
        static_cast<unsigned int>(std::lround(
            static_cast<double>(windowDpi) * layoutScale)));
    if (newLayoutDpi != layoutDpi_)
    {
        layoutDpi_ = newLayoutDpi;
        RuntimeUiTheme::SetLayoutDpi(windowHandle_, layoutDpi_);
        RecreateFonts(layoutDpi_);
    }
    const unsigned int dpi = layoutDpi_;
    const int layoutWidth = Dip(ReferenceClientWidthDip, dpi);
    const int layoutHeight = Dip(ReferenceClientHeightDip, dpi);
    const int layoutLeft = std::max(0, (width - layoutWidth) / 2);
    const int layoutTop = std::max(0, (height - layoutHeight) / 2);
    layoutRectangle_ = RECT{
        layoutLeft,
        layoutTop,
        layoutLeft + layoutWidth,
        layoutTop + layoutHeight};
    const int contentLeftMargin = Dip(20, dpi);
    const int contentRightMargin = Dip(36, dpi);
    const int navigationWidth = Dip(NavigationWidthDip, dpi);
    const int footerHeight = Dip(82, dpi);
    const int footerButtonHeight = Dip(48, dpi);
    const int footerTop = std::max(
        layoutRectangle_.top + 1,
        layoutRectangle_.bottom - footerHeight);
    const RECT contentArea{
        layoutRectangle_.left + navigationWidth + contentLeftMargin,
        layoutRectangle_.top + Dip(118, dpi),
        layoutRectangle_.right - contentRightMargin,
        footerTop - Dip(12, dpi)};
    const int contentWidth = std::max(
        1, static_cast<int>(contentArea.right - contentArea.left));
    const int contentHeight = std::max(
        1, static_cast<int>(contentArea.bottom - contentArea.top));

    for (std::size_t index = 0; index < navigationButtons_.size(); ++index)
    {
        MoveWindow(
            navigationButtons_[index],
            layoutRectangle_.left,
            layoutRectangle_.top + Dip(82, dpi)
                + static_cast<int>(index) * Dip(58, dpi),
            navigationWidth - Dip(14, dpi),
            Dip(48, dpi),
            TRUE);
    }
    MoveWindow(
        pageTitle_, contentArea.left + Dip(8, dpi),
        layoutRectangle_.top + Dip(22, dpi),
        Dip(112, dpi), Dip(30, dpi), TRUE);
    MoveWindow(
        pageInfo_, contentArea.left + Dip(127, dpi),
        layoutRectangle_.top + Dip(24, dpi),
        Dip(20, dpi), Dip(24, dpi), TRUE);
    MoveWindow(
        pageSubtitle_, contentArea.left + Dip(8, dpi),
        layoutRectangle_.top + Dip(57, dpi),
        contentWidth, Dip(24, dpi), TRUE);

    dialoguePage_->Layout(contentArea.left, contentArea.top, contentWidth, contentHeight);
    characterPage_->Layout(contentArea.left, contentArea.top, contentWidth, contentHeight);
    ttsPage_->Layout(contentArea.left, contentArea.top, contentWidth, contentHeight);

    footerRectangle_ = RECT{
        layoutRectangle_.left + navigationWidth,
        footerTop,
        layoutRectangle_.right,
        layoutRectangle_.bottom};
    const int footerButtonTop =
        footerTop + (footerHeight - footerButtonHeight) / 2;
    const int footerInset = Dip(15, dpi);
    const int footerGap = Dip(30, dpi);
    const int footerInnerWidth = contentWidth - footerInset * 2;
    const int footerButtonWidth = (footerInnerWidth - footerGap * 2) / 3;
    const int footerButtonLeft = contentArea.left + footerInset;
    MoveWindow(
        saveButton_, footerButtonLeft, footerButtonTop,
        footerButtonWidth, footerButtonHeight, TRUE);
    MoveWindow(
        reloadButton_, footerButtonLeft + footerButtonWidth + footerGap,
        footerButtonTop, footerButtonWidth, footerButtonHeight, TRUE);
    MoveWindow(
        resetButton_, footerButtonLeft + (footerButtonWidth + footerGap) * 2,
        footerButtonTop, footerButtonWidth, footerButtonHeight, TRUE);
}

void CharacterTuningWindow::ConstrainSizingRect(
    WPARAM edge,
    RECT& rectangle) const noexcept
{
    if (windowHandle_ == nullptr) return;
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    RECT nonClient{};
    const DWORD style = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
    if (!AdjustWindowRectExForDpi(
            &nonClient, style, FALSE, exStyle, dpi))
    {
        return;
    }
    const int nonClientWidth = nonClient.right - nonClient.left;
    const int nonClientHeight = nonClient.bottom - nonClient.top;
    int clientWidth = std::max(
        1, static_cast<int>(rectangle.right - rectangle.left) - nonClientWidth);
    int clientHeight = std::max(
        1, static_cast<int>(rectangle.bottom - rectangle.top) - nonClientHeight);

    if (edge == WMSZ_LEFT || edge == WMSZ_RIGHT)
    {
        clientHeight = MulDiv(
            clientWidth, ReferenceClientHeightDip, ReferenceClientWidthDip);
    }
    else if (edge == WMSZ_TOP || edge == WMSZ_BOTTOM)
    {
        clientWidth = MulDiv(
            clientHeight, ReferenceClientWidthDip, ReferenceClientHeightDip);
    }
    else
    {
        const double widthScale = static_cast<double>(clientWidth)
            / static_cast<double>(ReferenceClientWidthDip);
        const double heightScale = static_cast<double>(clientHeight)
            / static_cast<double>(ReferenceClientHeightDip);
        const double scale = std::min(widthScale, heightScale);
        clientWidth = static_cast<int>(std::lround(
            ReferenceClientWidthDip * scale));
        clientHeight = static_cast<int>(std::lround(
            ReferenceClientHeightDip * scale));
    }

    const int outerWidth = clientWidth + nonClientWidth;
    const int outerHeight = clientHeight + nonClientHeight;
    if (edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT
        || edge == WMSZ_BOTTOMLEFT)
    {
        rectangle.left = rectangle.right - outerWidth;
    }
    else
    {
        rectangle.right = rectangle.left + outerWidth;
    }
    if (edge == WMSZ_TOP || edge == WMSZ_TOPLEFT
        || edge == WMSZ_TOPRIGHT)
    {
        rectangle.top = rectangle.bottom - outerHeight;
    }
    else
    {
        rectangle.bottom = rectangle.top + outerHeight;
    }
}

void CharacterTuningWindow::RecreateFonts(unsigned int dpi) noexcept
{
    HFONT newControlFont = RuntimeUiTheme::CreateUiFont(dpi, 13, FW_NORMAL);
    HFONT newButtonFont = RuntimeUiTheme::CreateUiFont(dpi, 14, FW_SEMIBOLD);
    HFONT newPageTitleFont = RuntimeUiTheme::CreateUiFont(dpi, 22, FW_SEMIBOLD);
    HFONT newIconFont = RuntimeUiTheme::CreateIconFont(dpi, 18);
    if (newControlFont == nullptr || newButtonFont == nullptr
        || newPageTitleFont == nullptr || newIconFont == nullptr)
    {
        if (newControlFont != nullptr) DeleteObject(newControlFont);
        if (newButtonFont != nullptr) DeleteObject(newButtonFont);
        if (newPageTitleFont != nullptr) DeleteObject(newPageTitleFont);
        if (newIconFont != nullptr) DeleteObject(newIconFont);
        return;
    }
    HFONT oldControlFont = std::exchange(controlFont_, newControlFont);
    HFONT oldButtonFont = std::exchange(buttonFont_, newButtonFont);
    HFONT oldPageTitleFont = std::exchange(pageTitleFont_, newPageTitleFont);
    HFONT oldIconFont = std::exchange(iconFont_, newIconFont);
    EnumChildWindows(
        windowHandle_, SetChildFont, reinterpret_cast<LPARAM>(controlFont_));
    SendMessageW(
        pageTitle_, WM_SETFONT,
        reinterpret_cast<WPARAM>(pageTitleFont_), TRUE);
    for (HWND navigationButton : navigationButtons_)
    {
        SendMessageW(navigationButton, WM_SETFONT,
            reinterpret_cast<WPARAM>(buttonFont_), TRUE);
    }
    const std::array<HWND, 3> footerButtons{
        saveButton_, reloadButton_, resetButton_};
    for (HWND footerButton : footerButtons)
    {
        SendMessageW(footerButton, WM_SETFONT,
            reinterpret_cast<WPARAM>(buttonFont_), TRUE);
    }
    dialoguePage_->SetFonts(controlFont_, pageTitleFont_);
    characterPage_->SetFont(controlFont_);
    ttsPage_->SetFont(controlFont_);
    if (oldControlFont != nullptr) DeleteObject(oldControlFont);
    if (oldButtonFont != nullptr) DeleteObject(oldButtonFont);
    if (oldPageTitleFont != nullptr) DeleteObject(oldPageTitleFont);
    if (oldIconFont != nullptr) DeleteObject(oldIconFont);
}

void CharacterTuningWindow::PaintWindow(HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(windowHandle_, &client);
    const unsigned int dpi = layoutDpi_;
    RuntimeUiTheme::Fill(deviceContext, client, RuntimeUiTheme::Background);
    RECT navigation = layoutRectangle_;
    navigation.right = navigation.left + Dip(NavigationWidthDip, dpi);
    RuntimeUiTheme::Fill(
        deviceContext, navigation, RuntimeUiTheme::NavigationBackground);
    RuntimeUiTheme::DrawVerticalSeparator(
        deviceContext, navigation.right - 1, navigation.top, navigation.bottom);
    RuntimeUiTheme::Fill(deviceContext, footerRectangle_, RuntimeUiTheme::Surface);
    RuntimeUiTheme::DrawSeparator(
        deviceContext,
        footerRectangle_.left,
        footerRectangle_.right,
        footerRectangle_.top);

    if (iconFont_ == nullptr || controlFont_ == nullptr) return;
    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, RuntimeUiTheme::Text);
    HGDIOBJ oldFont = SelectObject(deviceContext, iconFont_);
    RECT chatIcon{
        layoutRectangle_.left + Dip(24, dpi),
        layoutRectangle_.top + Dip(24, dpi),
        layoutRectangle_.left + Dip(64, dpi),
        layoutRectangle_.top + Dip(64, dpi)};
    DrawTextW(deviceContext, L"\xE8BD", -1, &chatIcon,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    const std::array<const wchar_t*, 4> sidebarIcons{
        L"\xE7F4", L"\xE8A5", L"\xE713", L"\xE946"};
    const std::array<const wchar_t*, 4> sidebarLabels{
        L"运行状态", L"日志", L"设置", L"关于"};
    const int firstBottomItemTop =
        layoutRectangle_.bottom - Dip(309, dpi);
    for (std::size_t index = 0; index < sidebarIcons.size(); ++index)
    {
        const int top = firstBottomItemTop
            + static_cast<int>(index) * Dip(59, dpi);
        RECT iconRectangle{
            layoutRectangle_.left + Dip(26, dpi), top,
            layoutRectangle_.left + Dip(60, dpi), top + Dip(42, dpi)};
        SelectObject(deviceContext, iconFont_);
        DrawTextW(deviceContext, sidebarIcons[index], -1, &iconRectangle,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        RECT labelRectangle{layoutRectangle_.left + Dip(68, dpi), top,
            navigation.right - Dip(16, dpi), top + Dip(42, dpi)};
        SelectObject(deviceContext, controlFont_);
        DrawTextW(deviceContext, sidebarLabels[index], -1, &labelRectangle,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    SelectObject(deviceContext, oldFont);
}

void CharacterTuningWindow::DrawOwnerDrawButton(
    const DRAWITEMSTRUCT& item) noexcept
{
    if (item.CtlType != ODT_BUTTON)
    {
        return;
    }
    const unsigned int dpi = layoutDpi_;
    const bool isNavigation = item.CtlID == DialogueNavigationButtonId
        || item.CtlID == CharacterNavigationButtonId
        || item.CtlID == VoiceNavigationButtonId;
    int page = DialoguePage;
    if (item.CtlID == CharacterNavigationButtonId) page = CharacterPage;
    else if (item.CtlID == VoiceNavigationButtonId) page = VoicePage;
    const bool selected = isNavigation && page == activePage_;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    const bool hot = (item.itemState & ODS_HOTLIGHT) != 0
        || RuntimeUiTheme::IsControlHot(item.hwndItem);
    COLORREF background = RuntimeUiTheme::Surface;
    COLORREF foreground = RuntimeUiTheme::Text;
    if (selected)
    {
        background = RuntimeUiTheme::AccentTint;
        foreground = RuntimeUiTheme::Accent;
    }
    else if (item.CtlID == ResetButtonId)
    {
        background = pressed
            ? RuntimeUiTheme::AccentHover
            : RuntimeUiTheme::Accent;
        foreground = RGB(255, 255, 255);
    }
    else if (pressed)
    {
        background = RuntimeUiTheme::AccentTint;
    }
    else if (hot)
    {
        background = RuntimeUiTheme::AccentTint;
        if (isNavigation) foreground = RuntimeUiTheme::Accent;
    }
    const COLORREF border = focused
        ? RuntimeUiTheme::BorderFocused
        : (isNavigation ? background : RuntimeUiTheme::Accent);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HBRUSH brush = CreateSolidBrush(background);
    const HGDIOBJ oldPen = SelectObject(item.hDC, pen);
    const HGDIOBJ oldBrush = SelectObject(item.hDC, brush);
    const int radius = Dip(isNavigation ? 16 : 8, dpi);
    RoundRect(
        item.hDC,
        item.rcItem.left,
        item.rcItem.top,
        item.rcItem.right,
        item.rcItem.bottom,
        radius,
        radius);
    SelectObject(item.hDC, oldBrush);
    SelectObject(item.hDC, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
    if (selected)
    {
        RECT indicator = item.rcItem;
        indicator.right = indicator.left + Dip(4, dpi);
        indicator.top += Dip(10, dpi);
        indicator.bottom -= Dip(10, dpi);
        RuntimeUiTheme::FillRounded(
            item.hDC, indicator, RuntimeUiTheme::Accent, Dip(4, dpi));
    }
    wchar_t text[128]{};
    GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
    RECT textRectangle = item.rcItem;
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, foreground);
    const HGDIOBJ oldFont = SelectObject(item.hDC, buttonFont_);
    if (isNavigation)
    {
        const wchar_t* glyph = item.CtlID == DialogueNavigationButtonId
            ? L"\xE8BD"
            : (item.CtlID == CharacterNavigationButtonId
                ? L"\xE716" : L"\xE767");
        RECT iconRectangle = item.rcItem;
        iconRectangle.left += Dip(24, dpi);
        iconRectangle.right = iconRectangle.left + Dip(24, dpi);
        if (iconFont_ != nullptr)
        {
            SelectObject(item.hDC, iconFont_);
            DrawTextW(item.hDC, glyph, -1, &iconRectangle,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(item.hDC, buttonFont_);
        textRectangle.left += Dip(68, dpi);
        DrawTextW(item.hDC, text, -1, &textRectangle,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    else
    {
        const wchar_t* glyph = item.CtlID == SaveButtonId
            ? L"\xE74E"
            : (item.CtlID == ReloadButtonId ? L"\xE72C" : L"\xE777");
        SIZE textSize{};
        GetTextExtentPoint32W(item.hDC, text,
            static_cast<int>(std::wcslen(text)), &textSize);
        const int iconWidth = Dip(18, dpi);
        const int groupWidth = iconWidth + Dip(10, dpi) + textSize.cx;
        RECT iconRectangle = item.rcItem;
        iconRectangle.left += std::max(0,
            static_cast<int>(
                item.rcItem.right - item.rcItem.left - groupWidth) / 2);
        iconRectangle.right = iconRectangle.left + iconWidth;
        if (iconFont_ != nullptr)
        {
            SelectObject(item.hDC, iconFont_);
            DrawTextW(item.hDC, glyph, -1, &iconRectangle,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(item.hDC, buttonFont_);
        textRectangle.left = iconRectangle.right + Dip(10, dpi);
        textRectangle.right = textRectangle.left + textSize.cx;
        DrawTextW(item.hDC, text, -1, &textRectangle,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(item.hDC, oldFont);
}

void CharacterTuningWindow::SetActivePage(int page) noexcept
{
    activePage_ = std::clamp(page, DialoguePage, VoicePage);
    const std::array<const wchar_t*, 3> titles{
        L"对话 AI", L"角色", L"语音 / TTS"};
    const std::array<const wchar_t*, 3> subtitles{
        L"配置对话模型、密钥与行为策略，实时调试与优化对话体验。",
        L"调整角色在桌面上的位置、表情与动作参数，实时预览角色表现。",
        L"配置语音合成模型、采样参数、输出与文本处理策略，优化语音生成效果。"};
    SetWindowTextW(pageTitle_, titles[static_cast<std::size_t>(activePage_)]);
    SetWindowTextW(pageSubtitle_, subtitles[static_cast<std::size_t>(activePage_)]);
    ShowWindow(pageInfo_, activePage_ == VoicePage ? SW_SHOWNA : SW_HIDE);
    dialoguePage_->Show(activePage_ == DialoguePage);
    characterPage_->Show(activePage_ == CharacterPage);
    ttsPage_->Show(activePage_ == VoicePage);
    AssertPageVisibility();
    for (HWND button : navigationButtons_)
    {
        InvalidateRect(button, nullptr, TRUE);
    }
    InvalidateRect(windowHandle_, nullptr, FALSE);
}

void CharacterTuningWindow::AssertPageVisibility() const noexcept
{
#ifndef NDEBUG
    const std::array<HWND, 3> pages{
        dialoguePage_->Hwnd(), characterPage_->Hwnd(), ttsPage_->Hwnd()};
    const bool shellVisible = IsWindowVisible(windowHandle_) != FALSE;
    for (std::size_t index = 0; index < pages.size(); ++index)
    {
        const HWND page = pages[index];
        const bool expectedVisible = static_cast<int>(index) == activePage_;
        const bool pageHasVisibleStyle =
            (GetWindowLongPtrW(page, GWL_STYLE) & WS_VISIBLE) != 0;
        const bool pageIsVisible = IsWindowVisible(page) != FALSE;
        assert(GetParent(page) == windowHandle_);
        assert(pageHasVisibleStyle == expectedVisible);
        assert(pageIsVisible == (shellVisible && expectedVisible));
    }
#endif
}

void CharacterTuningWindow::RefreshPagesFromConfig() noexcept
{
    if (windowHandle_ == nullptr)
    {
        return;
    }
    dialoguePage_->RefreshFromConfig();
    characterPage_->RefreshFromConfig();
    ttsPage_->RefreshFromConfig();
}

bool CharacterTuningWindow::SyncPagesToConfig() noexcept
{
    characterPage_->SyncToConfig();
    ttsPage_->SyncToConfig();
    return dialoguePage_->SyncToConfig();
}

void CharacterTuningWindow::PositionInitialWindow()
{
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    RECT rectangle{
        0,
        0,
        Dip(ReferenceClientWidthDip, dpi),
        Dip(ReferenceClientHeightDip, dpi)};
    const DWORD style = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(
        GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
    if (!AdjustWindowRectExForDpi(&rectangle, style, FALSE, exStyle, dpi))
    {
        ThrowLastError("AdjustWindowRectExForDpi for Runtime Tuning Window failed");
    }
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(
            MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY),
            &monitor))
    {
        ThrowLastError("GetMonitorInfoW for Runtime Tuning Window failed");
    }
    SetWindowPos(
        windowHandle_, nullptr,
        monitor.rcWork.left + Dip(MarginDip, dpi),
        monitor.rcWork.top + Dip(MarginDip, dpi),
        rectangle.right - rectangle.left,
        rectangle.bottom - rectangle.top,
        SWP_NOACTIVATE | SWP_NOZORDER | SWP_HIDEWINDOW);
}
