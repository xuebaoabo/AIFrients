#include "platform/windows/CharacterTuningWindow.h"

#include <CommCtrl.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cwchar>
#include <initializer_list>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsRuntimeTuningWindow";
constexpr wchar_t WindowTitle[] = L"AIFriends Runtime Tuning Panel V2";
constexpr int TabControlId = 100;
constexpr int PositionXSliderId = 101;
constexpr int PositionXEditId = 102;
constexpr int PositionYSliderId = 103;
constexpr int PositionYEditId = 104;
constexpr int ScaleSliderId = 105;
constexpr int ScaleEditId = 106;
constexpr int IdleButtonId = 201;
constexpr int ThinkingButtonId = 202;
constexpr int SmileButtonId = 203;
constexpr int HappyButtonId = 204;
constexpr int ShyButtonId = 205;
constexpr int SurprisedButtonId = 206;
constexpr int ResumeRuntimeButtonId = 207;
constexpr int DialogueModelComboId = 401;
constexpr int RefreshOllamaButtonId = 402;
constexpr int TtsEnabledCheckId = 501;
constexpr int TtsModelComboId = 502;
constexpr int VoiceProfileComboId = 503;
constexpr int RefreshTtsButtonId = 504;
constexpr int ApplyVoiceButtonId = 505;
constexpr int SaveButtonId = 601;
constexpr int ReloadButtonId = 602;
constexpr int ResetButtonId = 603;
constexpr int InitialWidthDip = 660;
constexpr int InitialHeightDip = 610;
constexpr int MarginDip = 12;
constexpr int GapDip = 8;
constexpr int RowHeightDip = 28;
constexpr int ButtonHeightDip = 30;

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
    DWORD extendedStyle,
    const wchar_t* className,
    const wchar_t* text,
    DWORD style,
    int id)
{
    HWND control = CreateWindowExW(
        extendedStyle, className, text, WS_CHILD | WS_VISIBLE | style,
        0, 0, 1, 1, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
    if (control == nullptr)
    {
        ThrowLastError("CreateWindowExW for Runtime Tuning control failed");
    }
    return control;
}

void SetFloatText(HWND edit, float value, int decimals) noexcept
{
    wchar_t text[64]{};
    std::swprintf(text, std::size(text), decimals == 2 ? L"%.2f" : L"%.0f", value);
    SetWindowTextW(edit, text);
}

bool TryReadFloat(HWND edit, float& value) noexcept
{
    wchar_t text[64]{};
    if (GetWindowTextW(edit, text, static_cast<int>(std::size(text))) <= 0)
    {
        return false;
    }
    wchar_t* end = nullptr;
    const float parsed = std::wcstof(text, &end);
    while (end != nullptr && *end == L' ')
    {
        ++end;
    }
    if (end == nullptr || end == text || *end != L'\0' || !std::isfinite(parsed))
    {
        return false;
    }
    value = parsed;
    return true;
}

void ShowControls(std::initializer_list<HWND> controls, bool visible) noexcept
{
    for (HWND control : controls)
    {
        ShowWindow(control, visible ? SW_SHOWNA : SW_HIDE);
    }
}

const wchar_t* StatusText(TtsRuntimeStatus status) noexcept
{
    switch (status)
    {
    case TtsRuntimeStatus::NotStarted: return L"Not Started";
    case TtsRuntimeStatus::Loading: return L"Loading";
    case TtsRuntimeStatus::Ready: return L"Ready";
    case TtsRuntimeStatus::Error: return L"Error";
    }
    return L"Error";
}

BOOL CALLBACK SetChildFont(HWND child, LPARAM font) noexcept
{
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}
}

CharacterTuningWindow::~CharacterTuningWindow()
{
    Destroy();
}

void CharacterTuningWindow::Create(
    HINSTANCE instance,
    const AIFriendsRuntimeConfig& config)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("Runtime Tuning Window already owns an HWND.");
    }
    instance_ = instance;
    config_ = config;
    config_.Validate();

    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_BAR_CLASSES | ICC_TAB_CLASSES;
    if (!InitCommonControlsEx(&controls))
    {
        ThrowLastError("InitCommonControlsEx for Runtime Tuning Window failed");
    }

    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &CharacterTuningWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for Runtime Tuning Window failed");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_TOOLWINDOW, WindowClassName, WindowTitle,
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME,
        CW_USEDEFAULT, CW_USEDEFAULT, 1, 1,
        nullptr, nullptr, instance_, this);
    if (windowHandle_ == nullptr)
    {
        const DWORD error = GetLastError();
        Destroy();
        throw std::system_error(
            static_cast<int>(error), std::system_category(),
            "CreateWindowExW for Runtime Tuning Window failed");
    }
    PositionInitialWindow();
}

