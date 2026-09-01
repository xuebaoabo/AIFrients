#include "platform/windows/CharacterTuningWindow.h"

#include "chat/DialogueCredentialStore.h"
#include "platform/windows/DisplayMonitorInfo.h"

#include <CommCtrl.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <initializer_list>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsRuntimeTuningWindow";
constexpr wchar_t WindowTitle[] = L"AIFriends 运行时调试面板 V3";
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
constexpr int TargetMonitorComboId = 301;
constexpr int MotionEditFirstId = 310;
constexpr int MotionEditCount = 11;
constexpr int MotionEditLastId = MotionEditFirstId + MotionEditCount - 1;
constexpr int DialogueModelComboId = 401;
constexpr int RefreshOllamaButtonId = 402;
constexpr int DialogueProviderComboId = 403;
constexpr int DeepSeekApiKeyEditId = 404;
constexpr int ClearDeepSeekApiKeyButtonId = 405;
constexpr int ProactiveEnabledCheckId = 410;
constexpr int ProactiveIdleEditId = 411;
constexpr int ProactiveCooldownEditId = 412;
constexpr int ProactiveMaxPerDayEditId = 413;
constexpr int ProactiveQuietHoursCheckId = 414;
constexpr int ProactiveQuietStartEditId = 415;
constexpr int ProactiveQuietEndEditId = 416;
constexpr int ProactiveVoiceEnabledCheckId = 417;
constexpr int ReminderVoiceEnabledCheckId = 418;
constexpr int ProactiveReturnGreetingEnabledCheckId = 419;
constexpr int TtsEnabledCheckId = 501;
constexpr int TtsModelComboId = 502;
constexpr int VoiceProfileComboId = 503;
constexpr int RefreshTtsButtonId = 504;
constexpr int ApplyVoiceButtonId = 505;
constexpr int VolumeSliderId = 510;
constexpr int VolumeEditId = 511;
constexpr int PlaybackRateSliderId = 512;
constexpr int PlaybackRateEditId = 513;
constexpr int PitchSliderId = 514;
constexpr int PitchEditId = 515;
constexpr int ExpressivenessSliderId = 516;
constexpr int ExpressivenessEditId = 517;
constexpr int PreviewVoiceButtonId = 518;
constexpr int RestoreVoiceBaselineButtonId = 519;
constexpr int TemperatureEditId = 520;
constexpr int TopKEditId = 521;
constexpr int TopPEditId = 522;
constexpr int RepetitionPenaltyEditId = 523;
constexpr int SeedModeComboId = 524;
constexpr int SeedEditId = 525;
constexpr int SubtalkerTemperatureEditId = 526;
constexpr int SubtalkerTopKEditId = 527;
constexpr int SubtalkerTopPEditId = 528;
constexpr int CustomVoiceSpeakerComboId = 529;
constexpr int CustomVoiceInstructEditId = 530;
constexpr int CodecChunkFramesEditId = 531;
constexpr int PlaybackPrebufferEditId = 532;
constexpr int SegmentationMinCharsEditId = 533;
constexpr int SegmentationTargetCharsEditId = 534;
constexpr int SegmentationSoftMaxCharsEditId = 535;
constexpr int SegmentationTailMergeMaxCharsEditId = 536;
constexpr int SaveButtonId = 601;
constexpr int ReloadButtonId = 602;
constexpr int ResetButtonId = 603;
constexpr int InitialWidthDip = 1080;
constexpr int InitialHeightDip = 1100;
constexpr int MarginDip = 12;
constexpr int GapDip = 8;
constexpr int RowHeightDip = 28;
constexpr int ButtonHeightDip = 30;
constexpr std::array<const wchar_t*, 9> CustomVoiceSpeakers{
    L"Vivian",
    L"Serena",
    L"Uncle_Fu",
    L"Dylan",
    L"Eric",
    L"Ryan",
    L"Aiden",
    L"Ono_Anna",
    L"Sohee"};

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
    const wchar_t* format = decimals == 3
        ? L"%.3f"
        : (decimals == 2 ? L"%.2f" : L"%.0f");
    std::swprintf(text, std::size(text), format, value);
    SetWindowTextW(edit, text);
}

void SetIntegerText(HWND edit, std::uint64_t value) noexcept
{
    wchar_t text[32]{};
    std::swprintf(
        text,
        std::size(text),
        L"%llu",
        static_cast<unsigned long long>(value));
    SetWindowTextW(edit, text);
}

std::wstring GetControlText(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    if (length <= 0)
    {
        return {};
    }
    std::wstring value(static_cast<std::size_t>(length) + 1U, L'\0');
    const int copied = GetWindowTextW(control, value.data(), length + 1);
    value.resize(copied > 0 ? static_cast<std::size_t>(copied) : 0U);
    return value;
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

bool TryReadUint32(HWND edit, std::uint32_t& value) noexcept
{
    wchar_t text[64]{};
    if (GetWindowTextW(edit, text, static_cast<int>(std::size(text))) <= 0
        || text[0] == L'-')
    {
        return false;
    }
    wchar_t* end = nullptr;
    errno = 0;
    const unsigned long long parsed = std::wcstoull(text, &end, 10);
    while (end != nullptr && *end == L' ')
    {
        ++end;
    }
    if (errno == ERANGE || end == nullptr || end == text || *end != L'\0'
        || parsed > std::numeric_limits<std::uint32_t>::max())
    {
        return false;
    }
    value = static_cast<std::uint32_t>(parsed);
    return true;
}

bool TryReadNonNegativeInt64(HWND edit, std::int64_t& value) noexcept
{
    wchar_t text[64]{};
    if (GetWindowTextW(edit, text, static_cast<int>(std::size(text))) <= 0
        || text[0] == L'-')
    {
        return false;
    }
    wchar_t* end = nullptr;
    errno = 0;
    const long long parsed = std::wcstoll(text, &end, 10);
    while (end != nullptr && *end == L' ')
    {
        ++end;
    }
    if (errno == ERANGE || end == nullptr || end == text || *end != L'\0'
        || parsed < 0)
    {
        return false;
    }
    value = static_cast<std::int64_t>(parsed);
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
    case TtsRuntimeStatus::NotStarted: return L"未启动";
    case TtsRuntimeStatus::Loading: return L"加载中";
    case TtsRuntimeStatus::Ready: return L"就绪";
    case TtsRuntimeStatus::Error: return L"错误";
    }
    return L"错误";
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
        WS_EX_APPWINDOW, WindowClassName, WindowTitle,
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
    desktopChangedCallback_ = {};
    motionChangedCallback_ = {};
    previewCallback_ = {};
    dialogueChangedCallback_ = {};
    proactiveChangedCallback_ = {};
    reminderChangedCallback_ = {};
    voiceChangedCallback_ = {};
    refreshOllamaCallback_ = {};
    refreshTtsCallback_ = {};
    applyVoiceModelCallback_ = {};
    previewVoiceCallback_ = {};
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
    desktopGroup_ = targetMonitorLabel_ = targetMonitorCombo_ = nullptr;
    motionGroup_ = nullptr;
    motionActivityGroups_.fill(nullptr);
    motionLabels_.fill(nullptr);
    motionEdits_.fill(nullptr);
    dialogueProviderLabel_ = dialogueProviderValue_ = nullptr;
    dialogueEndpointLabel_ = dialogueEndpointValue_ = nullptr;
    deepSeekApiKeyLabel_ = deepSeekApiKeyEdit_ = nullptr;
    clearDeepSeekApiKeyButton_ = nullptr;
    dialogueModelLabel_ = dialogueModelCombo_ = refreshOllamaButton_ = nullptr;
    dialogueStatusLabel_ = dialogueStatusValue_ = nullptr;
    dialogueEffectiveLabel_ = dialogueEffectiveValue_ = nullptr;
    proactiveGroup_ = proactiveEnabledCheck_ = nullptr;
    proactiveReturnGreetingEnabledCheck_ = proactiveVoiceEnabledCheck_ = nullptr;
    proactiveIdleLabel_ = proactiveIdleEdit_ = proactiveIdleUnit_ = nullptr;
    proactiveCooldownLabel_ = proactiveCooldownEdit_ = proactiveCooldownUnit_ = nullptr;
    proactiveMaxPerDayLabel_ = proactiveMaxPerDayEdit_ = nullptr;
    proactiveMaxPerDayUnit_ = proactiveQuietHoursCheck_ = nullptr;
    proactiveQuietStartLabel_ = proactiveQuietStartEdit_ = nullptr;
    proactiveQuietEndLabel_ = proactiveQuietEndEdit_ = nullptr;
    reminderGroup_ = reminderVoiceEnabledCheck_ = nullptr;
    voiceSetupGroup_ = ttsEnabledCheck_ = ttsEngineLabel_ = ttsEngineValue_ = nullptr;
    ttsModelLabel_ = ttsModelCombo_ = ttsSelectedLabel_ = ttsSelectedValue_ = nullptr;
    voiceProfileLabel_ = voiceProfileCombo_ = nullptr;
    customVoiceSpeakerLabel_ = customVoiceSpeakerCombo_ = nullptr;
    customVoiceInstructLabel_ = customVoiceInstructEdit_ = nullptr;
    refreshTtsButton_ = applyVoiceButton_ = nullptr;
    ttsStatusLabel_ = ttsStatusValue_ = ttsEffectiveLabel_ = ttsEffectiveValue_ = nullptr;
    voiceEffectsGroup_ = volumeLabel_ = volumeSlider_ = volumeEdit_ = nullptr;
    playbackRateLabel_ = playbackRateSlider_ = playbackRateEdit_ = nullptr;
    playbackRateSupport_ = pitchLabel_ = pitchSlider_ = pitchEdit_ = nullptr;
    pitchSupport_ = expressivenessLabel_ = expressivenessSlider_ = nullptr;
    expressivenessEdit_ = expressivenessHelp_ = previewVoiceButton_ = nullptr;
    restoreVoiceBaselineButton_ = streamingOutputGroup_ = nullptr;
    codecChunkFramesLabel_ = codecChunkFramesEdit_ = codecChunkFramesHelp_ = nullptr;
    playbackPrebufferLabel_ = playbackPrebufferEdit_ = playbackPrebufferHelp_ = nullptr;
    longTextSegmentationGroup_ = nullptr;
    segmentationMinCharsLabel_ = segmentationMinCharsEdit_ = nullptr;
    segmentationMinCharsHelp_ = segmentationTargetCharsLabel_ = nullptr;
    segmentationTargetCharsEdit_ = segmentationTargetCharsHelp_ = nullptr;
    segmentationSoftMaxCharsLabel_ = segmentationSoftMaxCharsEdit_ = nullptr;
    segmentationSoftMaxCharsHelp_ = segmentationTailMergeMaxCharsLabel_ = nullptr;
    segmentationTailMergeMaxCharsEdit_ = segmentationTailMergeMaxCharsHelp_ = nullptr;
    advancedGenerationGroup_ = nullptr;
    temperatureLabel_ = temperatureEdit_ = temperatureHelp_ = nullptr;
    topKLabel_ = topKEdit_ = topKHelp_ = topPLabel_ = topPEdit_ = topPHelp_ = nullptr;
    repetitionPenaltyLabel_ = repetitionPenaltyEdit_ = repetitionPenaltyHelp_ = nullptr;
    seedModeLabel_ = seedModeCombo_ = seedLabel_ = seedEdit_ = seedHelp_ = nullptr;
    subtalkerTemperatureLabel_ = subtalkerTemperatureEdit_ = nullptr;
    subtalkerTemperatureHelp_ = subtalkerTopKLabel_ = subtalkerTopKEdit_ = nullptr;
    subtalkerTopKHelp_ = subtalkerTopPLabel_ = subtalkerTopPEdit_ = nullptr;
    subtalkerTopPHelp_ = nullptr;
    saveButton_ = reloadButton_ = resetButton_ = nullptr;
    controlFont_ = nullptr;
    dialogueModels_.clear();
    desktopMonitorDevices_.clear();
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
        PopulateDesktopMonitors();
        SetWindowTextW(deepSeekApiKeyEdit_, L"");
        UpdateDeepSeekCredentialStatus();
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
    dialogueModels_ = models;
    if (config_.dialogue.provider != ChatProvider::Ollama)
    {
        return;
    }
    PopulateDialogueModels(dialogueModels_);
    std::wstring status = error.empty() ? L"已连接" : L"错误";
    if (!error.empty())
    {
        status += L": ";
        status += error;
    }
    SetWindowTextW(dialogueStatusValue_, status.c_str());
    SetWindowTextW(
        dialogueEffectiveValue_,
        config_.dialogue.ollama.model.c_str());
}

void CharacterTuningWindow::SetTtsModels(
    const std::vector<SupportedTtsModel>& models,
    std::wstring_view error) noexcept
{
    PopulateTtsModels(models);
    if (!error.empty())
    {
        std::wstring message = L"错误: ";
        message += error;
        SetWindowTextW(ttsStatusValue_, message.c_str());
    }
}