void CharacterTuningWindow::Destroy() noexcept
{
    placementChangedCallback_ = {};
    previewCallback_ = {};
    dialogueChangedCallback_ = {};
    voiceChangedCallback_ = {};
    refreshOllamaCallback_ = {};
    refreshTtsCallback_ = {};
    applyVoiceModelCallback_ = {};
    resumeRuntimeCallback_ = {};
    saveCallback_ = {};
    reloadCallback_ = {};
    resetCallback_ = {};
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    tabControl_ = nullptr;
    placementGroup_ = positionXLabel_ = positionXSlider_ = positionXEdit_ = nullptr;
    positionYLabel_ = positionYSlider_ = positionYEdit_ = nullptr;
    scaleLabel_ = scaleSlider_ = scaleEdit_ = previewGroup_ = nullptr;
    idleButton_ = thinkingButton_ = smileButton_ = happyButton_ = nullptr;
    shyButton_ = surprisedButton_ = resumeRuntimeButton_ = nullptr;
    dialogueProviderLabel_ = dialogueProviderValue_ = nullptr;
    dialogueEndpointLabel_ = dialogueEndpointValue_ = nullptr;
    dialogueModelLabel_ = dialogueModelCombo_ = refreshOllamaButton_ = nullptr;
    dialogueStatusLabel_ = dialogueStatusValue_ = nullptr;
    dialogueEffectiveLabel_ = dialogueEffectiveValue_ = nullptr;
    ttsEnabledCheck_ = ttsEngineLabel_ = ttsEngineValue_ = nullptr;
    ttsModelLabel_ = ttsModelCombo_ = ttsSelectedLabel_ = ttsSelectedValue_ = nullptr;
    voiceProfileLabel_ = voiceProfileCombo_ = nullptr;
    refreshTtsButton_ = applyVoiceButton_ = nullptr;
    ttsStatusLabel_ = ttsStatusValue_ = ttsEffectiveLabel_ = ttsEffectiveValue_ = nullptr;
    saveButton_ = reloadButton_ = resetButton_ = nullptr;
    controlFont_ = nullptr;
    dialogueModels_.clear();
    ttsModels_.clear();
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void CharacterTuningWindow::Toggle() noexcept
{
    IsVisible() ? Hide() : Show();
}

void CharacterTuningWindow::Show() noexcept
{
    if (windowHandle_ != nullptr)
    {
        ShowWindow(windowHandle_, SW_SHOWNORMAL);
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
    UpdateControlsFromConfig();
}

void CharacterTuningWindow::SetOllamaModels(
    const std::vector<std::wstring>& models,
    std::wstring_view error) noexcept
{
    PopulateDialogueModels(models);
    std::wstring status = error.empty() ? L"Connected" : L"Error";
    if (!error.empty())
    {
        status += L": ";
        status += error;
    }
    SetWindowTextW(dialogueStatusValue_, status.c_str());
    SetWindowTextW(dialogueEffectiveValue_, config_.dialogue.model.c_str());
}

void CharacterTuningWindow::SetTtsModels(
    const std::vector<SupportedTtsModel>& models,
    std::wstring_view error) noexcept
{
    PopulateTtsModels(models);
    if (!error.empty())
    {
        std::wstring message = L"Error: ";
        message += error;
        SetWindowTextW(ttsStatusValue_, message.c_str());
    }
}

void CharacterTuningWindow::SetTtsRuntimeStatus(
    TtsRuntimeStatus status,
    const std::filesystem::path& effectiveModel,
    std::wstring_view diagnostic) noexcept
{
    std::wstring statusValue = StatusText(status);
    if (!diagnostic.empty())
    {
        statusValue += L": ";
        statusValue += diagnostic;
    }
    SetWindowTextW(ttsStatusValue_, statusValue.c_str());
    SetWindowTextW(
        ttsEffectiveValue_,
        effectiveModel.empty() ? L"None" : effectiveModel.filename().c_str());
}

void CharacterTuningWindow::SetTtsValidationError(
    std::wstring_view diagnostic) noexcept
{
    std::wstring statusValue = L"Error: ";
    statusValue += diagnostic;
    SetWindowTextW(ttsStatusValue_, statusValue.c_str());
}

#define SET_CALLBACK(name, member, type) \
    void CharacterTuningWindow::name(type callback) noexcept { member = std::move(callback); }
SET_CALLBACK(SetPlacementChangedCallback, placementChangedCallback_, PlacementChangedCallback)
SET_CALLBACK(SetPreviewCallback, previewCallback_, PreviewCallback)
SET_CALLBACK(SetDialogueChangedCallback, dialogueChangedCallback_, DialogueChangedCallback)
SET_CALLBACK(SetVoiceChangedCallback, voiceChangedCallback_, VoiceChangedCallback)
SET_CALLBACK(SetRefreshOllamaCallback, refreshOllamaCallback_, ActionCallback)
SET_CALLBACK(SetRefreshTtsCallback, refreshTtsCallback_, ActionCallback)
SET_CALLBACK(SetApplyVoiceModelCallback, applyVoiceModelCallback_, ActionCallback)
SET_CALLBACK(SetResumeRuntimeCallback, resumeRuntimeCallback_, ActionCallback)
SET_CALLBACK(SetSaveCallback, saveCallback_, ActionCallback)
SET_CALLBACK(SetReloadCallback, reloadCallback_, ActionCallback)
SET_CALLBACK(SetResetCallback, resetCallback_, ActionCallback)
#undef SET_CALLBACK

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
    HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam)
{
    CharacterTuningWindow* window = reinterpret_cast<CharacterTuningWindow*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<CharacterTuningWindow*>(create->lpCreateParams);
        window->windowHandle_ = windowHandle;
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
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
    UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        try
        {
            CreateControls();
            UpdateControlsFromConfig();
            return 0;
        }
        catch (...)
        {
            return -1;
        }
    case WM_SIZE:
        LayoutControls(static_cast<int>(LOWORD(lParam)), static_cast<int>(HIWORD(lParam)));
        return 0;
    case WM_DPICHANGED:
    {
        const auto* rectangle = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(
            windowHandle_, nullptr, rectangle->left, rectangle->top,
            rectangle->right - rectangle->left,
            rectangle->bottom - rectangle->top,
            SWP_NOACTIVATE | SWP_NOZORDER);
        return 0;
    }
    case WM_NOTIFY:
        if (reinterpret_cast<NMHDR*>(lParam)->hwndFrom == tabControl_
            && reinterpret_cast<NMHDR*>(lParam)->code == TCN_SELCHANGE)
        {
            UpdatePageVisibility();
            return 0;
        }
        break;
    case WM_HSCROLL:
        HandleSliderChanged(reinterpret_cast<HWND>(lParam));
        return 0;
    case WM_COMMAND:
    {
        const int id = LOWORD(wParam);
        const int notification = HIWORD(wParam);
        if (notification == EN_CHANGE)
        {
            HandleEditChanged(id);
            return 0;
        }
        if (notification == EN_KILLFOCUS)
        {
            RestoreEditValue(id);
            return 0;
        }
        if (id == DialogueModelComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                dialogueModelCombo_, CB_GETCURSEL, 0, 0));
            if (index >= 0)
            {
                wchar_t model[512]{};
                SendMessageW(dialogueModelCombo_, CB_GETLBTEXT, index,
                    reinterpret_cast<LPARAM>(model));
                config_.dialogue.model = model;
                SetWindowTextW(dialogueEffectiveValue_, model);
                if (dialogueChangedCallback_)
                {
                    dialogueChangedCallback_(config_.dialogue);
                }
            }
            return 0;
        }
        if (id == TtsModelComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                ttsModelCombo_, CB_GETCURSEL, 0, 0));
            if (index >= 0 && static_cast<std::size_t>(index) < ttsModels_.size())
            {
                config_.voice.modelDir = ttsModels_[static_cast<std::size_t>(index)].modelDir;
                UpdateVoiceSelectionText();
                if (voiceChangedCallback_)
                {
                    voiceChangedCallback_(config_.voice);
                }
            }
            return 0;
        }
        if (notification != BN_CLICKED)
        {
            break;
        }
        std::optional<CharacterExpression> expression;
        if (id == IdleButtonId) expression = CharacterExpression::Idle;
        else if (id == ThinkingButtonId) expression = CharacterExpression::Thinking;
        else if (id == SmileButtonId) expression = CharacterExpression::Smile;
        else if (id == HappyButtonId) expression = CharacterExpression::Happy;
        else if (id == ShyButtonId) expression = CharacterExpression::Shy;
        else if (id == SurprisedButtonId) expression = CharacterExpression::Surprised;
        if (expression)
        {
            if (previewCallback_) previewCallback_(*expression);
            return 0;
        }
        if (id == TtsEnabledCheckId)
        {
            config_.voice.enabled = SendMessageW(
                ttsEnabledCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            if (voiceChangedCallback_) voiceChangedCallback_(config_.voice);
        }
        else if (id == RefreshOllamaButtonId && refreshOllamaCallback_) refreshOllamaCallback_();
        else if (id == RefreshTtsButtonId && refreshTtsCallback_) refreshTtsCallback_();
        else if (id == ApplyVoiceButtonId && applyVoiceModelCallback_) applyVoiceModelCallback_();
        else if (id == ResumeRuntimeButtonId && resumeRuntimeCallback_) resumeRuntimeCallback_();
        else if (id == SaveButtonId && saveCallback_) saveCallback_();
        else if (id == ReloadButtonId && reloadCallback_) reloadCallback_();
        else if (id == ResetButtonId && resetCallback_) resetCallback_();
        else break;
        return 0;
    }
    case WM_CLOSE:
        Hide();
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void CharacterTuningWindow::CreateControls()
{
    tabControl_ = CreateControl(instance_, windowHandle_, 0, WC_TABCONTROLW, L"",
        WS_TABSTOP | TCS_TABS, TabControlId);
    TCITEMW tab{};
    tab.mask = TCIF_TEXT;
    std::array<wchar_t*, 3> names{
        const_cast<wchar_t*>(L"Character"),
        const_cast<wchar_t*>(L"Dialogue AI"),
        const_cast<wchar_t*>(L"Voice / TTS")};
    for (int index = 0; index < static_cast<int>(names.size()); ++index)
    {
        tab.pszText = names[static_cast<std::size_t>(index)];
        TabCtrl_InsertItem(tabControl_, index, &tab);
    }

    placementGroup_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Character Placement", BS_GROUPBOX, 0);
    positionXLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Position X", SS_LEFT, 0);
    positionXSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PositionXSliderId);
    positionXEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, PositionXEditId);
    positionYLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Position Y", SS_LEFT, 0);
    positionYSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PositionYSliderId);
    positionYEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, PositionYEditId);
    scaleLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Scale", SS_LEFT, 0);
    scaleSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, ScaleSliderId);
    scaleEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, ScaleEditId);
    previewGroup_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Character Preview", BS_GROUPBOX, 0);
    idleButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Idle", BS_PUSHBUTTON | WS_TABSTOP, IdleButtonId);
    thinkingButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Thinking", BS_PUSHBUTTON | WS_TABSTOP, ThinkingButtonId);
    smileButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Smile", BS_PUSHBUTTON | WS_TABSTOP, SmileButtonId);
    happyButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Happy", BS_PUSHBUTTON | WS_TABSTOP, HappyButtonId);
    shyButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Shy", BS_PUSHBUTTON | WS_TABSTOP, ShyButtonId);
    surprisedButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Surprised", BS_PUSHBUTTON | WS_TABSTOP, SurprisedButtonId);
    resumeRuntimeButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Resume Runtime", BS_PUSHBUTTON | WS_TABSTOP, ResumeRuntimeButtonId);

    dialogueProviderLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Provider:", SS_LEFT, 0);
    dialogueProviderValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Ollama", SS_LEFT, 0);
    dialogueEndpointLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Endpoint:", SS_LEFT, 0);
    dialogueEndpointValue_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | ES_READONLY, 0);
    dialogueModelLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Model:", SS_LEFT, 0);
    dialogueModelCombo_ = CreateControl(instance_, windowHandle_, 0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, DialogueModelComboId);
    refreshOllamaButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Refresh Models", BS_PUSHBUTTON | WS_TABSTOP, RefreshOllamaButtonId);
    dialogueStatusLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Status:", SS_LEFT, 0);
    dialogueStatusValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Not Checked", SS_LEFT, 0);
    dialogueEffectiveLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Current Effective Model:", SS_LEFT, 0);
    dialogueEffectiveValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"", SS_LEFT, 0);

    ttsEnabledCheck_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"TTS Enabled", BS_AUTOCHECKBOX | WS_TABSTOP, TtsEnabledCheckId);
    ttsEngineLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Engine:", SS_LEFT, 0);
    ttsEngineValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Qwen3-TTS", SS_LEFT, 0);
    ttsModelLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Model:", SS_LEFT, 0);
    ttsModelCombo_ = CreateControl(instance_, windowHandle_, 0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, TtsModelComboId);
    ttsSelectedLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Selected:", SS_LEFT, 0);
    ttsSelectedValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"", SS_LEFT, 0);
    voiceProfileLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Voice Profile:", SS_LEFT, 0);
    voiceProfileCombo_ = CreateControl(instance_, windowHandle_, 0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, VoiceProfileComboId);
    refreshTtsButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Refresh Models", BS_PUSHBUTTON | WS_TABSTOP, RefreshTtsButtonId);
    applyVoiceButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Apply Voice Model", BS_PUSHBUTTON | WS_TABSTOP, ApplyVoiceButtonId);
    ttsStatusLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Status:", SS_LEFT, 0);
    ttsStatusValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Not Started", SS_LEFT, 0);
    ttsEffectiveLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Running:", SS_LEFT, 0);
    ttsEffectiveValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"None", SS_LEFT, 0);

    saveButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Save", BS_PUSHBUTTON | WS_TABSTOP, SaveButtonId);
    reloadButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Reload", BS_PUSHBUTTON | WS_TABSTOP, ReloadButtonId);
    resetButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Reset", BS_PUSHBUTTON | WS_TABSTOP, ResetButtonId);

    controlFont_ = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    EnumChildWindows(
        windowHandle_,
        SetChildFont,
        reinterpret_cast<LPARAM>(controlFont_));

    SendMessageW(positionXSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 2560));
    SendMessageW(positionYSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1600));
    SendMessageW(scaleSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(10, 150));
    SendMessageW(positionXSlider_, TBM_SETTICFREQ, 256, 0);
    SendMessageW(positionYSlider_, TBM_SETTICFREQ, 160, 0);
    SendMessageW(scaleSlider_, TBM_SETTICFREQ, 10, 0);
    SendMessageW(voiceProfileCombo_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(config_.voice.voiceProfile.displayName.c_str()));
    SendMessageW(voiceProfileCombo_, CB_SETCURSEL, 0, 0);
}

void CharacterTuningWindow::LayoutControls(int width, int height) noexcept
{
    if (tabControl_ == nullptr)
    {
        return;
    }
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    const int margin = Dip(MarginDip, dpi);
    const int gap = Dip(GapDip, dpi);
    const int row = Dip(RowHeightDip, dpi);
    const int buttonHeight = Dip(ButtonHeightDip, dpi);
    const int footerTop = height - margin - buttonHeight;
    const int contentWidth = std::max(1, width - margin * 2);
    MoveWindow(tabControl_, margin, margin, contentWidth,
        std::max(1, footerTop - margin * 2), TRUE);
    const int left = margin + Dip(18, dpi);
    const int top = margin + Dip(42, dpi);
    const int pageWidth = contentWidth - Dip(36, dpi);

    const int placementHeight = Dip(155, dpi);
    MoveWindow(placementGroup_, left, top, pageWidth, placementHeight, TRUE);
    const int labelWidth = Dip(75, dpi);
    const int editWidth = Dip(82, dpi);
    const int sliderLeft = left + Dip(14, dpi) + labelWidth;
    const int editLeft = left + pageWidth - Dip(14, dpi) - editWidth;
    const int sliderWidth = std::max(1, editLeft - sliderLeft - gap);
    const std::array labels{positionXLabel_, positionYLabel_, scaleLabel_};
    const std::array sliders{positionXSlider_, positionYSlider_, scaleSlider_};
    const std::array edits{positionXEdit_, positionYEdit_, scaleEdit_};
    for (std::size_t index = 0; index < labels.size(); ++index)
    {
        const int y = top + Dip(25, dpi) + static_cast<int>(index) * (row + gap);
        MoveWindow(labels[index], left + Dip(14, dpi), y + Dip(5, dpi), labelWidth, row, TRUE);
        MoveWindow(sliders[index], sliderLeft, y, sliderWidth, row, TRUE);
        MoveWindow(edits[index], editLeft, y + Dip(2, dpi), editWidth, row - Dip(3, dpi), TRUE);
    }
    const int previewTop = top + placementHeight + gap;
    MoveWindow(previewGroup_, left, previewTop, pageWidth, Dip(155, dpi), TRUE);
    const int innerLeft = left + Dip(14, dpi);
    const int innerWidth = pageWidth - Dip(28, dpi);
    const int buttonWidth = (innerWidth - gap * 2) / 3;
    const std::array first{idleButton_, thinkingButton_, smileButton_};
    const std::array second{happyButton_, shyButton_, surprisedButton_};
    for (std::size_t index = 0; index < first.size(); ++index)
    {
        const int x = innerLeft + static_cast<int>(index) * (buttonWidth + gap);
        MoveWindow(first[index], x, previewTop + Dip(25, dpi), buttonWidth, buttonHeight, TRUE);
        MoveWindow(second[index], x, previewTop + Dip(25, dpi) + buttonHeight + gap, buttonWidth, buttonHeight, TRUE);
    }
    MoveWindow(resumeRuntimeButton_, innerLeft,
        previewTop + Dip(25, dpi) + (buttonHeight + gap) * 2,
        innerWidth, buttonHeight, TRUE);

    const int fieldLabel = Dip(145, dpi);
    const int fieldLeft = left + fieldLabel;
    const int fieldWidth = pageWidth - fieldLabel;
    auto placePair = [&](HWND label, HWND value, int y, int valueHeight = 0)
    {
        MoveWindow(label, left, y + Dip(5, dpi), fieldLabel - gap, row, TRUE);
        MoveWindow(value, fieldLeft, y, fieldWidth, valueHeight == 0 ? row : valueHeight, TRUE);
    };
    placePair(dialogueProviderLabel_, dialogueProviderValue_, top);
    placePair(dialogueEndpointLabel_, dialogueEndpointValue_, top + (row + gap));
    placePair(dialogueModelLabel_, dialogueModelCombo_, top + (row + gap) * 2, Dip(180, dpi));
    MoveWindow(refreshOllamaButton_, fieldLeft, top + (row + gap) * 3, Dip(140, dpi), buttonHeight, TRUE);
    placePair(dialogueStatusLabel_, dialogueStatusValue_, top + (row + gap) * 4);
    placePair(dialogueEffectiveLabel_, dialogueEffectiveValue_, top + (row + gap) * 5);

    MoveWindow(ttsEnabledCheck_, left, top, Dip(160, dpi), row, TRUE);
    placePair(ttsEngineLabel_, ttsEngineValue_, top + (row + gap));
    placePair(ttsModelLabel_, ttsModelCombo_, top + (row + gap) * 2, Dip(180, dpi));
    placePair(ttsSelectedLabel_, ttsSelectedValue_, top + (row + gap) * 3);
    placePair(voiceProfileLabel_, voiceProfileCombo_, top + (row + gap) * 4, Dip(150, dpi));
    MoveWindow(refreshTtsButton_, fieldLeft, top + (row + gap) * 5, Dip(140, dpi), buttonHeight, TRUE);
    MoveWindow(applyVoiceButton_, fieldLeft + Dip(148, dpi), top + (row + gap) * 5, Dip(170, dpi), buttonHeight, TRUE);
    placePair(ttsStatusLabel_, ttsStatusValue_, top + (row + gap) * 6);
    placePair(ttsEffectiveLabel_, ttsEffectiveValue_, top + (row + gap) * 7);

    const int footerWidth = (contentWidth - gap * 2) / 3;
    MoveWindow(saveButton_, margin, footerTop, footerWidth, buttonHeight, TRUE);
    MoveWindow(reloadButton_, margin + footerWidth + gap, footerTop, footerWidth, buttonHeight, TRUE);
    MoveWindow(resetButton_, margin + (footerWidth + gap) * 2, footerTop, footerWidth, buttonHeight, TRUE);
}