void CharacterTuningWindow::SetTtsRuntimeStatus(
    TtsRuntimeStatus status,
    const std::filesystem::path& effectiveModel,
    std::wstring_view diagnostic) noexcept
{
    ttsRuntimeStatus_ = status;
    std::wstring statusValue = StatusText(status);
    if (!diagnostic.empty())
    {
        statusValue += L": ";
        statusValue += diagnostic;
    }
    SetWindowTextW(ttsStatusValue_, statusValue.c_str());
    SetWindowTextW(
        ttsEffectiveValue_,
        effectiveModel.empty() ? L"无" : effectiveModel.filename().c_str());
    UpdateVoiceAvailability();
}

void CharacterTuningWindow::SetTtsValidationError(
    std::wstring_view diagnostic) noexcept
{
    std::wstring statusValue = L"错误: ";
    statusValue += diagnostic;
    SetWindowTextW(ttsStatusValue_, statusValue.c_str());
}

void CharacterTuningWindow::SetPlaybackCapabilities(
    PcmPlayer::Capabilities capabilities) noexcept
{
    playbackCapabilities_ = capabilities;
    UpdateVoiceAvailability();
}

#define SET_CALLBACK(name, member, type) \
    void CharacterTuningWindow::name(type callback) noexcept { member = std::move(callback); }
SET_CALLBACK(SetPlacementChangedCallback, placementChangedCallback_, PlacementChangedCallback)
SET_CALLBACK(SetDesktopChangedCallback, desktopChangedCallback_, DesktopChangedCallback)
SET_CALLBACK(SetMotionChangedCallback, motionChangedCallback_, MotionChangedCallback)
SET_CALLBACK(SetPreviewCallback, previewCallback_, PreviewCallback)
SET_CALLBACK(SetDialogueChangedCallback, dialogueChangedCallback_, DialogueChangedCallback)
SET_CALLBACK(SetProactiveChangedCallback, proactiveChangedCallback_, ProactiveChangedCallback)
SET_CALLBACK(SetReminderChangedCallback, reminderChangedCallback_, ReminderChangedCallback)
SET_CALLBACK(SetVoiceChangedCallback, voiceChangedCallback_, VoiceChangedCallback)
SET_CALLBACK(SetRefreshOllamaCallback, refreshOllamaCallback_, ActionCallback)
SET_CALLBACK(SetRefreshTtsCallback, refreshTtsCallback_, ActionCallback)
SET_CALLBACK(SetApplyVoiceModelCallback, applyVoiceModelCallback_, ActionCallback)
SET_CALLBACK(SetPreviewVoiceCallback, previewVoiceCallback_, ActionCallback)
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
    case WM_GETMINMAXINFO:
    {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
        const unsigned int dpi = GetDpiForWindow(windowHandle_);
        limits->ptMinTrackSize.x = Dip(1040, dpi);
        limits->ptMinTrackSize.y = Dip(1080, dpi);
        return 0;
    }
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
    case WM_DISPLAYCHANGE:
        PopulateDesktopMonitors();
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
        if (id == DialogueProviderComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                dialogueProviderValue_, CB_GETCURSEL, 0, 0));
            if (!updatingControls_ && index >= 0)
            {
                config_.dialogue.provider = index == 1
                    ? ChatProvider::DeepSeek
                    : ChatProvider::Ollama;
                config_.Validate();
                PopulateDialogueModels(dialogueModels_);
                UpdateDialogueControls();
                if (dialogueChangedCallback_)
                {
                    dialogueChangedCallback_(config_.dialogue);
                }
            }
            return 0;
        }
        if (id == DialogueModelComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                dialogueModelCombo_, CB_GETCURSEL, 0, 0));
            if (index >= 0)
            {
                if (config_.dialogue.provider == ChatProvider::DeepSeek)
                {
                    config_.dialogue.deepSeek.model = index == 1
                        ? L"deepseek-v4-pro"
                        : L"deepseek-v4-flash";
                    SetWindowTextW(
                        dialogueEffectiveValue_,
                        config_.dialogue.deepSeek.model.c_str());
                }
                else
                {
                    wchar_t model[512]{};
                    SendMessageW(dialogueModelCombo_, CB_GETLBTEXT, index,
                        reinterpret_cast<LPARAM>(model));
                    config_.dialogue.ollama.model = model;
                    SetWindowTextW(dialogueEffectiveValue_, model);
                }
                if (dialogueChangedCallback_)
                {
                    dialogueChangedCallback_(config_.dialogue);
                }
            }
            return 0;
        }
        if (id == TargetMonitorComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                targetMonitorCombo_, CB_GETCURSEL, 0, 0));
            if (!updatingControls_ && index >= 0
                && static_cast<std::size_t>(index) < desktopMonitorDevices_.size())
            {
                config_.desktop.targetMonitorDevice =
                    desktopMonitorDevices_[static_cast<std::size_t>(index)];
                if (desktopChangedCallback_)
                {
                    desktopChangedCallback_(config_.desktop);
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
                UpdateVoiceAvailability();
                if (voiceChangedCallback_)
                {
                    voiceChangedCallback_(config_.voice);
                }
            }
            return 0;
        }
        if (id == CustomVoiceSpeakerComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                customVoiceSpeakerCombo_, CB_GETCURSEL, 0, 0));
            if (index >= 0)
            {
                wchar_t speaker[128]{};
                SendMessageW(
                    customVoiceSpeakerCombo_,
                    CB_GETLBTEXT,
                    index,
                    reinterpret_cast<LPARAM>(speaker));
                config_.voice.customVoiceSpeaker = speaker;
                NotifyVoiceChanged();
            }
            return 0;
        }
        if (id == SeedModeComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                seedModeCombo_, CB_GETCURSEL, 0, 0));
            if (index >= 0)
            {
                config_.voice.seedMode = index == 0
                    ? VoiceRuntimeConfig::SeedMode::Fixed
                    : VoiceRuntimeConfig::SeedMode::Random;
                UpdateVoiceAvailability();
                NotifyVoiceChanged();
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
            UpdateVoiceAvailability();
            NotifyVoiceChanged();
        }
        else if (id == ProactiveEnabledCheckId)
        {
            config_.proactive.enabled = SendMessageW(
                proactiveEnabledCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            UpdateProactiveAvailability();
            NotifyProactiveChanged();
        }
        else if (id == ProactiveVoiceEnabledCheckId)
        {
            config_.proactive.voiceEnabled = SendMessageW(
                proactiveVoiceEnabledCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            NotifyProactiveChanged();
        }
        else if (id == ProactiveReturnGreetingEnabledCheckId)
        {
            config_.proactive.returnGreetingEnabled = SendMessageW(
                proactiveReturnGreetingEnabledCheck_, BM_GETCHECK, 0, 0)
                == BST_CHECKED;
            NotifyProactiveChanged();
        }
        else if (id == ProactiveQuietHoursCheckId)
        {
            config_.proactive.quietHoursEnabled = SendMessageW(
                proactiveQuietHoursCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            UpdateProactiveAvailability();
            NotifyProactiveChanged();
        }
        else if (id == ReminderVoiceEnabledCheckId)
        {
            config_.reminder.voiceEnabled = SendMessageW(
                reminderVoiceEnabledCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            NotifyReminderChanged();
        }
        else if (id == RefreshOllamaButtonId && refreshOllamaCallback_) refreshOllamaCallback_();
        else if (id == ClearDeepSeekApiKeyButtonId)
        {
            SetWindowTextW(deepSeekApiKeyEdit_, L"");
            if (!DialogueCredentialStore::DeleteDeepSeekApiKey())
            {
                SetWindowTextW(dialogueStatusValue_, L"清除密钥失败");
            }
            else
            {
                UpdateDeepSeekCredentialStatus();
            }
        }
        else if (id == RefreshTtsButtonId && refreshTtsCallback_) refreshTtsCallback_();
        else if (id == ApplyVoiceButtonId && applyVoiceModelCallback_) applyVoiceModelCallback_();
        else if (id == PreviewVoiceButtonId && previewVoiceCallback_) previewVoiceCallback_();
        else if (id == RestoreVoiceBaselineButtonId) RestoreVerifiedVoiceBaseline();
        else if (id == ResumeRuntimeButtonId && resumeRuntimeCallback_) resumeRuntimeCallback_();
        else if (id == SaveButtonId && saveCallback_)
        {
            if (SavePendingDeepSeekCredential())
            {
                saveCallback_();
            }
        }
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
        const_cast<wchar_t*>(L"角色"),
        const_cast<wchar_t*>(L"对话 AI"),
        const_cast<wchar_t*>(L"语音 / TTS")};
    for (int index = 0; index < static_cast<int>(names.size()); ++index)
    {
        tab.pszText = names[static_cast<std::size_t>(index)];
        TabCtrl_InsertItem(tabControl_, index, &tab);
    }

    placementGroup_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"角色位置", BS_GROUPBOX, 0);
    positionXLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"水平位置 X", SS_LEFT, 0);
    positionXSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PositionXSliderId);
    positionXEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, PositionXEditId);
    positionYLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"垂直位置 Y", SS_LEFT, 0);
    positionYSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PositionYSliderId);
    positionYEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, PositionYEditId);
    scaleLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"缩放", SS_LEFT, 0);
    scaleSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, ScaleSliderId);
    scaleEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, ScaleEditId);
    previewGroup_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"表情预览", BS_GROUPBOX, 0);
    idleButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"待机", BS_PUSHBUTTON | WS_TABSTOP, IdleButtonId);
    thinkingButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"思考", BS_PUSHBUTTON | WS_TABSTOP, ThinkingButtonId);
    smileButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"微笑", BS_PUSHBUTTON | WS_TABSTOP, SmileButtonId);
    happyButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"开心", BS_PUSHBUTTON | WS_TABSTOP, HappyButtonId);
    shyButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"害羞", BS_PUSHBUTTON | WS_TABSTOP, ShyButtonId);
    surprisedButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"惊讶", BS_PUSHBUTTON | WS_TABSTOP, SurprisedButtonId);
    resumeRuntimeButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"恢复自动状态", BS_PUSHBUTTON | WS_TABSTOP, ResumeRuntimeButtonId);

    desktopGroup_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"Desktop", BS_GROUPBOX, 0);
    targetMonitorLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"Target Monitor", SS_LEFT, 0);
    targetMonitorCombo_ = CreateControl(
        instance_, windowHandle_, 0, L"COMBOBOX", L"",
        CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
        TargetMonitorComboId);

    motionGroup_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"Motion", BS_GROUPBOX, 0);
    const std::array<const wchar_t*, 3> motionActivityNames{
        L"Idle", L"Thinking", L"Reacting"};
    for (std::size_t index = 0; index < motionActivityGroups_.size(); ++index)
    {
        motionActivityGroups_[index] = CreateControl(
            instance_, windowHandle_, 0, L"BUTTON",
            motionActivityNames[index], BS_GROUPBOX, 0);
    }
    const std::array<const wchar_t*, MotionEditCount> motionLabels{
        L"Horizontal (%)", L"Vertical (%)", L"Scale (%)", L"Period (s)",
        L"Horizontal (%)", L"Vertical (%)", L"Scale (%)", L"Period (s)",
        L"Lift (%)", L"Scale (%)", L"Duration (s)"};
    for (std::size_t index = 0; index < motionLabels_.size(); ++index)
    {
        motionLabels_[index] = CreateControl(
            instance_, windowHandle_, 0, L"STATIC", motionLabels[index], SS_LEFT, 0);
        motionEdits_[index] = CreateControl(
            instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
            ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP,
            MotionEditFirstId + static_cast<int>(index));
    }

    dialogueProviderLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"对话引擎：", SS_LEFT, 0);
    dialogueProviderValue_ = CreateControl(
        instance_, windowHandle_, 0, L"COMBOBOX", L"",
        CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP,
        DialogueProviderComboId);
    SendMessageW(
        dialogueProviderValue_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(L"本地 Ollama"));
    SendMessageW(
        dialogueProviderValue_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(L"DeepSeek API"));
    dialogueEndpointLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"服务地址：", SS_LEFT, 0);
    dialogueEndpointValue_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | ES_READONLY, 0);
    deepSeekApiKeyLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"API 密钥：", SS_LEFT, 0);
    deepSeekApiKeyEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_LEFT | ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP,
        DeepSeekApiKeyEditId);
    clearDeepSeekApiKeyButton_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"清除密钥",
        BS_PUSHBUTTON | WS_TABSTOP, ClearDeepSeekApiKeyButtonId);
    dialogueModelLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"对话模型：", SS_LEFT, 0);
    dialogueModelCombo_ = CreateControl(instance_, windowHandle_, 0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, DialogueModelComboId);
    refreshOllamaButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"刷新本地模型", BS_PUSHBUTTON | WS_TABSTOP, RefreshOllamaButtonId);
    dialogueStatusLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"状态：", SS_LEFT, 0);
    dialogueStatusValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"未检查", SS_LEFT, 0);
    dialogueEffectiveLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"当前对话模型：", SS_LEFT, 0);
    dialogueEffectiveValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"", SS_LEFT, 0);

    proactiveGroup_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"主动陪伴", BS_GROUPBOX, 0);
    proactiveEnabledCheck_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"启用主动陪伴",
        BS_AUTOCHECKBOX | WS_TABSTOP, ProactiveEnabledCheckId);
    proactiveReturnGreetingEnabledCheck_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"回来后主动打招呼",
        BS_AUTOCHECKBOX | WS_TABSTOP,
        ProactiveReturnGreetingEnabledCheckId);
    proactiveVoiceEnabledCheck_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"主动消息语音",
        BS_AUTOCHECKBOX | WS_TABSTOP, ProactiveVoiceEnabledCheckId);
    proactiveIdleLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"空闲多久后：", SS_LEFT, 0);
    proactiveIdleEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP,
        ProactiveIdleEditId);
    proactiveIdleUnit_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"分钟", SS_LEFT, 0);
    proactiveCooldownLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"主动消息冷却：", SS_LEFT, 0);
    proactiveCooldownEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP,
        ProactiveCooldownEditId);
    proactiveCooldownUnit_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"分钟", SS_LEFT, 0);
    proactiveMaxPerDayLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"每日最多：", SS_LEFT, 0);
    proactiveMaxPerDayEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP,
        ProactiveMaxPerDayEditId);
    proactiveMaxPerDayUnit_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"次", SS_LEFT, 0);
    proactiveQuietHoursCheck_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"安静时段",
        BS_AUTOCHECKBOX | WS_TABSTOP, ProactiveQuietHoursCheckId);
    proactiveQuietStartLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"开始：", SS_LEFT, 0);
    proactiveQuietStartEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP,
        ProactiveQuietStartEditId);
    proactiveQuietEndLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"结束：", SS_LEFT, 0);
    proactiveQuietEndEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP,
        ProactiveQuietEndEditId);
    reminderGroup_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"提醒", BS_GROUPBOX, 0);
    reminderVoiceEnabledCheck_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"提醒语音",
        BS_AUTOCHECKBOX | WS_TABSTOP, ReminderVoiceEnabledCheckId);

    voiceSetupGroup_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"语音模型", BS_GROUPBOX, 0);
    ttsEnabledCheck_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"启用语音", BS_AUTOCHECKBOX | WS_TABSTOP, TtsEnabledCheckId);
    ttsEngineLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"语音引擎：", SS_LEFT, 0);
    ttsEngineValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Qwen3-TTS", SS_LEFT, 0);
    ttsModelLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"语音模型：", SS_LEFT, 0);
    ttsModelCombo_ = CreateControl(instance_, windowHandle_, 0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, TtsModelComboId);
    ttsSelectedLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"已选择模型：", SS_LEFT, 0);
    ttsSelectedValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"", SS_LEFT, 0);
    voiceProfileLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"音色：", SS_LEFT, 0);
    voiceProfileCombo_ = CreateControl(instance_, windowHandle_, 0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, VoiceProfileComboId);
    customVoiceSpeakerLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"预置声线：", SS_LEFT, 0);
    customVoiceSpeakerCombo_ = CreateControl(instance_, windowHandle_, 0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, CustomVoiceSpeakerComboId);
    customVoiceInstructLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"风格指令：", SS_LEFT, 0);
    customVoiceInstructEdit_ = CreateControl(
        instance_,
        windowHandle_,
        WS_EX_CLIENTEDGE,
        L"EDIT",
        L"",
        ES_LEFT | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN
            | WS_VSCROLL | WS_TABSTOP,
        CustomVoiceInstructEditId);
    SendMessageW(customVoiceInstructEdit_, EM_SETLIMITTEXT, 4096, 0);
    refreshTtsButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"刷新模型", BS_PUSHBUTTON | WS_TABSTOP, RefreshTtsButtonId);
    applyVoiceButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"应用语音模型", BS_PUSHBUTTON | WS_TABSTOP, ApplyVoiceButtonId);
    ttsStatusLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"状态：", SS_LEFT, 0);
    ttsStatusValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"未启动", SS_LEFT, 0);
    ttsEffectiveLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"当前运行模型：", SS_LEFT, 0);
    ttsEffectiveValue_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"无", SS_LEFT, 0);

    voiceEffectsGroup_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"声音效果", BS_GROUPBOX, 0);
    volumeLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"音量（%）", SS_LEFT, 0);
    volumeSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, VolumeSliderId);
    volumeEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, VolumeEditId);
    playbackRateLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"语速（x）", SS_LEFT, 0);
    playbackRateSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PlaybackRateSliderId);
    playbackRateEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, PlaybackRateEditId);
    playbackRateSupport_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"不支持", SS_LEFT, 0);
    pitchLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"音调（半音）", SS_LEFT, 0);
    pitchSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PitchSliderId);
    pitchEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, PitchEditId);
    pitchSupport_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"不支持", SS_LEFT, 0);
    expressivenessLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"表现力", SS_LEFT, 0);
    expressivenessSlider_ = CreateControl(instance_, windowHandle_, 0, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, ExpressivenessSliderId);
    expressivenessEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, ExpressivenessEditId);
    expressivenessHelp_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"低值更稳定、克制；高值变化更多、随机性更强。建议 0.60～1.20。", SS_LEFT, 0);
    previewVoiceButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"试听当前设置", BS_PUSHBUTTON | WS_TABSTOP, PreviewVoiceButtonId);
    restoreVoiceBaselineButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"恢复已验收基线", BS_PUSHBUTTON | WS_TABSTOP, RestoreVoiceBaselineButtonId);

    streamingOutputGroup_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"流式输出", BS_GROUPBOX, 0);
    codecChunkFramesLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Codec Chunk Frames", SS_LEFT, 0);
    codecChunkFramesEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, CodecChunkFramesEditId);
    codecChunkFramesHelp_ = CreateControl(
        instance_,
        windowHandle_,
        0,
        L"STATIC",
        L"Streaming Codec 每次累计解码的 codec frame 数。\r\n"
        L"较小首包更快；较大通常更抗生成抖动，但可能增加首包延迟。\r\n"
        L"建议先尝试 8～12。",
        SS_LEFT,
        0);
    playbackPrebufferLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"播放预缓冲 (ms)", SS_LEFT, 0);
    playbackPrebufferEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, PlaybackPrebufferEditId);
    playbackPrebufferHelp_ = CreateControl(
        instance_,
        windowHandle_,
        0,
        L"STATIC",
        L"开始播放前累计的 PCM 时长。\r\n"
        L"增加可提高对生成抖动的容忍度，但会增加首次开口延迟。\r\n"
        L"0 = 关闭预缓冲。\r\n"
        L"Codec Chunk Frames=12 时建议测试 1200～1600 ms。",
        SS_LEFT,
        0);

    longTextSegmentationGroup_ = CreateControl(
        instance_, windowHandle_, 0, L"BUTTON", L"长文本分段", BS_GROUPBOX, 0);
    segmentationMinCharsLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"最小分段字数", SS_LEFT, 0);
    segmentationMinCharsEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP,
        SegmentationMinCharsEditId);
    segmentationMinCharsHelp_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC",
        L"达到该长度后开始优先寻找自然分段边界。", SS_LEFT, 0);
    segmentationTargetCharsLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"目标分段字数", SS_LEFT, 0);
    segmentationTargetCharsEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP,
        SegmentationTargetCharsEditId);
    segmentationTargetCharsHelp_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC",
        L"最希望形成的单段长度。", SS_LEFT, 0);
    segmentationSoftMaxCharsLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"软最大字数", SS_LEFT, 0);
    segmentationSoftMaxCharsEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP,
        SegmentationSoftMaxCharsEditId);
    segmentationSoftMaxCharsHelp_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC",
        L"超过目标后继续寻找边界，但通常不希望超过该长度。", SS_LEFT, 0);
    segmentationTailMergeMaxCharsLabel_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC", L"短尾合并最大字数", SS_LEFT, 0);
    segmentationTailMergeMaxCharsEdit_ = CreateControl(
        instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP,
        SegmentationTailMergeMaxCharsEditId);
    segmentationTailMergeMaxCharsHelp_ = CreateControl(
        instance_, windowHandle_, 0, L"STATIC",
        L"最后剩余很短时，允许与上一段合并后的最大长度。", SS_LEFT, 0);

    advancedGenerationGroup_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"Sampling", BS_GROUPBOX, 0);
    temperatureLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Temperature", SS_LEFT, 0);
    temperatureEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, TemperatureEditId);
    temperatureHelp_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"控制生成随机性，并与“表现力”双向同步。", SS_LEFT, 0);
    topKLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Top-K", SS_LEFT, 0);
    topKEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, TopKEditId);
    topKHelp_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"每步只从概率最高的 K 个候选中采样。", SS_LEFT, 0);
    topPLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Top-P", SS_LEFT, 0);
    topPEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, TopPEditId);
    topPHelp_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"限制累计概率候选范围。", SS_LEFT, 0);
    repetitionPenaltyLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"重复抑制", SS_LEFT, 0);
    repetitionPenaltyEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, RepetitionPenaltyEditId);
    repetitionPenaltyHelp_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"较高值会更强地抑制重复。", SS_LEFT, 0);
    seedModeLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Seed Mode", SS_LEFT, 0);
    seedModeCombo_ = CreateControl(instance_, windowHandle_, 0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, SeedModeComboId);
    seedLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Fixed Seed", SS_LEFT, 0);
    seedEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, SeedEditId);
    seedHelp_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Random 时每次 Speak 解析一次新 seed。", SS_LEFT, 0);
    subtalkerTemperatureLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Subtalker Temp", SS_LEFT, 0);
    subtalkerTemperatureEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, SubtalkerTemperatureEditId);
    subtalkerTemperatureHelp_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Code Predictor 采样温度。", SS_LEFT, 0);
    subtalkerTopKLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Subtalker Top-K", SS_LEFT, 0);
    subtalkerTopKEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, SubtalkerTopKEditId);
    subtalkerTopKHelp_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Code Predictor Top-K。", SS_LEFT, 0);
    subtalkerTopPLabel_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Subtalker Top-P", SS_LEFT, 0);
    subtalkerTopPEdit_ = CreateControl(instance_, windowHandle_, WS_EX_CLIENTEDGE, L"EDIT", L"", ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, SubtalkerTopPEditId);
    subtalkerTopPHelp_ = CreateControl(instance_, windowHandle_, 0, L"STATIC", L"Code Predictor Top-P。", SS_LEFT, 0);

    saveButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"保存", BS_PUSHBUTTON | WS_TABSTOP, SaveButtonId);
    reloadButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"重新加载", BS_PUSHBUTTON | WS_TABSTOP, ReloadButtonId);
    resetButton_ = CreateControl(instance_, windowHandle_, 0, L"BUTTON", L"恢复默认", BS_PUSHBUTTON | WS_TABSTOP, ResetButtonId);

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
    SendMessageW(volumeSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 150));
    SendMessageW(volumeSlider_, TBM_SETTICFREQ, 10, 0);
    SendMessageW(playbackRateSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(75, 125));
    SendMessageW(playbackRateSlider_, TBM_SETTICFREQ, 5, 0);
    SendMessageW(pitchSlider_, TBM_SETRANGEMIN, TRUE, -40);
    SendMessageW(pitchSlider_, TBM_SETRANGEMAX, TRUE, 40);
    SendMessageW(pitchSlider_, TBM_SETTICFREQ, 10, 0);
    SendMessageW(expressivenessSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(10, 200));
    SendMessageW(expressivenessSlider_, TBM_SETTICFREQ, 10, 0);
    SendMessageW(seedModeCombo_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(L"Fixed"));
    SendMessageW(seedModeCombo_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(L"Random"));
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
    const int desktopTop = previewTop + Dip(155, dpi) + gap;
    MoveWindow(desktopGroup_, left, desktopTop, pageWidth, Dip(75, dpi), TRUE);
    const int desktopInnerTop = desktopTop + Dip(25, dpi);
    const int desktopLabelWidth = Dip(110, dpi);
    MoveWindow(targetMonitorLabel_, innerLeft, desktopInnerTop + Dip(5, dpi),
        desktopLabelWidth, row, TRUE);
    MoveWindow(targetMonitorCombo_, innerLeft + desktopLabelWidth,
        desktopInnerTop, innerWidth - desktopLabelWidth, Dip(220, dpi), TRUE);
    const int motionTop = desktopTop + Dip(75, dpi) + gap;
    const int motionHeight = Dip(205, dpi);
    MoveWindow(motionGroup_, left, motionTop, pageWidth, motionHeight, TRUE);
    const int motionInnerLeft = left + Dip(14, dpi);
    const int motionInnerTop = motionTop + Dip(23, dpi);
    const int motionInnerWidth = pageWidth - Dip(28, dpi);
    const int motionColumnWidth = (motionInnerWidth - gap * 2) / 3;
    const int motionLabelWidth = Dip(105, dpi);
    const int motionEditWidth = Dip(70, dpi);
    const std::array<int, 3> motionStarts{0, 4, 8};
    const std::array<int, 3> motionCounts{4, 4, 3};
    for (std::size_t column = 0; column < motionActivityGroups_.size(); ++column)
    {
        const int columnLeft =
            motionInnerLeft + static_cast<int>(column) * (motionColumnWidth + gap);
        MoveWindow(
            motionActivityGroups_[column],
            columnLeft,
            motionInnerTop,
            motionColumnWidth,
            motionHeight - Dip(36, dpi),
            TRUE);
        for (int rowIndex = 0; rowIndex < motionCounts[column]; ++rowIndex)
        {
            const int itemIndex = motionStarts[column] + rowIndex;
            const int itemTop = motionInnerTop + Dip(25, dpi)
                + rowIndex * (row + gap);
            MoveWindow(
                motionLabels_[static_cast<std::size_t>(itemIndex)],
                columnLeft + Dip(12, dpi),
                itemTop + Dip(5, dpi),
                motionLabelWidth,
                row,
                TRUE);
            MoveWindow(
                motionEdits_[static_cast<std::size_t>(itemIndex)],
                columnLeft + motionColumnWidth - Dip(12, dpi) - motionEditWidth,
                itemTop + Dip(2, dpi),
                motionEditWidth,
                row - Dip(3, dpi),
                TRUE);
        }
    }

    const int fieldLabel = Dip(145, dpi);
    const int fieldLeft = left + fieldLabel;
    const int fieldWidth = pageWidth - fieldLabel;
    auto placePair = [&](HWND label, HWND value, int y, int valueHeight = 0)
    {
        MoveWindow(label, left, y + Dip(5, dpi), fieldLabel - gap, row, TRUE);
        MoveWindow(value, fieldLeft, y, fieldWidth, valueHeight == 0 ? row : valueHeight, TRUE);
    };
    placePair(
        dialogueProviderLabel_, dialogueProviderValue_, top, Dip(120, dpi));
    placePair(dialogueEndpointLabel_, dialogueEndpointValue_, top + (row + gap));
    MoveWindow(
        deepSeekApiKeyLabel_, left, top + (row + gap) + Dip(5, dpi),
        fieldLabel - gap, row, TRUE);
    const int clearKeyButtonWidth = Dip(110, dpi);
    MoveWindow(
        deepSeekApiKeyEdit_, fieldLeft, top + (row + gap),
        fieldWidth - clearKeyButtonWidth - gap, row, TRUE);
    MoveWindow(
        clearDeepSeekApiKeyButton_,
        fieldLeft + fieldWidth - clearKeyButtonWidth,
        top + (row + gap), clearKeyButtonWidth, row, TRUE);
    placePair(dialogueModelLabel_, dialogueModelCombo_, top + (row + gap) * 2, Dip(180, dpi));
    MoveWindow(refreshOllamaButton_, fieldLeft, top + (row + gap) * 3, Dip(140, dpi), buttonHeight, TRUE);
    placePair(dialogueStatusLabel_, dialogueStatusValue_, top + (row + gap) * 4);
    placePair(dialogueEffectiveLabel_, dialogueEffectiveValue_, top + (row + gap) * 5);

    const int proactiveTop = top + (row + gap) * 7;
    const int proactiveHeight = Dip(286, dpi);
    MoveWindow(
        proactiveGroup_, left, proactiveTop, pageWidth, proactiveHeight, TRUE);
    const int proactiveLeft = left + Dip(14, dpi);
    const int proactiveInnerTop = proactiveTop + Dip(25, dpi);
    const int proactiveLabelWidth = Dip(170, dpi);
    const int proactiveEditWidth = Dip(72, dpi);
    const int proactiveUnitWidth = Dip(50, dpi);
    MoveWindow(
        proactiveEnabledCheck_, proactiveLeft, proactiveInnerTop,
        Dip(180, dpi), row, TRUE);
    MoveWindow(
        proactiveReturnGreetingEnabledCheck_, proactiveLeft,
        proactiveInnerTop + (row + gap), Dip(180, dpi), row, TRUE);
    MoveWindow(
        proactiveVoiceEnabledCheck_, proactiveLeft,
        proactiveInnerTop + (row + gap) * 2, Dip(180, dpi), row, TRUE);
    auto placeProactiveValue = [&](HWND label, HWND edit, HWND unit, int y)
    {
        MoveWindow(label, proactiveLeft, y + Dip(5, dpi), proactiveLabelWidth, row, TRUE);
        MoveWindow(
            edit, proactiveLeft + proactiveLabelWidth, y + Dip(2, dpi),
            proactiveEditWidth, row - Dip(3, dpi), TRUE);
        MoveWindow(
            unit,
            proactiveLeft + proactiveLabelWidth + proactiveEditWidth + gap,
            y + Dip(5, dpi), proactiveUnitWidth, row, TRUE);
    };
    placeProactiveValue(
        proactiveIdleLabel_, proactiveIdleEdit_, proactiveIdleUnit_,
        proactiveInnerTop + (row + gap) * 3);
    placeProactiveValue(
        proactiveCooldownLabel_, proactiveCooldownEdit_, proactiveCooldownUnit_,
        proactiveInnerTop + (row + gap) * 4);
    placeProactiveValue(
        proactiveMaxPerDayLabel_, proactiveMaxPerDayEdit_, proactiveMaxPerDayUnit_,
        proactiveInnerTop + (row + gap) * 5);
    const int quietTop = proactiveInnerTop + (row + gap) * 6;
    MoveWindow(proactiveQuietHoursCheck_, proactiveLeft, quietTop, Dip(140, dpi), row, TRUE);
    const int quietFieldsLeft = proactiveLeft + Dip(150, dpi);
    MoveWindow(proactiveQuietStartLabel_, quietFieldsLeft, quietTop + Dip(5, dpi), Dip(55, dpi), row, TRUE);
    MoveWindow(proactiveQuietStartEdit_, quietFieldsLeft + Dip(55, dpi), quietTop + Dip(2, dpi),
        proactiveEditWidth, row - Dip(3, dpi), TRUE);
    MoveWindow(proactiveQuietEndLabel_, quietFieldsLeft + Dip(150, dpi), quietTop + Dip(5, dpi), Dip(55, dpi), row, TRUE);
    MoveWindow(proactiveQuietEndEdit_, quietFieldsLeft + Dip(205, dpi), quietTop + Dip(2, dpi),
        proactiveEditWidth, row - Dip(3, dpi), TRUE);
    const int reminderTop = proactiveTop + proactiveHeight + gap;
    MoveWindow(reminderGroup_, left, reminderTop, pageWidth, Dip(62, dpi), TRUE);
    MoveWindow(
        reminderVoiceEnabledCheck_, left + Dip(14, dpi), reminderTop + Dip(24, dpi),
        Dip(180, dpi), row, TRUE);

    const int setupHeight = Dip(330, dpi);
    MoveWindow(voiceSetupGroup_, left, top, pageWidth, setupHeight, TRUE);
    const int setupInnerLeft = left + Dip(14, dpi);
    const int setupInnerTop = top + Dip(24, dpi);
    const int setupInnerWidth = pageWidth - Dip(28, dpi);
    const int setupColumnGap = Dip(24, dpi);
    const int setupLeftWidth = (setupInnerWidth - setupColumnGap) * 2 / 3;
    const int setupRightLeft = setupInnerLeft + setupLeftWidth + setupColumnGap;
    const int compactGap = Dip(3, dpi);
    const int setupLabelWidth = Dip(100, dpi);
    const int setupValueLeft = setupInnerLeft + setupLabelWidth;
    const int setupValueWidth = setupLeftWidth - setupLabelWidth;
    auto placeSetupPair = [&](HWND label, HWND value, int y, int valueHeight = 0)
    {
        MoveWindow(label, setupInnerLeft, y + Dip(5, dpi), setupLabelWidth - gap, row, TRUE);
        MoveWindow(value, setupValueLeft, y, setupValueWidth,
            valueHeight == 0 ? row : valueHeight, TRUE);
    };
    MoveWindow(ttsEnabledCheck_, setupInnerLeft, setupInnerTop, Dip(130, dpi), row, TRUE);
    placeSetupPair(ttsEngineLabel_, ttsEngineValue_, setupInnerTop + (row + compactGap));
    placeSetupPair(ttsModelLabel_, ttsModelCombo_, setupInnerTop + (row + compactGap) * 2, Dip(170, dpi));
    placeSetupPair(ttsSelectedLabel_, ttsSelectedValue_, setupInnerTop + (row + compactGap) * 3);
    placeSetupPair(voiceProfileLabel_, voiceProfileCombo_, setupInnerTop + (row + compactGap) * 4, Dip(140, dpi));
    placeSetupPair(customVoiceSpeakerLabel_, customVoiceSpeakerCombo_,
        setupInnerTop + (row + compactGap) * 5, Dip(180, dpi));
    placeSetupPair(customVoiceInstructLabel_, customVoiceInstructEdit_,
        setupInnerTop + (row + compactGap) * 6, Dip(56, dpi));
    const int setupButtonsTop =
        setupInnerTop + (row + compactGap) * 6 + Dip(64, dpi);
    MoveWindow(refreshTtsButton_, setupInnerLeft, setupButtonsTop, Dip(115, dpi), buttonHeight, TRUE);
    MoveWindow(applyVoiceButton_, setupInnerLeft + Dip(123, dpi), setupButtonsTop, Dip(145, dpi), buttonHeight, TRUE);
    MoveWindow(ttsStatusLabel_, setupRightLeft, setupInnerTop, Dip(95, dpi), row, TRUE);
    MoveWindow(ttsStatusValue_, setupRightLeft, setupInnerTop + row,
        setupInnerWidth - setupLeftWidth - setupColumnGap, Dip(58, dpi), TRUE);
    MoveWindow(ttsEffectiveLabel_, setupRightLeft,
        setupInnerTop + Dip(94, dpi), Dip(130, dpi), row, TRUE);
    MoveWindow(ttsEffectiveValue_, setupRightLeft,
        setupInnerTop + Dip(122, dpi),
        setupInnerWidth - setupLeftWidth - setupColumnGap, Dip(50, dpi), TRUE);

    const int lowerTop = top + setupHeight + gap;
    const int lowerHeight = std::max(
        Dip(300, dpi),
        footerTop - margin - lowerTop - gap);
    const int lowerColumnWidth = (pageWidth - gap) / 2;
    const int advancedLeft = left + lowerColumnWidth + gap;
    const int segmentationHeight = Dip(178, dpi);
    const int upperLowerHeight = std::max(
        Dip(413, dpi),
        lowerHeight - segmentationHeight - gap);
    const int voiceEffectsHeight = Dip(265, dpi);
    MoveWindow(voiceEffectsGroup_, left, lowerTop, lowerColumnWidth, voiceEffectsHeight, TRUE);
    const int streamingTop = lowerTop + voiceEffectsHeight + gap;
    MoveWindow(streamingOutputGroup_, left, streamingTop, lowerColumnWidth,
        std::max(1, upperLowerHeight - voiceEffectsHeight - gap), TRUE);
    MoveWindow(advancedGenerationGroup_, advancedLeft, lowerTop,
        pageWidth - lowerColumnWidth - gap, upperLowerHeight, TRUE);
    const int segmentationTop = lowerTop + upperLowerHeight + gap;
    MoveWindow(longTextSegmentationGroup_, left, segmentationTop,
        pageWidth, segmentationHeight, TRUE);

    const int effectLeft = left + Dip(14, dpi);
    const int effectTop = lowerTop + Dip(27, dpi);
    const int effectWidth = lowerColumnWidth - Dip(28, dpi);
    const int effectLabelWidth = Dip(88, dpi);
    const int effectEditWidth = Dip(56, dpi);
    const int supportWidth = Dip(48, dpi);
    const int effectSliderLeft = effectLeft + effectLabelWidth;
    const int effectEditLeft = effectLeft + effectWidth - effectEditWidth;
    auto placeEffect = [&](HWND label, HWND slider, HWND edit, HWND support, int y)
    {
        const int sliderRight = support == nullptr
            ? effectEditLeft - gap
            : effectEditLeft - supportWidth - gap;
        MoveWindow(label, effectLeft, y + Dip(5, dpi), effectLabelWidth - gap, row, TRUE);
        MoveWindow(slider, effectSliderLeft, y,
            std::max(1, sliderRight - effectSliderLeft), row, TRUE);
        if (support != nullptr)
        {
            MoveWindow(support, sliderRight, y + Dip(5, dpi), supportWidth, row, TRUE);
        }
        MoveWindow(edit, effectEditLeft, y + Dip(2, dpi), effectEditWidth, row - Dip(3, dpi), TRUE);
    };
    placeEffect(volumeLabel_, volumeSlider_, volumeEdit_, nullptr, effectTop);
    placeEffect(playbackRateLabel_, playbackRateSlider_, playbackRateEdit_,
        playbackRateSupport_, effectTop + (row + gap));
    placeEffect(pitchLabel_, pitchSlider_, pitchEdit_, pitchSupport_,
        effectTop + (row + gap) * 2);
    placeEffect(expressivenessLabel_, expressivenessSlider_, expressivenessEdit_, nullptr,
        effectTop + (row + gap) * 3);
    MoveWindow(expressivenessHelp_, effectLeft, effectTop + (row + gap) * 4,
        effectWidth, Dip(38, dpi), TRUE);
    const int effectButtonsTop = effectTop + (row + gap) * 5 + Dip(12, dpi);
    const int effectButtonWidth = (effectWidth - gap) / 2;
    MoveWindow(previewVoiceButton_, effectLeft, effectButtonsTop,
        effectButtonWidth, buttonHeight, TRUE);
    MoveWindow(restoreVoiceBaselineButton_, effectLeft + effectButtonWidth + gap,
        effectButtonsTop, effectWidth - effectButtonWidth - gap, buttonHeight, TRUE);

    const int streamingInnerLeft = left + Dip(14, dpi);
    const int streamingInnerTop = streamingTop + Dip(25, dpi);
    const int streamingColumnGap = gap;
    const int streamingColumnWidth = (effectWidth - streamingColumnGap) / 2;
    const int streamingRightLeft =
        streamingInnerLeft + streamingColumnWidth + streamingColumnGap;
    const int streamingLabelWidth = Dip(150, dpi);
    MoveWindow(codecChunkFramesLabel_, streamingInnerLeft,
        streamingInnerTop + Dip(5, dpi), streamingLabelWidth, row, TRUE);
    MoveWindow(codecChunkFramesEdit_, streamingInnerLeft + streamingLabelWidth,
        streamingInnerTop + Dip(2, dpi), Dip(64, dpi), row - Dip(3, dpi), TRUE);
    MoveWindow(codecChunkFramesHelp_, streamingInnerLeft,
        streamingInnerTop + row + Dip(2, dpi), streamingColumnWidth, Dip(88, dpi), TRUE);
    MoveWindow(playbackPrebufferLabel_, streamingRightLeft,
        streamingInnerTop + Dip(5, dpi), streamingLabelWidth, row, TRUE);
    MoveWindow(playbackPrebufferEdit_, streamingRightLeft + streamingLabelWidth,
        streamingInnerTop + Dip(2, dpi), Dip(64, dpi), row - Dip(3, dpi), TRUE);
    MoveWindow(playbackPrebufferHelp_, streamingRightLeft,
        streamingInnerTop + row + Dip(2, dpi), streamingColumnWidth, Dip(88, dpi), TRUE);

    const int segmentationInnerLeft = left + Dip(14, dpi);
    const int segmentationInnerTop = segmentationTop + Dip(25, dpi);
    const int segmentationLabelWidth = Dip(170, dpi);
    const int segmentationEditWidth = Dip(64, dpi);
    const int segmentationHelpLeft = segmentationInnerLeft
        + segmentationLabelWidth + segmentationEditWidth + gap;
    const int segmentationHelpWidth = pageWidth - Dip(28, dpi)
        - segmentationLabelWidth - segmentationEditWidth - gap;
    auto placeSegmentation = [&](HWND label, HWND edit, HWND help, int y)
    {
        MoveWindow(label, segmentationInnerLeft, y + Dip(5, dpi),
            segmentationLabelWidth, row, TRUE);
        MoveWindow(edit, segmentationInnerLeft + segmentationLabelWidth,
            y + Dip(2, dpi), segmentationEditWidth, row - Dip(3, dpi), TRUE);
        MoveWindow(help, segmentationHelpLeft, y + Dip(5, dpi),
            std::max(1, segmentationHelpWidth), row, TRUE);
    };
    placeSegmentation(
        segmentationMinCharsLabel_,
        segmentationMinCharsEdit_,
        segmentationMinCharsHelp_,
        segmentationInnerTop);
    placeSegmentation(
        segmentationTargetCharsLabel_,
        segmentationTargetCharsEdit_,
        segmentationTargetCharsHelp_,
        segmentationInnerTop + (row + gap));
    placeSegmentation(
        segmentationSoftMaxCharsLabel_,
        segmentationSoftMaxCharsEdit_,
        segmentationSoftMaxCharsHelp_,
        segmentationInnerTop + (row + gap) * 2);
    placeSegmentation(
        segmentationTailMergeMaxCharsLabel_,
        segmentationTailMergeMaxCharsEdit_,
        segmentationTailMergeMaxCharsHelp_,
        segmentationInnerTop + (row + gap) * 3);

    const int advancedInnerLeft = advancedLeft + Dip(14, dpi);
    const int advancedTop = lowerTop + Dip(27, dpi);
    const int advancedWidth = pageWidth - lowerColumnWidth - gap - Dip(28, dpi);
    const int advancedLabelWidth = Dip(120, dpi);
    const int advancedEditWidth = Dip(72, dpi);
    auto placeAdvanced = [&](HWND label, HWND edit, HWND help, int y)
    {
        MoveWindow(label, advancedInnerLeft, y + Dip(5, dpi), advancedLabelWidth, row, TRUE);
        MoveWindow(edit, advancedInnerLeft + advancedLabelWidth, y + Dip(2, dpi),
            advancedEditWidth, row - Dip(3, dpi), TRUE);
        MoveWindow(help, advancedInnerLeft + advancedLabelWidth + advancedEditWidth + gap,
            y + Dip(5, dpi),
            std::max(1, advancedWidth - advancedLabelWidth - advancedEditWidth - gap),
            row, TRUE);
    };
    const int seedModeTop = advancedTop;
    MoveWindow(seedModeLabel_, advancedInnerLeft, seedModeTop + Dip(5, dpi),
        advancedLabelWidth, row, TRUE);
    MoveWindow(seedModeCombo_, advancedInnerLeft + advancedLabelWidth, seedModeTop,
        Dip(90, dpi), Dip(100, dpi), TRUE);
    placeAdvanced(seedLabel_, seedEdit_, seedHelp_, advancedTop + (row + gap));
    placeAdvanced(temperatureLabel_, temperatureEdit_, temperatureHelp_,
        advancedTop + (row + gap) * 2);
    placeAdvanced(topKLabel_, topKEdit_, topKHelp_, advancedTop + (row + gap) * 3);
    placeAdvanced(topPLabel_, topPEdit_, topPHelp_, advancedTop + (row + gap) * 4);
    placeAdvanced(repetitionPenaltyLabel_, repetitionPenaltyEdit_, repetitionPenaltyHelp_,
        advancedTop + (row + gap) * 5);
    placeAdvanced(
        subtalkerTemperatureLabel_,
        subtalkerTemperatureEdit_,
        subtalkerTemperatureHelp_,
        advancedTop + (row + gap) * 6);
    placeAdvanced(
        subtalkerTopKLabel_,
        subtalkerTopKEdit_,
        subtalkerTopKHelp_,
        advancedTop + (row + gap) * 7);
    placeAdvanced(
        subtalkerTopPLabel_,
        subtalkerTopPEdit_,
        subtalkerTopPHelp_,
        advancedTop + (row + gap) * 8);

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
    PopulateDesktopMonitors();
    UpdateMotionTuningControls();
    SendMessageW(
        dialogueProviderValue_,
        CB_SETCURSEL,
        config_.dialogue.provider == ChatProvider::DeepSeek ? 1 : 0,
        0);
    SetWindowTextW(
        dialogueEndpointValue_,
        config_.dialogue.ollama.endpoint.c_str());
    SetWindowTextW(deepSeekApiKeyEdit_, L"");
    PopulateDialogueModels(dialogueModels_);
    SetWindowTextW(
        dialogueEffectiveValue_,
        config_.dialogue.provider == ChatProvider::DeepSeek
            ? config_.dialogue.deepSeek.model.c_str()
            : config_.dialogue.ollama.model.c_str());
    UpdateDeepSeekCredentialStatus();
    UpdateProactiveControls();
    SendMessageW(
        reminderVoiceEnabledCheck_,
        BM_SETCHECK,
        config_.reminder.voiceEnabled ? BST_CHECKED : BST_UNCHECKED,
        0);
    SendMessageW(ttsEnabledCheck_, BM_SETCHECK,
        config_.voice.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SetWindowTextW(ttsEngineValue_, config_.voice.engine.c_str());
    UpdateVoiceSelectionText();
    PopulateTtsModels(ttsModels_);
    SendMessageW(voiceProfileCombo_, CB_RESETCONTENT, 0, 0);
    SendMessageW(voiceProfileCombo_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(config_.voice.voiceProfile.displayName.c_str()));
    SendMessageW(voiceProfileCombo_, CB_SETCURSEL, 0, 0);
    UpdateVoiceTuningControls();
    updatingControls_ = false;
    UpdateProactiveAvailability();
    UpdateVoiceAvailability();
    UpdatePageVisibility();
}