void CharacterTuningWindow::PositionInitialWindow()
{
    const unsigned int dpi = GetDpiForWindow(windowHandle_);
    RECT rectangle{0, 0, Dip(InitialWidthDip, dpi), Dip(InitialHeightDip, dpi)};
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(windowHandle_, GWL_EXSTYLE));
    if (!AdjustWindowRectExForDpi(&rectangle, style, FALSE, exStyle, dpi))
    {
        ThrowLastError("AdjustWindowRectExForDpi for Runtime Tuning Window failed");
    }
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor))
    {
        ThrowLastError("GetMonitorInfoW for Runtime Tuning Window failed");
    }
    SetWindowPos(windowHandle_, nullptr,
        monitor.rcWork.left + Dip(MarginDip, dpi),
        monitor.rcWork.top + Dip(MarginDip, dpi),
        rectangle.right - rectangle.left,
        rectangle.bottom - rectangle.top,
        SWP_NOACTIVATE | SWP_NOZORDER | SWP_HIDEWINDOW);
}

void CharacterTuningWindow::UpdateControlsFromConfig() noexcept
{
    if (tabControl_ == nullptr)
    {
        return;
    }
    updatingControls_ = true;
    const CharacterPlacementTuning& placement = config_.character.placement;
    SendMessageW(positionXSlider_, TBM_SETPOS, TRUE, std::lround(placement.x));
    SendMessageW(positionYSlider_, TBM_SETPOS, TRUE, std::lround(placement.y));
    SendMessageW(scaleSlider_, TBM_SETPOS, TRUE, std::lround(placement.scale * 100.0f));
    SetFloatText(positionXEdit_, placement.x, 2);
    SetFloatText(positionYEdit_, placement.y, 2);
    SetFloatText(scaleEdit_, placement.scale, 2);
    SetWindowTextW(dialogueProviderValue_, config_.dialogue.provider.c_str());
    SetWindowTextW(dialogueEndpointValue_, config_.dialogue.endpoint.c_str());
    PopulateDialogueModels(dialogueModels_);
    SetWindowTextW(dialogueEffectiveValue_, config_.dialogue.model.c_str());
    SendMessageW(ttsEnabledCheck_, BM_SETCHECK,
        config_.voice.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SetWindowTextW(ttsEngineValue_, config_.voice.engine.c_str());
    UpdateVoiceSelectionText();
    PopulateTtsModels(ttsModels_);
    SendMessageW(voiceProfileCombo_, CB_RESETCONTENT, 0, 0);
    SendMessageW(voiceProfileCombo_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(config_.voice.voiceProfile.displayName.c_str()));
    SendMessageW(voiceProfileCombo_, CB_SETCURSEL, 0, 0);
    updatingControls_ = false;
    UpdatePageVisibility();
}

void CharacterTuningWindow::UpdatePageVisibility() noexcept
{
    const int selected = tabControl_ == nullptr ? 0 : TabCtrl_GetCurSel(tabControl_);
    ShowControls({placementGroup_, positionXLabel_, positionXSlider_, positionXEdit_,
        positionYLabel_, positionYSlider_, positionYEdit_, scaleLabel_, scaleSlider_,
        scaleEdit_, previewGroup_, idleButton_, thinkingButton_, smileButton_, happyButton_,
        shyButton_, surprisedButton_, resumeRuntimeButton_}, selected == 0);
    ShowControls({dialogueProviderLabel_, dialogueProviderValue_, dialogueEndpointLabel_,
        dialogueEndpointValue_, dialogueModelLabel_, dialogueModelCombo_, refreshOllamaButton_,
        dialogueStatusLabel_, dialogueStatusValue_, dialogueEffectiveLabel_,
        dialogueEffectiveValue_}, selected == 1);
    ShowControls({ttsEnabledCheck_, ttsEngineLabel_, ttsEngineValue_, ttsModelLabel_,
        ttsModelCombo_, ttsSelectedLabel_, ttsSelectedValue_, voiceProfileLabel_,
        voiceProfileCombo_, refreshTtsButton_, applyVoiceButton_, ttsStatusLabel_,
        ttsStatusValue_, ttsEffectiveLabel_, ttsEffectiveValue_}, selected == 2);
}

void CharacterTuningWindow::PopulateDialogueModels(
    const std::vector<std::wstring>& models) noexcept
{
    if (&models != &dialogueModels_)
    {
        dialogueModels_ = models;
    }
    SendMessageW(dialogueModelCombo_, CB_RESETCONTENT, 0, 0);
    std::vector<std::wstring> values = dialogueModels_;
    if (std::find(values.begin(), values.end(), config_.dialogue.model) == values.end())
    {
        values.insert(values.begin(), config_.dialogue.model);
    }
    int selected = 0;
    for (std::size_t index = 0; index < values.size(); ++index)
    {
        SendMessageW(dialogueModelCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(values[index].c_str()));
        if (values[index] == config_.dialogue.model)
        {
            selected = static_cast<int>(index);
        }
    }
    SendMessageW(dialogueModelCombo_, CB_SETCURSEL, selected, 0);
}

void CharacterTuningWindow::PopulateTtsModels(
    const std::vector<SupportedTtsModel>& models) noexcept
{
    if (&models != &ttsModels_)
    {
        ttsModels_ = models;
    }
    SendMessageW(ttsModelCombo_, CB_RESETCONTENT, 0, 0);
    int selected = -1;
    for (std::size_t index = 0; index < ttsModels_.size(); ++index)
    {
        SendMessageW(ttsModelCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(ttsModels_[index].displayName.c_str()));
        if (ttsModels_[index].modelDir.lexically_normal()
            == config_.voice.modelDir.lexically_normal())
        {
            selected = static_cast<int>(index);
        }
    }
    SendMessageW(ttsModelCombo_, CB_SETCURSEL, selected, 0);
    UpdateVoiceSelectionText();
}

void CharacterTuningWindow::UpdateVoiceSelectionText() noexcept
{
    std::wstring selected = L"None";
    if (!config_.voice.modelDir.empty())
    {
        selected = config_.voice.modelDir.filename().wstring();
    }
    SetWindowTextW(ttsSelectedValue_, selected.c_str());
}

void CharacterTuningWindow::HandleSliderChanged(HWND slider) noexcept
{
    if (updatingControls_ || slider == nullptr)
    {
        return;
    }
    updatingControls_ = true;
    CharacterPlacementTuning& placement = config_.character.placement;
    if (slider == positionXSlider_)
    {
        placement.x = static_cast<float>(SendMessageW(slider, TBM_GETPOS, 0, 0));
        SetFloatText(positionXEdit_, placement.x, 2);
    }
    else if (slider == positionYSlider_)
    {
        placement.y = static_cast<float>(SendMessageW(slider, TBM_GETPOS, 0, 0));
        SetFloatText(positionYEdit_, placement.y, 2);
    }
    else if (slider == scaleSlider_)
    {
        placement.scale = static_cast<float>(SendMessageW(slider, TBM_GETPOS, 0, 0)) / 100.0f;
        SetFloatText(scaleEdit_, placement.scale, 2);
    }
    else
    {
        updatingControls_ = false;
        return;
    }
    updatingControls_ = false;
    NotifyPlacementChanged();
}

void CharacterTuningWindow::HandleEditChanged(int id) noexcept
{
    if (updatingControls_)
    {
        return;
    }
    HWND edit = nullptr;
    HWND slider = nullptr;
    float minimum = 0.0f;
    float maximum = 0.0f;
    float multiplier = 1.0f;
    float* target = nullptr;
    CharacterPlacementTuning& placement = config_.character.placement;
    if (id == PositionXEditId)
    {
        edit = positionXEdit_; slider = positionXSlider_;
        minimum = CharacterPlacementTuning::MinimumX;
        maximum = CharacterPlacementTuning::MaximumX; target = &placement.x;
    }
    else if (id == PositionYEditId)
    {
        edit = positionYEdit_; slider = positionYSlider_;
        minimum = CharacterPlacementTuning::MinimumY;
        maximum = CharacterPlacementTuning::MaximumY; target = &placement.y;
    }
    else if (id == ScaleEditId)
    {
        edit = scaleEdit_; slider = scaleSlider_;
        minimum = CharacterPlacementTuning::MinimumScale;
        maximum = CharacterPlacementTuning::MaximumScale;
        multiplier = 100.0f; target = &placement.scale;
    }
    else
    {
        return;
    }
    float value = 0.0f;
    if (!TryReadFloat(edit, value) || value < minimum || value > maximum)
    {
        return;
    }
    *target = value;
    updatingControls_ = true;
    SendMessageW(slider, TBM_SETPOS, TRUE, std::lround(value * multiplier));
    updatingControls_ = false;
    NotifyPlacementChanged();
}

void CharacterTuningWindow::RestoreEditValue(int id) noexcept
{
    updatingControls_ = true;
    if (id == PositionXEditId) SetFloatText(positionXEdit_, config_.character.placement.x, 2);
    else if (id == PositionYEditId) SetFloatText(positionYEdit_, config_.character.placement.y, 2);
    else if (id == ScaleEditId) SetFloatText(scaleEdit_, config_.character.placement.scale, 2);
    updatingControls_ = false;
}

void CharacterTuningWindow::NotifyPlacementChanged() noexcept
{
    if (placementChangedCallback_)
    {
        placementChangedCallback_(config_.character.placement);
    }
}