void CharacterTuningWindow::UpdateDialogueControls() noexcept
{
    const bool dialoguePageVisible = tabControl_ != nullptr
        && TabCtrl_GetCurSel(tabControl_) == 1;
    const bool deepSeek =
        config_.dialogue.provider == ChatProvider::DeepSeek;
    ShowControls(
        {dialogueEndpointLabel_, dialogueEndpointValue_, refreshOllamaButton_},
        dialoguePageVisible && !deepSeek);
    ShowControls(
        {deepSeekApiKeyLabel_, deepSeekApiKeyEdit_,
         clearDeepSeekApiKeyButton_},
        dialoguePageVisible && deepSeek);
    SetWindowTextW(
        dialogueStatusLabel_,
        deepSeek ? L"密钥状态：" : L"状态：");
    if (deepSeek)
    {
        UpdateDeepSeekCredentialStatus();
    }
    else
    {
        SetWindowTextW(dialogueStatusValue_, L"未检查");
    }
    SetWindowTextW(
        dialogueEffectiveValue_,
        deepSeek
            ? config_.dialogue.deepSeek.model.c_str()
            : config_.dialogue.ollama.model.c_str());
}

void CharacterTuningWindow::UpdateDeepSeekCredentialStatus() noexcept
{
    if (config_.dialogue.provider == ChatProvider::DeepSeek)
    {
        SetWindowTextW(
            dialogueStatusValue_,
            DialogueCredentialStore::HasDeepSeekApiKey()
                ? L"已配置"
                : L"未配置 API Key");
    }
}

bool CharacterTuningWindow::SavePendingDeepSeekCredential() noexcept
{
    try
    {
        std::wstring apiKey = GetControlText(deepSeekApiKeyEdit_);
        if (apiKey.empty())
        {
            UpdateDeepSeekCredentialStatus();
            return true;
        }

        const bool saved = DialogueCredentialStore::WriteDeepSeekApiKey(apiKey);
        SecureZeroMemory(apiKey.data(), apiKey.size() * sizeof(wchar_t));
        SetWindowTextW(deepSeekApiKeyEdit_, L"");
        if (!saved)
        {
            SetWindowTextW(dialogueStatusValue_, L"密钥保存失败");
            return false;
        }
        UpdateDeepSeekCredentialStatus();
        return true;
    }
    catch (...)
    {
        SetWindowTextW(dialogueStatusValue_, L"密钥保存失败");
        return false;
    }
}

void CharacterTuningWindow::UpdatePageVisibility() noexcept
{
    const int selected = tabControl_ == nullptr ? 0 : TabCtrl_GetCurSel(tabControl_);
    ShowControls({placementGroup_, positionXLabel_, positionXSlider_, positionXEdit_,
        positionYLabel_, positionYSlider_, positionYEdit_, scaleLabel_, scaleSlider_,
        scaleEdit_, previewGroup_, idleButton_, thinkingButton_, smileButton_, happyButton_,
        shyButton_, surprisedButton_, resumeRuntimeButton_, desktopGroup_,
        targetMonitorLabel_, targetMonitorCombo_}, selected == 0);
    ShowWindow(motionGroup_, selected == 0 ? SW_SHOWNA : SW_HIDE);
    for (HWND control : motionActivityGroups_)
    {
        ShowWindow(control, selected == 0 ? SW_SHOWNA : SW_HIDE);
    }
    for (HWND control : motionLabels_)
    {
        ShowWindow(control, selected == 0 ? SW_SHOWNA : SW_HIDE);
    }
    for (HWND control : motionEdits_)
    {
        ShowWindow(control, selected == 0 ? SW_SHOWNA : SW_HIDE);
    }
    ShowControls({dialogueProviderLabel_, dialogueProviderValue_, dialogueEndpointLabel_,
        dialogueEndpointValue_, deepSeekApiKeyLabel_, deepSeekApiKeyEdit_,
        clearDeepSeekApiKeyButton_, dialogueModelLabel_, dialogueModelCombo_, refreshOllamaButton_,
        dialogueStatusLabel_, dialogueStatusValue_, dialogueEffectiveLabel_,
        dialogueEffectiveValue_, proactiveGroup_, proactiveEnabledCheck_,
        proactiveReturnGreetingEnabledCheck_, proactiveVoiceEnabledCheck_,
        proactiveIdleLabel_, proactiveIdleEdit_, proactiveIdleUnit_,
        proactiveCooldownLabel_, proactiveCooldownEdit_, proactiveCooldownUnit_,
        proactiveMaxPerDayLabel_, proactiveMaxPerDayEdit_, proactiveMaxPerDayUnit_,
        proactiveQuietHoursCheck_, proactiveQuietStartLabel_, proactiveQuietStartEdit_,
        proactiveQuietEndLabel_, proactiveQuietEndEdit_, reminderGroup_,
        reminderVoiceEnabledCheck_}, selected == 1);
    UpdateDialogueControls();
    ShowControls({voiceSetupGroup_, ttsEnabledCheck_, ttsEngineLabel_, ttsEngineValue_, ttsModelLabel_,
        ttsModelCombo_, ttsSelectedLabel_, ttsSelectedValue_, voiceProfileLabel_,
        voiceProfileCombo_, customVoiceSpeakerLabel_, customVoiceSpeakerCombo_,
        customVoiceInstructLabel_, customVoiceInstructEdit_, refreshTtsButton_,
        applyVoiceButton_, ttsStatusLabel_,
        ttsStatusValue_, ttsEffectiveLabel_, ttsEffectiveValue_, voiceEffectsGroup_,
        volumeLabel_, volumeSlider_, volumeEdit_, playbackRateLabel_, playbackRateSlider_,
        playbackRateEdit_, playbackRateSupport_, pitchLabel_, pitchSlider_, pitchEdit_,
        pitchSupport_, expressivenessLabel_, expressivenessSlider_, expressivenessEdit_,
        expressivenessHelp_, previewVoiceButton_, restoreVoiceBaselineButton_,
        streamingOutputGroup_, codecChunkFramesLabel_, codecChunkFramesEdit_,
        codecChunkFramesHelp_, playbackPrebufferLabel_, playbackPrebufferEdit_,
        playbackPrebufferHelp_,
        longTextSegmentationGroup_, segmentationMinCharsLabel_,
        segmentationMinCharsEdit_, segmentationMinCharsHelp_,
        segmentationTargetCharsLabel_, segmentationTargetCharsEdit_,
        segmentationTargetCharsHelp_, segmentationSoftMaxCharsLabel_,
        segmentationSoftMaxCharsEdit_, segmentationSoftMaxCharsHelp_,
        segmentationTailMergeMaxCharsLabel_, segmentationTailMergeMaxCharsEdit_,
        segmentationTailMergeMaxCharsHelp_,
        advancedGenerationGroup_, temperatureLabel_, temperatureEdit_, temperatureHelp_,
        topKLabel_, topKEdit_, topKHelp_, topPLabel_, topPEdit_, topPHelp_,
        repetitionPenaltyLabel_, repetitionPenaltyEdit_, repetitionPenaltyHelp_,
        seedModeLabel_, seedModeCombo_, seedLabel_, seedEdit_, seedHelp_,
        subtalkerTemperatureLabel_, subtalkerTemperatureEdit_, subtalkerTemperatureHelp_,
        subtalkerTopKLabel_, subtalkerTopKEdit_, subtalkerTopKHelp_,
        subtalkerTopPLabel_, subtalkerTopPEdit_, subtalkerTopPHelp_}, selected == 2);
}

void CharacterTuningWindow::PopulateDesktopMonitors() noexcept
{
    if (targetMonitorCombo_ == nullptr)
    {
        return;
    }

    SendMessageW(targetMonitorCombo_, CB_RESETCONTENT, 0, 0);
    desktopMonitorDevices_.clear();
    desktopMonitorDevices_.push_back(L"primary");
    SendMessageW(
        targetMonitorCombo_,
        CB_ADDSTRING,
        0,
        reinterpret_cast<LPARAM>(L"Primary Monitor"));

    int selectedIndex = 0;
    const bool selectPrimary =
        IsPrimaryMonitorDevice(config_.desktop.targetMonitorDevice);
    bool configuredMonitorFound = selectPrimary;
    const std::vector<DisplayMonitorInfo> monitors = EnumerateDisplayMonitorInfo();
    for (const DisplayMonitorInfo& monitor : monitors)
    {
        const int width =
            monitor.monitorRectangle.right - monitor.monitorRectangle.left;
        const int height =
            monitor.monitorRectangle.bottom - monitor.monitorRectangle.top;
        std::wostringstream displayName;
        displayName << monitor.deviceName << L" — "
                    << width << L" × " << height;
        if (monitor.isPrimary)
        {
            displayName << L" — Primary";
        }

        desktopMonitorDevices_.push_back(monitor.deviceName);
        SendMessageW(
            targetMonitorCombo_,
            CB_ADDSTRING,
            0,
            reinterpret_cast<LPARAM>(displayName.str().c_str()));
        if (!selectPrimary
            && _wcsicmp(
                config_.desktop.targetMonitorDevice.c_str(),
                monitor.deviceName.c_str()) == 0)
        {
            selectedIndex = static_cast<int>(desktopMonitorDevices_.size() - 1U);
            configuredMonitorFound = true;
        }
    }

    if (!configuredMonitorFound)
    {
        const std::wstring unavailableDisplayName =
            config_.desktop.targetMonitorDevice + L" — Unavailable";
        desktopMonitorDevices_.push_back(config_.desktop.targetMonitorDevice);
        SendMessageW(
            targetMonitorCombo_,
            CB_ADDSTRING,
            0,
            reinterpret_cast<LPARAM>(unavailableDisplayName.c_str()));
        selectedIndex = static_cast<int>(desktopMonitorDevices_.size() - 1U);
    }

    SendMessageW(targetMonitorCombo_, CB_SETCURSEL, selectedIndex, 0);
}

void CharacterTuningWindow::PopulateDialogueModels(
    const std::vector<std::wstring>& models) noexcept
{
    if (&models != &dialogueModels_)
    {
        dialogueModels_ = models;
    }
    SendMessageW(dialogueModelCombo_, CB_RESETCONTENT, 0, 0);
    if (config_.dialogue.provider == ChatProvider::DeepSeek)
    {
        SendMessageW(
            dialogueModelCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"DeepSeek V4 Flash"));
        SendMessageW(
            dialogueModelCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(L"DeepSeek V4 Pro"));
        SendMessageW(
            dialogueModelCombo_,
            CB_SETCURSEL,
            config_.dialogue.deepSeek.model == L"deepseek-v4-pro" ? 1 : 0,
            0);
        return;
    }
    std::vector<std::wstring> values = dialogueModels_;
    if (std::find(
            values.begin(),
            values.end(),
            config_.dialogue.ollama.model) == values.end())
    {
        values.insert(values.begin(), config_.dialogue.ollama.model);
    }
    int selected = 0;
    for (std::size_t index = 0; index < values.size(); ++index)
    {
        SendMessageW(dialogueModelCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(values[index].c_str()));
        if (values[index] == config_.dialogue.ollama.model)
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

void CharacterTuningWindow::PopulateCustomVoiceSpeakers() noexcept
{
    SendMessageW(customVoiceSpeakerCombo_, CB_RESETCONTENT, 0, 0);
    int selected = -1;
    for (std::size_t index = 0; index < CustomVoiceSpeakers.size(); ++index)
    {
        const wchar_t* speaker = CustomVoiceSpeakers[index];
        SendMessageW(
            customVoiceSpeakerCombo_,
            CB_ADDSTRING,
            0,
            reinterpret_cast<LPARAM>(speaker));
        if (_wcsicmp(speaker, config_.voice.customVoiceSpeaker.c_str()) == 0)
        {
            selected = static_cast<int>(index);
        }
    }
    if (selected < 0 && !config_.voice.customVoiceSpeaker.empty())
    {
        selected = static_cast<int>(SendMessageW(
            customVoiceSpeakerCombo_,
            CB_ADDSTRING,
            0,
            reinterpret_cast<LPARAM>(
                config_.voice.customVoiceSpeaker.c_str())));
    }
    SendMessageW(customVoiceSpeakerCombo_, CB_SETCURSEL, selected, 0);
}

void CharacterTuningWindow::UpdateVoiceSelectionText() noexcept
{
    std::wstring selected = L"无";
    if (!config_.voice.modelDir.empty())
    {
        selected = config_.voice.modelDir.filename().wstring();
    }
    SetWindowTextW(ttsSelectedValue_, selected.c_str());
}

void CharacterTuningWindow::UpdateMotionTuningControls() noexcept
{
    const MotionRuntimeConfig& motion = config_.motion;
    SetFloatText(motionEdits_[0], motion.idle.horizontalAmplitudeRatio * 100.0f, 3);
    SetFloatText(motionEdits_[1], motion.idle.verticalAmplitudeRatio * 100.0f, 3);
    SetFloatText(motionEdits_[2], motion.idle.scaleAmplitude * 100.0f, 3);
    SetFloatText(motionEdits_[3], motion.idle.periodSeconds, 2);
    SetFloatText(motionEdits_[4], motion.thinking.horizontalAmplitudeRatio * 100.0f, 3);
    SetFloatText(motionEdits_[5], motion.thinking.verticalAmplitudeRatio * 100.0f, 3);
    SetFloatText(motionEdits_[6], motion.thinking.scaleAmplitude * 100.0f, 3);
    SetFloatText(motionEdits_[7], motion.thinking.periodSeconds, 2);
    SetFloatText(motionEdits_[8], motion.reacting.liftRatio * 100.0f, 3);
    SetFloatText(motionEdits_[9], motion.reacting.scaleAmplitude * 100.0f, 3);
    SetFloatText(motionEdits_[10], motion.reacting.durationSeconds, 2);
}

void CharacterTuningWindow::UpdateProactiveControls() noexcept
{
    const ProactiveRuntimeConfig& proactive = config_.proactive;
    SendMessageW(
        proactiveEnabledCheck_,
        BM_SETCHECK,
        proactive.enabled ? BST_CHECKED : BST_UNCHECKED,
        0);
    SendMessageW(
        proactiveReturnGreetingEnabledCheck_,
        BM_SETCHECK,
        proactive.returnGreetingEnabled ? BST_CHECKED : BST_UNCHECKED,
        0);
    SendMessageW(
        proactiveVoiceEnabledCheck_,
        BM_SETCHECK,
        proactive.voiceEnabled ? BST_CHECKED : BST_UNCHECKED,
        0);
    SetIntegerText(
        proactiveIdleEdit_, static_cast<std::uint64_t>(proactive.idleMinutes));
    SetIntegerText(
        proactiveCooldownEdit_,
        static_cast<std::uint64_t>(proactive.cooldownMinutes));
    SetIntegerText(
        proactiveMaxPerDayEdit_,
        static_cast<std::uint64_t>(proactive.maxPerDay));
    SendMessageW(
        proactiveQuietHoursCheck_,
        BM_SETCHECK,
        proactive.quietHoursEnabled ? BST_CHECKED : BST_UNCHECKED,
        0);
    SetIntegerText(
        proactiveQuietStartEdit_,
        static_cast<std::uint64_t>(proactive.quietStartHour));
    SetIntegerText(
        proactiveQuietEndEdit_,
        static_cast<std::uint64_t>(proactive.quietEndHour));
}

void CharacterTuningWindow::UpdateProactiveAvailability() noexcept
{
    const BOOL proactiveEnabled = config_.proactive.enabled ? TRUE : FALSE;
    EnableWindow(proactiveReturnGreetingEnabledCheck_, proactiveEnabled);
    EnableWindow(proactiveVoiceEnabledCheck_, proactiveEnabled);
    EnableWindow(proactiveIdleEdit_, proactiveEnabled);
    EnableWindow(proactiveCooldownEdit_, proactiveEnabled);
    EnableWindow(proactiveMaxPerDayEdit_, proactiveEnabled);
    EnableWindow(proactiveQuietHoursCheck_, proactiveEnabled);
    const BOOL quietEnabled = proactiveEnabled
        && config_.proactive.quietHoursEnabled
        ? TRUE
        : FALSE;
    EnableWindow(proactiveQuietStartEdit_, quietEnabled);
    EnableWindow(proactiveQuietEndEdit_, quietEnabled);
}

void CharacterTuningWindow::UpdateVoiceTuningControls() noexcept
{
    const VoiceRuntimeConfig& voice = config_.voice;
    PopulateCustomVoiceSpeakers();
    SetWindowTextW(customVoiceInstructEdit_, voice.customVoiceInstruct.c_str());
    SendMessageW(volumeSlider_, TBM_SETPOS, TRUE, std::lround(voice.volume * 100.0f));
    SetFloatText(volumeEdit_, voice.volume * 100.0f, 0);
    SendMessageW(
        playbackRateSlider_, TBM_SETPOS, TRUE, std::lround(voice.playbackRate * 100.0f));
    SetFloatText(playbackRateEdit_, voice.playbackRate, 2);
    SendMessageW(
        pitchSlider_, TBM_SETPOS, TRUE, std::lround(voice.pitchSemitones * 10.0f));
    SetFloatText(pitchEdit_, voice.pitchSemitones, 2);
    SendMessageW(
        expressivenessSlider_, TBM_SETPOS, TRUE, std::lround(voice.temperature * 100.0f));
    SetFloatText(expressivenessEdit_, voice.temperature, 2);
    SetFloatText(temperatureEdit_, voice.temperature, 2);
    SetIntegerText(topKEdit_, static_cast<std::uint32_t>(voice.topK));
    SetFloatText(topPEdit_, voice.topP, 2);
    SetFloatText(repetitionPenaltyEdit_, voice.repetitionPenalty, 2);
    SetFloatText(subtalkerTemperatureEdit_, voice.subtalkerTemperature, 2);
    SetIntegerText(
        subtalkerTopKEdit_,
        static_cast<std::uint64_t>(voice.subtalkerTopK));
    SetFloatText(subtalkerTopPEdit_, voice.subtalkerTopP, 2);
    SetIntegerText(
        codecChunkFramesEdit_,
        static_cast<std::uint64_t>(voice.codecChunkFrames));
    SetIntegerText(
        playbackPrebufferEdit_,
        static_cast<std::uint64_t>(voice.playbackPrebufferMs));
    SetIntegerText(
        segmentationMinCharsEdit_,
        static_cast<std::uint64_t>(voice.segmentationMinChars));
    SetIntegerText(
        segmentationTargetCharsEdit_,
        static_cast<std::uint64_t>(voice.segmentationTargetChars));
    SetIntegerText(
        segmentationSoftMaxCharsEdit_,
        static_cast<std::uint64_t>(voice.segmentationSoftMaxChars));
    SetIntegerText(
        segmentationTailMergeMaxCharsEdit_,
        static_cast<std::uint64_t>(voice.segmentationTailMergeMaxChars));
    SendMessageW(
        seedModeCombo_,
        CB_SETCURSEL,
        voice.seedMode == VoiceRuntimeConfig::SeedMode::Fixed ? 0 : 1,
        0);
    SetIntegerText(seedEdit_, static_cast<std::uint64_t>(voice.seed));
}

void CharacterTuningWindow::UpdateVoiceAvailability() noexcept
{
    const TtsModelKind modelKind =
        TtsModelRegistry::GetModelKind(config_.voice.modelDir);
    const bool isBaseVoiceClone =
        modelKind == TtsModelKind::BaseVoiceClone;
    const bool isCustomVoice = modelKind == TtsModelKind::CustomVoice;
    EnableWindow(voiceProfileCombo_, isBaseVoiceClone);
    EnableWindow(voiceProfileLabel_, isBaseVoiceClone);
    EnableWindow(customVoiceSpeakerCombo_, isCustomVoice);
    EnableWindow(customVoiceSpeakerLabel_, isCustomVoice);
    EnableWindow(customVoiceInstructEdit_, isCustomVoice);
    EnableWindow(customVoiceInstructLabel_, isCustomVoice);
    const bool supportsRate = playbackCapabilities_.supportsPlaybackRate;
    const bool supportsPitch = playbackCapabilities_.supportsPitch;
    EnableWindow(playbackRateSlider_, supportsRate);
    EnableWindow(playbackRateEdit_, supportsRate);
    SetWindowTextW(playbackRateSupport_, supportsRate ? L"软件处理" : L"不可用");
    EnableWindow(pitchSlider_, supportsPitch);
    EnableWindow(pitchEdit_, supportsPitch);
    SetWindowTextW(pitchSupport_, supportsPitch ? L"软件处理" : L"不可用");
    EnableWindow(expressivenessSlider_, TRUE);
    EnableWindow(expressivenessEdit_, TRUE);
    EnableWindow(temperatureEdit_, TRUE);
    EnableWindow(topKEdit_, TRUE);
    EnableWindow(topPEdit_, TRUE);
    EnableWindow(repetitionPenaltyEdit_, TRUE);
    EnableWindow(subtalkerTemperatureEdit_, TRUE);
    EnableWindow(subtalkerTopKEdit_, TRUE);
    EnableWindow(subtalkerTopPEdit_, TRUE);
    EnableWindow(codecChunkFramesEdit_, TRUE);
    EnableWindow(playbackPrebufferEdit_, TRUE);
    EnableWindow(segmentationMinCharsEdit_, TRUE);
    EnableWindow(segmentationTargetCharsEdit_, TRUE);
    EnableWindow(segmentationSoftMaxCharsEdit_, TRUE);
    EnableWindow(segmentationTailMergeMaxCharsEdit_, TRUE);
    EnableWindow(
        seedEdit_,
        config_.voice.seedMode == VoiceRuntimeConfig::SeedMode::Fixed);
    EnableWindow(
        previewVoiceButton_,
        ttsRuntimeStatus_ == TtsRuntimeStatus::Ready && config_.voice.enabled);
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
    else if (slider == volumeSlider_)
    {
        config_.voice.volume =
            static_cast<float>(SendMessageW(slider, TBM_GETPOS, 0, 0)) / 100.0f;
        SetFloatText(volumeEdit_, config_.voice.volume * 100.0f, 0);
        updatingControls_ = false;
        NotifyVoiceChanged();
        return;
    }
    else if (slider == playbackRateSlider_)
    {
        config_.voice.playbackRate =
            static_cast<float>(SendMessageW(slider, TBM_GETPOS, 0, 0)) / 100.0f;
        SetFloatText(playbackRateEdit_, config_.voice.playbackRate, 2);
        updatingControls_ = false;
        NotifyVoiceChanged();
        return;
    }
    else if (slider == pitchSlider_)
    {
        config_.voice.pitchSemitones =
            static_cast<float>(SendMessageW(slider, TBM_GETPOS, 0, 0)) / 10.0f;
        SetFloatText(pitchEdit_, config_.voice.pitchSemitones, 2);
        updatingControls_ = false;
        NotifyVoiceChanged();
        return;
    }
    else if (slider == expressivenessSlider_)
    {
        config_.voice.temperature =
            static_cast<float>(SendMessageW(slider, TBM_GETPOS, 0, 0)) / 100.0f;
        SetFloatText(expressivenessEdit_, config_.voice.temperature, 2);
        SetFloatText(temperatureEdit_, config_.voice.temperature, 2);
        updatingControls_ = false;
        NotifyVoiceChanged();
        return;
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
    if (id >= MotionEditFirstId && id <= MotionEditLastId)
    {
        HandleMotionEditChanged(id);
        return;
    }
    if (id == ProactiveIdleEditId || id == ProactiveCooldownEditId
        || id == ProactiveMaxPerDayEditId || id == ProactiveQuietStartEditId
        || id == ProactiveQuietEndEditId)
    {
        HandleProactiveEditChanged(id);
        return;
    }
    if (id == CustomVoiceInstructEditId)
    {
        config_.voice.customVoiceInstruct =
            GetControlText(customVoiceInstructEdit_);
        NotifyVoiceChanged();
        return;
    }
    if (id == VolumeEditId || id == PlaybackRateEditId || id == PitchEditId
        || id == ExpressivenessEditId || id == TemperatureEditId
        || id == TopKEditId || id == TopPEditId
        || id == RepetitionPenaltyEditId || id == SeedEditId
        || id == SubtalkerTemperatureEditId || id == SubtalkerTopKEditId
        || id == SubtalkerTopPEditId || id == CodecChunkFramesEditId
        || id == PlaybackPrebufferEditId || id == SegmentationMinCharsEditId
        || id == SegmentationTargetCharsEditId
        || id == SegmentationSoftMaxCharsEditId
        || id == SegmentationTailMergeMaxCharsEditId)
    {
        float value = 0.0f;
        if (id == SeedEditId)
        {
            std::int64_t seed = 0;
            if (!TryReadNonNegativeInt64(seedEdit_, seed))
            {
                return;
            }
            config_.voice.seed = seed;
            NotifyVoiceChanged();
            return;
        }
        if (id == SegmentationMinCharsEditId
            || id == SegmentationTargetCharsEditId
            || id == SegmentationSoftMaxCharsEditId
            || id == SegmentationTailMergeMaxCharsEditId)
        {
            std::uint32_t minChars = 0;
            std::uint32_t targetChars = 0;
            std::uint32_t softMaxChars = 0;
            std::uint32_t tailMergeMaxChars = 0;
            if (!TryReadUint32(segmentationMinCharsEdit_, minChars)
                || !TryReadUint32(segmentationTargetCharsEdit_, targetChars)
                || !TryReadUint32(segmentationSoftMaxCharsEdit_, softMaxChars)
                || !TryReadUint32(
                    segmentationTailMergeMaxCharsEdit_,
                    tailMergeMaxChars)
                || !VoiceRuntimeConfig::AreSegmentationSettingsValid(
                    static_cast<int>(minChars),
                    static_cast<int>(targetChars),
                    static_cast<int>(softMaxChars),
                    static_cast<int>(tailMergeMaxChars)))
            {
                return;
            }
            config_.voice.segmentationMinChars = static_cast<int>(minChars);
            config_.voice.segmentationTargetChars = static_cast<int>(targetChars);
            config_.voice.segmentationSoftMaxChars = static_cast<int>(softMaxChars);
            config_.voice.segmentationTailMergeMaxChars =
                static_cast<int>(tailMergeMaxChars);
            NotifyVoiceChanged();
            return;
        }
        if (id == TopKEditId || id == SubtalkerTopKEditId
            || id == CodecChunkFramesEditId || id == PlaybackPrebufferEditId)
        {
            std::uint32_t integerValue = 0;
            HWND edit = id == TopKEditId
                ? topKEdit_
                : (id == SubtalkerTopKEditId
                    ? subtalkerTopKEdit_
                    : (id == CodecChunkFramesEditId
                        ? codecChunkFramesEdit_
                        : playbackPrebufferEdit_));
            if (!TryReadUint32(edit, integerValue))
            {
                return;
            }
            if (id == TopKEditId)
            {
                if (integerValue < static_cast<std::uint32_t>(VoiceRuntimeConfig::MinimumTopK)
                    || integerValue > static_cast<std::uint32_t>(VoiceRuntimeConfig::MaximumTopK))
                {
                    return;
                }
                config_.voice.topK = static_cast<int>(integerValue);
            }
            else if (id == SubtalkerTopKEditId)
            {
                if (integerValue
                        < static_cast<std::uint32_t>(
                            VoiceRuntimeConfig::MinimumSubtalkerTopK)
                    || integerValue
                        > static_cast<std::uint32_t>(
                            VoiceRuntimeConfig::MaximumSubtalkerTopK))
                {
                    return;
                }
                config_.voice.subtalkerTopK = static_cast<int>(integerValue);
            }
            else if (id == CodecChunkFramesEditId)
            {
                if (integerValue
                        < static_cast<std::uint32_t>(
                            VoiceRuntimeConfig::MinimumCodecChunkFrames)
                    || integerValue
                        > static_cast<std::uint32_t>(
                            VoiceRuntimeConfig::MaximumCodecChunkFrames))
                {
                    return;
                }
                config_.voice.codecChunkFrames = static_cast<int>(integerValue);
            }
            else
            {
                if (integerValue
                        > static_cast<std::uint32_t>(
                            VoiceRuntimeConfig::MaximumPlaybackPrebufferMs))
                {
                    return;
                }
                config_.voice.playbackPrebufferMs = static_cast<int>(integerValue);
            }
            NotifyVoiceChanged();
            return;
        }

        HWND edit = nullptr;
        float minimum = 0.0f;
        float maximum = 0.0f;
        if (id == VolumeEditId)
        {
            edit = volumeEdit_;
            minimum = VoiceRuntimeConfig::MinimumVolume * 100.0f;
            maximum = VoiceRuntimeConfig::MaximumVolume * 100.0f;
        }
        else if (id == PlaybackRateEditId)
        {
            if (!playbackCapabilities_.supportsPlaybackRate) return;
            edit = playbackRateEdit_;
            minimum = VoiceRuntimeConfig::MinimumPlaybackRate;
            maximum = VoiceRuntimeConfig::MaximumPlaybackRate;
        }
        else if (id == PitchEditId)
        {
            if (!playbackCapabilities_.supportsPitch) return;
            edit = pitchEdit_;
            minimum = VoiceRuntimeConfig::MinimumPitchSemitones;
            maximum = VoiceRuntimeConfig::MaximumPitchSemitones;
        }
        else if (id == ExpressivenessEditId || id == TemperatureEditId)
        {
            edit = id == ExpressivenessEditId ? expressivenessEdit_ : temperatureEdit_;
            minimum = VoiceRuntimeConfig::MinimumTemperature;
            maximum = VoiceRuntimeConfig::MaximumTemperature;
        }
        else if (id == TopPEditId)
        {
            edit = topPEdit_;
            minimum = VoiceRuntimeConfig::MinimumTopP;
            maximum = VoiceRuntimeConfig::MaximumTopP;
        }
        else if (id == RepetitionPenaltyEditId)
        {
            edit = repetitionPenaltyEdit_;
            minimum = VoiceRuntimeConfig::MinimumRepetitionPenalty;
            maximum = VoiceRuntimeConfig::MaximumRepetitionPenalty;
        }
        else if (id == SubtalkerTemperatureEditId)
        {
            edit = subtalkerTemperatureEdit_;
            minimum = VoiceRuntimeConfig::MinimumSubtalkerTemperature;
            maximum = VoiceRuntimeConfig::MaximumSubtalkerTemperature;
        }
        else
        {
            edit = subtalkerTopPEdit_;
            minimum = VoiceRuntimeConfig::MinimumSubtalkerTopP;
            maximum = VoiceRuntimeConfig::MaximumSubtalkerTopP;
        }
        if (!TryReadFloat(edit, value) || value < minimum || value > maximum)
        {
            return;
        }

        updatingControls_ = true;
        if (id == VolumeEditId)
        {
            config_.voice.volume = value / 100.0f;
            SendMessageW(volumeSlider_, TBM_SETPOS, TRUE, std::lround(value));
        }
        else if (id == PlaybackRateEditId)
        {
            config_.voice.playbackRate = value;
            SendMessageW(playbackRateSlider_, TBM_SETPOS, TRUE, std::lround(value * 100.0f));
        }
        else if (id == PitchEditId)
        {
            config_.voice.pitchSemitones = value;
            SendMessageW(pitchSlider_, TBM_SETPOS, TRUE, std::lround(value * 10.0f));
        }
        else if (id == ExpressivenessEditId || id == TemperatureEditId)
        {
            config_.voice.temperature = value;
            SendMessageW(
                expressivenessSlider_, TBM_SETPOS, TRUE, std::lround(value * 100.0f));
            SetFloatText(expressivenessEdit_, value, 2);
            SetFloatText(temperatureEdit_, value, 2);
        }
        else if (id == TopPEditId)
        {
            config_.voice.topP = value;
        }
        else if (id == RepetitionPenaltyEditId)
        {
            config_.voice.repetitionPenalty = value;
        }
        else if (id == SubtalkerTemperatureEditId)
        {
            config_.voice.subtalkerTemperature = value;
        }
        else
        {
            config_.voice.subtalkerTopP = value;
        }
        updatingControls_ = false;
        NotifyVoiceChanged();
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

void CharacterTuningWindow::HandleProactiveEditChanged(int id) noexcept
{
    HWND edit = nullptr;
    int minimum = 0;
    int maximum = 0;
    int* target = nullptr;
    switch (id)
    {
    case ProactiveIdleEditId:
        edit = proactiveIdleEdit_;
        minimum = ProactiveRuntimeConfig::MinimumIdleMinutes;
        maximum = ProactiveRuntimeConfig::MaximumIdleMinutes;
        target = &config_.proactive.idleMinutes;
        break;
    case ProactiveCooldownEditId:
        edit = proactiveCooldownEdit_;
        minimum = ProactiveRuntimeConfig::MinimumCooldownMinutes;
        maximum = ProactiveRuntimeConfig::MaximumCooldownMinutes;
        target = &config_.proactive.cooldownMinutes;
        break;
    case ProactiveMaxPerDayEditId:
        edit = proactiveMaxPerDayEdit_;
        minimum = ProactiveRuntimeConfig::MinimumMaxPerDay;
        maximum = ProactiveRuntimeConfig::MaximumMaxPerDay;
        target = &config_.proactive.maxPerDay;
        break;
    case ProactiveQuietStartEditId:
        edit = proactiveQuietStartEdit_;
        minimum = ProactiveRuntimeConfig::MinimumQuietHour;
        maximum = ProactiveRuntimeConfig::MaximumQuietHour;
        target = &config_.proactive.quietStartHour;
        break;
    case ProactiveQuietEndEditId:
        edit = proactiveQuietEndEdit_;
        minimum = ProactiveRuntimeConfig::MinimumQuietHour;
        maximum = ProactiveRuntimeConfig::MaximumQuietHour;
        target = &config_.proactive.quietEndHour;
        break;
    default:
        return;
    }

    std::uint32_t value = 0;
    if (!TryReadUint32(edit, value)
        || value < static_cast<std::uint32_t>(minimum)
        || value > static_cast<std::uint32_t>(maximum)
        || target == nullptr)
    {
        return;
    }
    *target = static_cast<int>(value);
    NotifyProactiveChanged();
}

void CharacterTuningWindow::HandleMotionEditChanged(int id) noexcept
{
    const int index = id - MotionEditFirstId;
    if (index < 0 || index >= MotionEditCount)
    {
        return;
    }
    float value = 0.0f;
    if (!TryReadFloat(motionEdits_[static_cast<std::size_t>(index)], value))
    {
        return;
    }

    float minimum = 0.0f;
    float maximum = 0.0f;
    bool percentage = true;
    float* target = nullptr;
    switch (index)
    {
    case 0:
        maximum = LoopMotionRuntimeConfig::MaximumHorizontalAmplitudeRatio * 100.0f;
        target = &config_.motion.idle.horizontalAmplitudeRatio;
        break;
    case 1:
        maximum = LoopMotionRuntimeConfig::MaximumVerticalAmplitudeRatio * 100.0f;
        target = &config_.motion.idle.verticalAmplitudeRatio;
        break;
    case 2:
        maximum = LoopMotionRuntimeConfig::MaximumScaleAmplitude * 100.0f;
        target = &config_.motion.idle.scaleAmplitude;
        break;
    case 3:
        minimum = LoopMotionRuntimeConfig::MinimumPeriodSeconds;
        maximum = LoopMotionRuntimeConfig::MaximumPeriodSeconds;
        percentage = false;
        target = &config_.motion.idle.periodSeconds;
        break;
    case 4:
        maximum = LoopMotionRuntimeConfig::MaximumHorizontalAmplitudeRatio * 100.0f;
        target = &config_.motion.thinking.horizontalAmplitudeRatio;
        break;
    case 5:
        maximum = LoopMotionRuntimeConfig::MaximumVerticalAmplitudeRatio * 100.0f;
        target = &config_.motion.thinking.verticalAmplitudeRatio;
        break;
    case 6:
        maximum = LoopMotionRuntimeConfig::MaximumScaleAmplitude * 100.0f;
        target = &config_.motion.thinking.scaleAmplitude;
        break;
    case 7:
        minimum = LoopMotionRuntimeConfig::MinimumPeriodSeconds;
        maximum = LoopMotionRuntimeConfig::MaximumPeriodSeconds;
        percentage = false;
        target = &config_.motion.thinking.periodSeconds;
        break;
    case 8:
        maximum = ReactingMotionRuntimeConfig::MaximumLiftRatio * 100.0f;
        target = &config_.motion.reacting.liftRatio;
        break;
    case 9:
        maximum = ReactingMotionRuntimeConfig::MaximumScaleAmplitude * 100.0f;
        target = &config_.motion.reacting.scaleAmplitude;
        break;
    case 10:
        minimum = ReactingMotionRuntimeConfig::MinimumDurationSeconds;
        maximum = ReactingMotionRuntimeConfig::MaximumDurationSeconds;
        percentage = false;
        target = &config_.motion.reacting.durationSeconds;
        break;
    default:
        return;
    }
    if (value < minimum || value > maximum || target == nullptr)
    {
        return;
    }

    *target = percentage ? value / 100.0f : value;
    config_.motion.Validate();
    if (motionChangedCallback_)
    {
        motionChangedCallback_(config_.motion);
    }
}

void CharacterTuningWindow::RestoreEditValue(int id) noexcept
{
    updatingControls_ = true;
    if (id == PositionXEditId) SetFloatText(positionXEdit_, config_.character.placement.x, 2);
    else if (id == PositionYEditId) SetFloatText(positionYEdit_, config_.character.placement.y, 2);
    else if (id == ScaleEditId) SetFloatText(scaleEdit_, config_.character.placement.scale, 2);
    else if (id >= MotionEditFirstId && id <= MotionEditLastId)
    {
        UpdateMotionTuningControls();
    }
    else if (id == ProactiveIdleEditId || id == ProactiveCooldownEditId
        || id == ProactiveMaxPerDayEditId || id == ProactiveQuietStartEditId
        || id == ProactiveQuietEndEditId)
    {
        UpdateProactiveControls();
    }
    else if (id == VolumeEditId || id == PlaybackRateEditId || id == PitchEditId
        || id == ExpressivenessEditId || id == TemperatureEditId
        || id == TopKEditId || id == TopPEditId
        || id == RepetitionPenaltyEditId || id == SeedEditId
        || id == SubtalkerTemperatureEditId || id == SubtalkerTopKEditId
        || id == SubtalkerTopPEditId || id == CodecChunkFramesEditId
        || id == PlaybackPrebufferEditId || id == SegmentationMinCharsEditId
        || id == SegmentationTargetCharsEditId
        || id == SegmentationSoftMaxCharsEditId
        || id == SegmentationTailMergeMaxCharsEditId)
    {
        UpdateVoiceTuningControls();
    }
    updatingControls_ = false;
}

void CharacterTuningWindow::NotifyPlacementChanged() noexcept
{
    if (placementChangedCallback_)
    {
        placementChangedCallback_(config_.character.placement);
    }
}

void CharacterTuningWindow::NotifyProactiveChanged() noexcept
{
    config_.proactive.Validate();
    if (proactiveChangedCallback_)
    {
        proactiveChangedCallback_(config_.proactive);
    }
}

void CharacterTuningWindow::NotifyReminderChanged() noexcept
{
    if (reminderChangedCallback_)
    {
        reminderChangedCallback_(config_.reminder);
    }
}

void CharacterTuningWindow::NotifyVoiceChanged() noexcept
{
    config_.Validate();
    if (voiceChangedCallback_)
    {
        voiceChangedCallback_(config_.voice);
    }
}

void CharacterTuningWindow::RestoreVerifiedVoiceBaseline() noexcept
{
    VoiceRuntimeConfig& voice = config_.voice;
    voice.volume = VoiceRuntimeConfig::DefaultVolume;
    voice.playbackRate = VoiceRuntimeConfig::DefaultPlaybackRate;
    voice.pitchSemitones = VoiceRuntimeConfig::DefaultPitchSemitones;
    voice.temperature = VoiceRuntimeConfig::DefaultTemperature;
    voice.topK = VoiceRuntimeConfig::DefaultTopK;
    voice.topP = VoiceRuntimeConfig::DefaultTopP;
    voice.repetitionPenalty = VoiceRuntimeConfig::DefaultRepetitionPenalty;
    voice.subtalkerTemperature = VoiceRuntimeConfig::DefaultSubtalkerTemperature;
    voice.subtalkerTopK = VoiceRuntimeConfig::DefaultSubtalkerTopK;
    voice.subtalkerTopP = VoiceRuntimeConfig::DefaultSubtalkerTopP;
    voice.codecChunkFrames = VoiceRuntimeConfig::DefaultCodecChunkFrames;
    voice.playbackPrebufferMs = VoiceRuntimeConfig::DefaultPlaybackPrebufferMs;
    voice.segmentationMinChars =
        VoiceRuntimeConfig::DefaultSegmentationMinChars;
    voice.segmentationTargetChars =
        VoiceRuntimeConfig::DefaultSegmentationTargetChars;
    voice.segmentationSoftMaxChars =
        VoiceRuntimeConfig::DefaultSegmentationSoftMaxChars;
    voice.segmentationTailMergeMaxChars =
        VoiceRuntimeConfig::DefaultSegmentationTailMergeMaxChars;
    voice.seedMode = VoiceRuntimeConfig::SeedMode::Fixed;
    voice.seed = VoiceRuntimeConfig::DefaultSeed;
    updatingControls_ = true;
    UpdateVoiceTuningControls();
    updatingControls_ = false;
    UpdateVoiceAvailability();
    NotifyVoiceChanged();
}
