#include "platform/windows/TtsTuningPage.h"

#include "platform/windows/ApplicationPaths.h"
#include "platform/windows/RuntimeUiTheme.h"

#include <CommCtrl.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <limits>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace
{
constexpr wchar_t PageClassName[] = L"AIFriendsTtsTuningPage";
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
constexpr std::array<const wchar_t*, 9> CustomVoiceSpeakers{
    L"Vivian", L"Serena", L"Uncle_Fu", L"Dylan", L"Eric",
    L"Ryan", L"Aiden", L"Ono_Anna", L"Sohee"};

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
        ThrowLastError("CreateWindowExW for TTS Tuning control failed");
    assert(GetParent(control) == parent);
    return control;
}

void SetFloatText(HWND edit, float value, int decimals) noexcept
{
    wchar_t text[64]{};
    const wchar_t* format = decimals == 3
        ? L"%.3f" : (decimals == 2 ? L"%.2f" : L"%.0f");
    std::swprintf(text, std::size(text), format, value);
    SetWindowTextW(edit, text);
}

void SetIntegerText(HWND edit, std::uint64_t value) noexcept
{
    wchar_t text[32]{};
    std::swprintf(text, std::size(text), L"%llu",
        static_cast<unsigned long long>(value));
    SetWindowTextW(edit, text);
}

std::wstring GetControlText(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    if (length <= 0) return {};
    std::wstring value(static_cast<std::size_t>(length) + 1U, L'\0');
    const int copied = GetWindowTextW(control, value.data(), length + 1);
    value.resize(copied > 0 ? static_cast<std::size_t>(copied) : 0U);
    return value;
}

bool TryReadFloat(HWND edit, float& value) noexcept
{
    wchar_t text[64]{};
    if (GetWindowTextW(edit, text, static_cast<int>(std::size(text))) <= 0)
        return false;
    wchar_t* end = nullptr;
    const float parsed = std::wcstof(text, &end);
    while (end != nullptr && *end == L' ') ++end;
    if (end == nullptr || end == text || *end != L'\0' || !std::isfinite(parsed))
        return false;
    value = parsed;
    return true;
}

bool TryReadUint32(HWND edit, std::uint32_t& value) noexcept
{
    wchar_t text[64]{};
    if (GetWindowTextW(edit, text, static_cast<int>(std::size(text))) <= 0
        || text[0] == L'-') return false;
    wchar_t* end = nullptr;
    errno = 0;
    const unsigned long long parsed = std::wcstoull(text, &end, 10);
    while (end != nullptr && *end == L' ') ++end;
    if (errno == ERANGE || end == nullptr || end == text || *end != L'\0'
        || parsed > std::numeric_limits<std::uint32_t>::max()) return false;
    value = static_cast<std::uint32_t>(parsed);
    return true;
}

bool TryReadNonNegativeInt64(HWND edit, std::int64_t& value) noexcept
{
    wchar_t text[64]{};
    if (GetWindowTextW(edit, text, static_cast<int>(std::size(text))) <= 0
        || text[0] == L'-') return false;
    wchar_t* end = nullptr;
    errno = 0;
    const long long parsed = std::wcstoll(text, &end, 10);
    while (end != nullptr && *end == L' ') ++end;
    if (errno == ERANGE || end == nullptr || end == text || *end != L'\0'
        || parsed < 0) return false;
    value = static_cast<std::int64_t>(parsed);
    return true;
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

bool PathsEqual(
    const std::filesystem::path& left,
    const std::filesystem::path& right) noexcept
{
    try
    {
        const std::wstring normalizedLeft = left.lexically_normal().wstring();
        const std::wstring normalizedRight = right.lexically_normal().wstring();
        return _wcsicmp(normalizedLeft.c_str(), normalizedRight.c_str()) == 0;
    }
    catch (...)
    {
        return false;
    }
}

std::filesystem::path CreateStoredModelPath(
    const std::filesystem::path& installRoot,
    const std::filesystem::path& discoveredModel)
{
    const std::filesystem::path normalizedRoot = installRoot.lexically_normal();
    const std::filesystem::path resolvedModel = ResolveInstallRelativePath(
        normalizedRoot,
        discoveredModel);

    auto rootPart = normalizedRoot.begin();
    auto modelPart = resolvedModel.begin();
    while (rootPart != normalizedRoot.end() && modelPart != resolvedModel.end())
    {
        if (_wcsicmp(rootPart->c_str(), modelPart->c_str()) != 0)
        {
            return resolvedModel;
        }
        ++rootPart;
        ++modelPart;
    }
    if (rootPart != normalizedRoot.end())
    {
        return resolvedModel;
    }

    std::filesystem::path relativeModel;
    while (modelPart != resolvedModel.end())
    {
        relativeModel /= *modelPart;
        ++modelPart;
    }
    return relativeModel.empty()
        ? std::filesystem::path{L"."}
        : relativeModel;
}

BOOL CALLBACK SetChildFont(HWND child, LPARAM font) noexcept
{
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}
}

TtsTuningPage::~TtsTuningPage()
{
    Destroy();
}

void TtsTuningPage::Create(
    HINSTANCE instance,
    HWND parent,
    const std::filesystem::path& installRoot,
    AIFriendsRuntimeConfig& config)
{
    if (windowHandle_ != nullptr)
        throw std::logic_error("TTS Tuning Page already owns an HWND.");
    instance_ = instance;
    installRoot_ = installRoot.lexically_normal();
    config_ = &config;
    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_BAR_CLASSES;
    if (!InitCommonControlsEx(&controls))
        ThrowLastError("InitCommonControlsEx for TTS Tuning Page failed");
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &TtsTuningPage::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = PageClassName;
    if (RegisterClassExW(&windowClass) == 0)
        ThrowLastError("RegisterClassExW for TTS Tuning Page failed");
    windowClassRegistered_ = true;
    windowHandle_ = CreateWindowExW(
        WS_EX_CONTROLPARENT, PageClassName, L"",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, 1, 1, parent, nullptr, instance_, this);
    if (windowHandle_ == nullptr)
        ThrowLastError("CreateWindowExW for TTS Tuning Page failed");
    assert(GetParent(windowHandle_) == parent);
}

void TtsTuningPage::Destroy() noexcept
{
    voiceChangedCallback_ = {};
    refreshTtsCallback_ = {};
    applyVoiceModelCallback_ = {};
    previewVoiceCallback_ = {};
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
        DestroyWindow(windowHandle_);
    windowHandle_ = nullptr;
    if (backgroundBrush_ != nullptr) DeleteObject(backgroundBrush_);
    if (surfaceBrush_ != nullptr) DeleteObject(surfaceBrush_);
    if (disabledSurfaceBrush_ != nullptr) DeleteObject(disabledSurfaceBrush_);
    if (sectionTitleFont_ != nullptr) DeleteObject(sectionTitleFont_);
    if (helpFont_ != nullptr) DeleteObject(helpFont_);
    if (statusFont_ != nullptr) DeleteObject(statusFont_);
    if (iconFont_ != nullptr) DeleteObject(iconFont_);
    backgroundBrush_ = nullptr;
    surfaceBrush_ = nullptr;
    disabledSurfaceBrush_ = nullptr;
    sectionTitleFont_ = nullptr;
    helpFont_ = nullptr;
    statusFont_ = nullptr;
    iconFont_ = nullptr;
    framedControls_.clear();
    helpControls_.clear();
    models_.clear();
    if (windowClassRegistered_ && instance_ != nullptr)
        UnregisterClassW(PageClassName, instance_);
    windowClassRegistered_ = false;
    instance_ = nullptr;
    installRoot_.clear();
    config_ = nullptr;
}

void TtsTuningPage::Show(bool visible) noexcept
{
    if (windowHandle_ != nullptr)
        ShowWindow(windowHandle_, visible ? SW_SHOW : SW_HIDE);
}

void TtsTuningPage::Layout(
    int x,
    int y,
    int width,
    int height) noexcept
{
    if (windowHandle_ == nullptr) return;
    MoveWindow(windowHandle_, x, y, width, height, TRUE);
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    const int gap = Dip(14, dpi);
    const int horizontalGap = Dip(19, dpi);
    const int compactGap = Dip(8, dpi);
    const int inputHeight = Dip(32, dpi);
    const int buttonHeight = Dip(36, dpi);
    const int padding = Dip(22, dpi);
    const int topHeight = std::clamp(
        height * 53 / 100, Dip(390, dpi), Dip(456, dpi));
    const int middleHeight = std::clamp(
        height * 61 / 200, Dip(238, dpi), Dip(270, dpi));
    const int middleTop = topHeight + gap;
    const int bottomTop = middleTop + middleHeight + compactGap;
    const int bottomHeight = std::max(Dip(104, dpi), height - bottomTop);
    const int leftWidth = (width - horizontalGap) * 492 / 1000;
    const int rightLeft = leftWidth + horizontalGap;
    const int rightWidth = width - rightLeft;
    cardRectangles_[0] = RECT{0, 0, leftWidth, topHeight};
    cardRectangles_[1] = RECT{rightLeft, 0, width, topHeight};
    cardRectangles_[2] = RECT{
        0, middleTop, leftWidth, middleTop + middleHeight};
    cardRectangles_[3] = RECT{
        rightLeft, middleTop, width, middleTop + middleHeight};
    cardRectangles_[4] = RECT{0, bottomTop, width, bottomTop + bottomHeight};

    const int voiceTop = Dip(52, dpi);
    const int voiceRowPitch = Dip(42, dpi);
    const int voiceLabelWidth = Dip(110, dpi);
    const int voiceValueLeft = padding + voiceLabelWidth;
    const int voiceValueWidth = leftWidth - padding - voiceValueLeft;
    auto placeVoiceRow = [&](HWND label, HWND value, int top, int dropHeight)
    {
        MoveWindow(label, padding, top + Dip(7, dpi),
            voiceLabelWidth, Dip(20, dpi), TRUE);
        MoveWindow(value, voiceValueLeft, top,
            voiceValueWidth, dropHeight, TRUE);
    };
    MoveWindow(ttsEnabledCheck_, padding, voiceTop,
        Dip(154, dpi), inputHeight, TRUE);
    placeVoiceRow(ttsEngineLabel_, ttsEngineValue_,
        voiceTop + voiceRowPitch, inputHeight);
    placeVoiceRow(ttsModelLabel_, ttsModelCombo_,
        voiceTop + voiceRowPitch * 2, Dip(180, dpi));

    const int runtimeTop = voiceTop + voiceRowPitch * 3;
    MoveWindow(ttsEffectiveLabel_, padding, runtimeTop + Dip(7, dpi),
        voiceLabelWidth, Dip(20, dpi), TRUE);
    const int statusWidth = Dip(96, dpi);
    MoveWindow(ttsEffectiveValue_, voiceValueLeft, runtimeTop + Dip(6, dpi),
        std::max(1, voiceValueWidth - statusWidth), Dip(22, dpi), TRUE);
    MoveWindow(ttsStatusValue_, voiceValueLeft + voiceValueWidth - statusWidth,
        runtimeTop + Dip(6, dpi), statusWidth, Dip(22, dpi), TRUE);
    ShowWindow(ttsStatusLabel_, SW_HIDE);
    ShowWindow(ttsSelectedLabel_, SW_HIDE);
    ShowWindow(ttsSelectedValue_, SW_HIDE);

    placeVoiceRow(voiceProfileLabel_, voiceProfileCombo_,
        voiceTop + voiceRowPitch * 4, Dip(160, dpi));
    placeVoiceRow(customVoiceSpeakerLabel_, customVoiceSpeakerCombo_,
        voiceTop + voiceRowPitch * 5, Dip(180, dpi));
    const int promptTop = voiceTop + voiceRowPitch * 6;
    const int voiceButtonsTop = topHeight - padding - buttonHeight;
    MoveWindow(customVoiceInstructLabel_, padding, promptTop + Dip(7, dpi),
        voiceLabelWidth, Dip(20, dpi), TRUE);
    MoveWindow(customVoiceInstructEdit_, voiceValueLeft, promptTop,
        voiceValueWidth, std::max(Dip(60, dpi),
            voiceButtonsTop - compactGap - promptTop), TRUE);
    MoveWindow(customVoiceInstructCount_,
        voiceValueLeft + voiceValueWidth - Dip(78, dpi),
        voiceButtonsTop - compactGap - Dip(22, dpi),
        Dip(68, dpi), Dip(18, dpi), TRUE);
    const int voiceButtonWidth =
        (leftWidth - padding * 2 - compactGap) / 2;
    MoveWindow(refreshTtsButton_, padding, voiceButtonsTop,
        voiceButtonWidth, buttonHeight, TRUE);
    MoveWindow(applyVoiceButton_, padding + voiceButtonWidth + compactGap,
        voiceButtonsTop, voiceButtonWidth, buttonHeight, TRUE);

    const int samplingLeft = rightLeft + padding;
    const int samplingTop = Dip(52, dpi);
    const int samplingRowPitch = Dip(43, dpi);
    const int samplingLabelWidth = Dip(156, dpi);
    const int samplingEditWidth = Dip(130, dpi);
    auto placeSampling = [&](HWND label, HWND edit, HWND help, int rowIndex,
                             bool isCombo)
    {
        const int top = samplingTop + samplingRowPitch * rowIndex;
        MoveWindow(label, samplingLeft, top + Dip(7, dpi),
            samplingLabelWidth, Dip(20, dpi), TRUE);
        MoveWindow(edit, samplingLeft + samplingLabelWidth, top,
            samplingEditWidth, isCombo ? Dip(150, dpi) : inputHeight, TRUE);
        if (help != nullptr)
        {
            MoveWindow(help,
                samplingLeft + samplingLabelWidth + samplingEditWidth
                    + Dip(14, dpi),
                top + Dip(6, dpi),
                std::max(1, rightWidth - padding * 2 - samplingLabelWidth
                    - samplingEditWidth - Dip(14, dpi)),
                Dip(22, dpi), TRUE);
        }
    };
    placeSampling(seedModeLabel_, seedModeCombo_, nullptr, 0, true);
    placeSampling(seedLabel_, seedEdit_, seedHelp_, 1, false);
    placeSampling(temperatureLabel_, temperatureEdit_, temperatureHelp_, 2, false);
    placeSampling(topKLabel_, topKEdit_, topKHelp_, 3, false);
    placeSampling(topPLabel_, topPEdit_, topPHelp_, 4, false);
    placeSampling(repetitionPenaltyLabel_, repetitionPenaltyEdit_,
        repetitionPenaltyHelp_, 5, false);
    placeSampling(subtalkerTemperatureLabel_, subtalkerTemperatureEdit_,
        subtalkerTemperatureHelp_, 6, false);
    placeSampling(subtalkerTopKLabel_, subtalkerTopKEdit_,
        subtalkerTopKHelp_, 7, false);
    placeSampling(subtalkerTopPLabel_, subtalkerTopPEdit_,
        subtalkerTopPHelp_, 8, false);

    const int effectLeft = padding;
    const int effectTop = middleTop + Dip(50, dpi);
    const int effectWidth = leftWidth - padding * 2;
    const int effectLabelWidth = Dip(138, dpi);
    const int effectEditWidth = Dip(68, dpi);
    const int effectRowPitch = Dip(35, dpi);
    const int sliderLeft = effectLeft + effectLabelWidth;
    const int editLeft = effectLeft + effectWidth - effectEditWidth;
    auto placeEffect = [&](HWND label, HWND slider, HWND edit, HWND support, int top)
    {
        const int sliderRight = editLeft - Dip(28, dpi);
        MoveWindow(label, effectLeft + Dip(27, dpi), top + Dip(5, dpi),
            effectLabelWidth - Dip(27, dpi), Dip(20, dpi), TRUE);
        MoveWindow(slider, sliderLeft, top,
            std::max(1, sliderRight - sliderLeft), Dip(28, dpi), TRUE);
        if (support != nullptr) ShowWindow(support, SW_HIDE);
        MoveWindow(edit, editLeft, top + Dip(1, dpi),
            effectEditWidth, inputHeight - Dip(4, dpi), TRUE);
    };
    placeEffect(volumeLabel_, volumeSlider_, volumeEdit_, nullptr, effectTop);
    placeEffect(playbackRateLabel_, playbackRateSlider_, playbackRateEdit_,
        playbackRateSupport_, effectTop + effectRowPitch);
    placeEffect(pitchLabel_, pitchSlider_, pitchEdit_, pitchSupport_,
        effectTop + effectRowPitch * 2);
    placeEffect(expressivenessLabel_, expressivenessSlider_, expressivenessEdit_,
        nullptr, effectTop + effectRowPitch * 3);
    MoveWindow(expressivenessHelp_, effectLeft,
        effectTop + effectRowPitch * 4 + Dip(2, dpi),
        effectWidth, Dip(17, dpi), TRUE);
    const int effectButtonsTop = middleTop + middleHeight - Dip(45, dpi);
    const int effectButtonWidth = (effectWidth - compactGap) / 2;
    MoveWindow(previewVoiceButton_, effectLeft, effectButtonsTop,
        effectButtonWidth, buttonHeight, TRUE);
    MoveWindow(restoreVoiceBaselineButton_,
        effectLeft + effectButtonWidth + compactGap, effectButtonsTop,
        effectWidth - effectButtonWidth - compactGap, buttonHeight, TRUE);

    const int streamingInnerLeft = rightLeft + padding;
    const int streamingTop = middleTop + Dip(51, dpi);
    const int streamingInnerWidth = rightWidth - padding * 2;
    const int streamingLabelWidth = Dip(156, dpi);
    const int streamingEditWidth = Dip(102, dpi);
    auto placeStreaming = [&](HWND label, HWND edit, HWND help, int top,
                              int helpHeight)
    {
        MoveWindow(label, streamingInnerLeft, top + Dip(7, dpi),
            streamingLabelWidth, Dip(20, dpi), TRUE);
        MoveWindow(edit, streamingInnerLeft + streamingLabelWidth, top,
            streamingEditWidth, inputHeight, TRUE);
        MoveWindow(help,
            streamingInnerLeft + streamingLabelWidth + streamingEditWidth
                + Dip(14, dpi),
            top + Dip(4, dpi),
            std::max(1, streamingInnerWidth - streamingLabelWidth
                - streamingEditWidth - Dip(14, dpi)),
            helpHeight, TRUE);
    };
    placeStreaming(codecChunkFramesLabel_, codecChunkFramesEdit_,
        codecChunkFramesHelp_, streamingTop, Dip(23, dpi));
    placeStreaming(playbackPrebufferLabel_, playbackPrebufferEdit_,
        playbackPrebufferHelp_, streamingTop + Dip(43, dpi), Dip(48, dpi));
    MoveWindow(streamingSummary_, streamingInnerLeft,
        middleTop + middleHeight - Dip(66, dpi),
        streamingInnerWidth, Dip(48, dpi), TRUE);

    const int segmentationInnerLeft = padding;
    const int segmentationTop = bottomTop + Dip(46, dpi);
    const int segmentationInnerWidth = width - padding * 2;
    const int columnGap = Dip(24, dpi);
    const int columnWidth =
        (segmentationInnerWidth - columnGap * 3) / 4;
    const int segmentationLabelWidth = Dip(135, dpi);
    const int segmentationEditWidth = Dip(86, dpi);
    auto placeSegmentation = [&](HWND label, HWND edit, HWND help, int column)
    {
        const int left = segmentationInnerLeft
            + column * (columnWidth + columnGap);
        MoveWindow(label, left, segmentationTop + Dip(7, dpi),
            segmentationLabelWidth, Dip(20, dpi), TRUE);
        MoveWindow(edit, left + segmentationLabelWidth,
            segmentationTop, segmentationEditWidth, inputHeight, TRUE);
        MoveWindow(help, left, segmentationTop + Dip(36, dpi),
            columnWidth, std::max(Dip(20, dpi),
                bottomHeight - Dip(84, dpi)), TRUE);
    };
    placeSegmentation(segmentationMinCharsLabel_, segmentationMinCharsEdit_,
        segmentationMinCharsHelp_, 0);
    placeSegmentation(segmentationTargetCharsLabel_, segmentationTargetCharsEdit_,
        segmentationTargetCharsHelp_, 1);
    placeSegmentation(segmentationSoftMaxCharsLabel_, segmentationSoftMaxCharsEdit_,
        segmentationSoftMaxCharsHelp_, 2);
    placeSegmentation(segmentationTailMergeMaxCharsLabel_,
        segmentationTailMergeMaxCharsEdit_, segmentationTailMergeMaxCharsHelp_,
        3);
    InvalidateRect(windowHandle_, nullptr, TRUE);
}

void TtsTuningPage::RefreshFromConfig() noexcept
{
    if (windowHandle_ == nullptr || config_ == nullptr) return;
    updatingControls_ = true;
    SendMessageW(ttsEnabledCheck_, BM_SETCHECK,
        config_->voice.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    std::wstring engineText = L"  ";
    engineText += config_->voice.engine;
    SetWindowTextW(ttsEngineValue_, engineText.c_str());
    UpdateVoiceSelectionText();
    PopulateModels();
    SendMessageW(voiceProfileCombo_, CB_RESETCONTENT, 0, 0);
    SendMessageW(voiceProfileCombo_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(config_->voice.voiceProfile.displayName.c_str()));
    SendMessageW(voiceProfileCombo_, CB_SETCURSEL, 0, 0);
    UpdateControls();
    UpdateInstructCount();
    updatingControls_ = false;
    UpdateAvailability();
}

void TtsTuningPage::SyncToConfig() noexcept
{
    if (windowHandle_ == nullptr) return;
    VoiceChangedCallback callback = std::exchange(
        voiceChangedCallback_, VoiceChangedCallback{});
    const std::array<int, 18> editIds{
        VolumeEditId, PlaybackRateEditId, PitchEditId, ExpressivenessEditId,
        TemperatureEditId, TopKEditId, TopPEditId, RepetitionPenaltyEditId,
        SeedEditId, SubtalkerTemperatureEditId, SubtalkerTopKEditId,
        SubtalkerTopPEditId, CodecChunkFramesEditId, PlaybackPrebufferEditId,
        SegmentationMinCharsEditId, SegmentationTargetCharsEditId,
        SegmentationSoftMaxCharsEditId, SegmentationTailMergeMaxCharsEditId};
    for (int id : editIds) HandleEditChanged(id);
    config_->voice.customVoiceInstruct = GetControlText(customVoiceInstructEdit_);
    voiceChangedCallback_ = std::move(callback);
}

void TtsTuningPage::SetFont(HFONT controlFont) noexcept
{
    if (windowHandle_ == nullptr) return;
    EnumChildWindows(
        windowHandle_, SetChildFont, reinterpret_cast<LPARAM>(controlFont));
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    const std::array<HWND, 19> editControls{
        customVoiceInstructEdit_, volumeEdit_, playbackRateEdit_, pitchEdit_,
        expressivenessEdit_, codecChunkFramesEdit_, playbackPrebufferEdit_,
        segmentationMinCharsEdit_, segmentationTargetCharsEdit_,
        segmentationSoftMaxCharsEdit_, segmentationTailMergeMaxCharsEdit_,
        temperatureEdit_, topKEdit_, topPEdit_, repetitionPenaltyEdit_,
        seedEdit_, subtalkerTemperatureEdit_, subtalkerTopKEdit_,
        subtalkerTopPEdit_};
    for (HWND editControl : editControls)
    {
        SendMessageW(
            editControl,
            EM_SETMARGINS,
            EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(Dip(9, dpi), Dip(7, dpi)));
    }
    const std::array<HWND, 4> comboControls{
        ttsModelCombo_, voiceProfileCombo_, customVoiceSpeakerCombo_,
        seedModeCombo_};
    for (HWND comboControl : comboControls)
    {
        SendMessageW(comboControl, CB_SETITEMHEIGHT,
            static_cast<WPARAM>(-1), Dip(25, dpi));
        SendMessageW(comboControl, CB_SETITEMHEIGHT, 0, Dip(25, dpi));
    }
    HFONT newSectionFont = RuntimeUiTheme::CreateUiFont(dpi, 16, FW_SEMIBOLD);
    HFONT newHelpFont = RuntimeUiTheme::CreateUiFont(dpi, 12, FW_NORMAL);
    HFONT newStatusFont = RuntimeUiTheme::CreateUiFont(dpi, 13, FW_SEMIBOLD);
    HFONT newIconFont = RuntimeUiTheme::CreateIconFont(dpi, 15);
    if (newSectionFont != nullptr)
    {
        HFONT oldFont = std::exchange(sectionTitleFont_, newSectionFont);
        if (oldFont != nullptr) DeleteObject(oldFont);
    }
    if (newHelpFont != nullptr)
    {
        HFONT oldFont = std::exchange(helpFont_, newHelpFont);
        if (oldFont != nullptr) DeleteObject(oldFont);
        for (HWND helpControl : helpControls_)
        {
            SendMessageW(helpControl, WM_SETFONT,
                reinterpret_cast<WPARAM>(helpFont_), TRUE);
        }
        SendMessageW(customVoiceInstructCount_, WM_SETFONT,
            reinterpret_cast<WPARAM>(helpFont_), TRUE);
    }
    if (newStatusFont != nullptr)
    {
        HFONT oldFont = std::exchange(statusFont_, newStatusFont);
        if (oldFont != nullptr) DeleteObject(oldFont);
        SendMessageW(ttsStatusValue_, WM_SETFONT,
            reinterpret_cast<WPARAM>(statusFont_), TRUE);
        const std::array<HWND, 4> actionButtons{
            refreshTtsButton_, applyVoiceButton_, previewVoiceButton_,
            restoreVoiceBaselineButton_};
        for (HWND actionButton : actionButtons)
        {
            SendMessageW(actionButton, WM_SETFONT,
                reinterpret_cast<WPARAM>(statusFont_), TRUE);
        }
    }
    if (newIconFont != nullptr)
    {
        HFONT oldFont = std::exchange(iconFont_, newIconFont);
        if (oldFont != nullptr) DeleteObject(oldFont);
    }
}

void TtsTuningPage::SetModels(
    const std::vector<SupportedTtsModel>& models,
    std::wstring_view error) noexcept
{
    models_ = models;
    if (windowHandle_ == nullptr) return;
    PopulateModels();
    if (!error.empty())
    {
        runtimeStatus_ = TtsRuntimeStatus::Error;
        std::wstring message = L"● 错误: ";
        message += error;
        SetWindowTextW(ttsStatusValue_, message.c_str());
        InvalidateRect(ttsStatusValue_, nullptr, FALSE);
    }
}

void TtsTuningPage::SetRuntimeStatus(
    TtsRuntimeStatus status,
    const std::filesystem::path& effectiveModel,
    std::wstring_view diagnostic) noexcept
{
    runtimeStatus_ = status;
    if (windowHandle_ == nullptr) return;
    std::wstring text = L"● ";
    text += StatusText(status);
    if (!diagnostic.empty())
    {
        text += L": ";
        text += diagnostic;
    }
    SetWindowTextW(ttsStatusValue_, text.c_str());
    SetWindowTextW(ttsEffectiveValue_,
        effectiveModel.empty() ? L"无" : effectiveModel.filename().c_str());
    UpdateAvailability();
    InvalidateRect(ttsStatusValue_, nullptr, FALSE);
    InvalidateRect(ttsEffectiveValue_, nullptr, FALSE);
}

void TtsTuningPage::SetValidationError(std::wstring_view diagnostic) noexcept
{
    if (windowHandle_ == nullptr) return;
    runtimeStatus_ = TtsRuntimeStatus::Error;
    std::wstring text = L"● 错误: ";
    text += diagnostic;
    SetWindowTextW(ttsStatusValue_, text.c_str());
    InvalidateRect(ttsStatusValue_, nullptr, FALSE);
}

void TtsTuningPage::SetPlaybackCapabilities(
    PcmPlayer::Capabilities capabilities) noexcept
{
    playbackCapabilities_ = capabilities;
    UpdateAvailability();
}

void TtsTuningPage::SetVoiceChangedCallback(
    VoiceChangedCallback callback) noexcept
{
    voiceChangedCallback_ = std::move(callback);
}

void TtsTuningPage::SetRefreshTtsCallback(ActionCallback callback) noexcept
{
    refreshTtsCallback_ = std::move(callback);
}

void TtsTuningPage::SetApplyVoiceModelCallback(ActionCallback callback) noexcept
{
    applyVoiceModelCallback_ = std::move(callback);
}

void TtsTuningPage::SetPreviewVoiceCallback(ActionCallback callback) noexcept
{
    previewVoiceCallback_ = std::move(callback);
}

LRESULT CALLBACK TtsTuningPage::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    TtsTuningPage* page = reinterpret_cast<TtsTuningPage*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        page = static_cast<TtsTuningPage*>(create->lpCreateParams);
        page->windowHandle_ = windowHandle;
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(page));
    }
    if (page == nullptr)
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    const LRESULT result = page->HandleMessage(message, wParam, lParam);
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
        page->windowHandle_ = nullptr;
    }
    return result;
}

LRESULT TtsTuningPage::HandleMessage(
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    switch (message)
    {
    case WM_CREATE:
        try
        {
            CreateControls();
            backgroundBrush_ = CreateSolidBrush(RuntimeUiTheme::Background);
            surfaceBrush_ = CreateSolidBrush(RuntimeUiTheme::Surface);
            disabledSurfaceBrush_ = CreateSolidBrush(
                RuntimeUiTheme::SurfaceDisabled);
            return 0;
        }
        catch (...)
        {
            return -1;
        }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(windowHandle_, &paint);
        Paint(deviceContext);
        EndPaint(windowHandle_, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        Paint(reinterpret_cast<HDC>(wParam));
        return 0;
    case WM_CTLCOLORSTATIC:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        SetBkMode(deviceContext, TRANSPARENT);
        SetBkColor(deviceContext, RuntimeUiTheme::Surface);
        COLORREF color = RuntimeUiTheme::Text;
        if (!IsWindowEnabled(control))
        {
            color = RuntimeUiTheme::DisabledText;
        }
        else if (control == ttsStatusValue_)
        {
            color = runtimeStatus_ == TtsRuntimeStatus::Ready
                ? RuntimeUiTheme::Success
                : (runtimeStatus_ == TtsRuntimeStatus::Error
                    ? RuntimeUiTheme::Danger
                    : RuntimeUiTheme::Accent);
        }
        else if (IsHelpControl(control)
            || control == customVoiceInstructCount_)
        {
            color = RuntimeUiTheme::MutedText;
        }
        SetTextColor(deviceContext, color);
        return reinterpret_cast<LRESULT>(surfaceBrush_);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    {
        HDC deviceContext = reinterpret_cast<HDC>(wParam);
        const HWND control = reinterpret_cast<HWND>(lParam);
        SetBkMode(deviceContext, OPAQUE);
        SetBkColor(deviceContext,
            IsWindowEnabled(control)
                ? RuntimeUiTheme::Surface
                : RuntimeUiTheme::SurfaceDisabled);
        SetTextColor(deviceContext,
            IsWindowEnabled(control)
                ? RuntimeUiTheme::Text
                : RuntimeUiTheme::DisabledText);
        return reinterpret_cast<LRESULT>(
            IsWindowEnabled(control)
                ? surfaceBrush_
                : disabledSurfaceBrush_);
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
            if (id == CustomVoiceInstructEditId) UpdateInstructCount();
            return 0;
        }
        if (notification == EN_KILLFOCUS)
        {
            RestoreEditValue(id);
            return 0;
        }
        if (id == TtsModelComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                ttsModelCombo_, CB_GETCURSEL, 0, 0));
            if (!updatingControls_ && index >= 0
                && static_cast<std::size_t>(index) < models_.size())
            {
                config_->voice.modelDir = CreateStoredModelPath(
                    installRoot_,
                    models_[static_cast<std::size_t>(index)].modelDir);
                UpdateVoiceSelectionText();
                UpdateAvailability();
                NotifyVoiceChanged();
            }
            return 0;
        }
        if (id == CustomVoiceSpeakerComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                customVoiceSpeakerCombo_, CB_GETCURSEL, 0, 0));
            if (!updatingControls_ && index >= 0)
            {
                wchar_t speaker[128]{};
                SendMessageW(customVoiceSpeakerCombo_, CB_GETLBTEXT, index,
                    reinterpret_cast<LPARAM>(speaker));
                config_->voice.customVoiceSpeaker = speaker;
                NotifyVoiceChanged();
            }
            return 0;
        }
        if (id == SeedModeComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                seedModeCombo_, CB_GETCURSEL, 0, 0));
            if (!updatingControls_ && index >= 0)
            {
                config_->voice.seedMode = index == 0
                    ? VoiceRuntimeConfig::SeedMode::Fixed
                    : VoiceRuntimeConfig::SeedMode::Random;
                UpdateAvailability();
                NotifyVoiceChanged();
            }
            return 0;
        }
        if (notification != BN_CLICKED) break;
        if (id == TtsEnabledCheckId)
        {
            config_->voice.enabled = SendMessageW(
                ttsEnabledCheck_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            UpdateAvailability();
            NotifyVoiceChanged();
            InvalidateRect(ttsEnabledCheck_, nullptr, FALSE);
        }
        else if (id == RefreshTtsButtonId && refreshTtsCallback_)
            refreshTtsCallback_();
        else if (id == ApplyVoiceButtonId && applyVoiceModelCallback_)
            applyVoiceModelCallback_();
        else if (id == PreviewVoiceButtonId && previewVoiceCallback_)
            previewVoiceCallback_();
        else if (id == RestoreVoiceBaselineButtonId)
            RestoreVerifiedBaseline();
        else break;
        return 0;
    }
    case WM_NOTIFY:
        return DrawTrackbar(lParam);
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void TtsTuningPage::CreateControls()
{
    auto create = [&](DWORD ex, const wchar_t* type, const wchar_t* text,
                      DWORD style, int id)
    {
        return CreateControl(instance_, windowHandle_, ex, type, text, style, id);
    };
    ttsEnabledCheck_ = create(0, L"BUTTON", L"启用语音",
        BS_AUTOCHECKBOX | WS_TABSTOP, TtsEnabledCheckId);
    ttsEngineLabel_ = create(0, L"STATIC", L"语音引擎", SS_LEFT, 0);
    ttsEngineValue_ = create(
        0, L"STATIC", L"  Qwen3-TTS", SS_LEFT | SS_CENTERIMAGE, 0);
    ttsModelLabel_ = create(0, L"STATIC", L"语音模型", SS_LEFT, 0);
    ttsModelCombo_ = create(0, L"COMBOBOX", L"",
        CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, TtsModelComboId);
    ttsSelectedLabel_ = create(0, L"STATIC", L"已选择模型：", SS_LEFT, 0);
    ttsSelectedValue_ = create(0, L"STATIC", L"", SS_LEFT, 0);
    voiceProfileLabel_ = create(0, L"STATIC", L"音色", SS_LEFT, 0);
    voiceProfileCombo_ = create(0, L"COMBOBOX", L"",
        CBS_DROPDOWNLIST | WS_TABSTOP, VoiceProfileComboId);
    customVoiceSpeakerLabel_ = create(0, L"STATIC", L"预置声线", SS_LEFT, 0);
    customVoiceSpeakerCombo_ = create(0, L"COMBOBOX", L"",
        CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, CustomVoiceSpeakerComboId);
    customVoiceInstructLabel_ = create(0, L"STATIC", L"风格指令", SS_LEFT, 0);
    customVoiceInstructEdit_ = create(0, L"EDIT", L"",
        ES_LEFT | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN
            | WS_TABSTOP,
        CustomVoiceInstructEditId);
    SendMessageW(customVoiceInstructEdit_, EM_SETLIMITTEXT, 4096, 0);
    SendMessageW(customVoiceInstructEdit_, EM_SETCUEBANNER, TRUE,
        reinterpret_cast<LPARAM>(L"可输入对风格、语气、情感等的描述性指令（可选）"));
    customVoiceInstructCount_ = create(
        0, L"STATIC", L"0 / 4096", SS_RIGHT, 0);
    refreshTtsButton_ = create(0, L"BUTTON", L"刷新模型",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, RefreshTtsButtonId);
    applyVoiceButton_ = create(0, L"BUTTON", L"应用语音模型",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ApplyVoiceButtonId);
    ttsStatusLabel_ = create(0, L"STATIC", L"状态：", SS_LEFT, 0);
    ttsStatusValue_ = create(
        0, L"STATIC", L"● 未启动", SS_LEFT | SS_CENTERIMAGE, 0);
    ttsEffectiveLabel_ = create(0, L"STATIC", L"当前运行模型", SS_LEFT, 0);
    ttsEffectiveValue_ = create(
        0, L"STATIC", L"无", SS_LEFT | SS_CENTERIMAGE, 0);
    volumeLabel_ = create(
        0, L"STATIC", L"音量（%）", SS_LEFTNOWORDWRAP, 0);
    volumeSlider_ = create(0, TRACKBAR_CLASSW, L"",
        TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, VolumeSliderId);
    volumeEdit_ = create(0, L"EDIT", L"",
        ES_CENTER | ES_AUTOHSCROLL | WS_TABSTOP, VolumeEditId);
    playbackRateLabel_ = create(
        0, L"STATIC", L"语速（x）", SS_LEFTNOWORDWRAP, 0);
    playbackRateSlider_ = create(0, TRACKBAR_CLASSW, L"",
        TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PlaybackRateSliderId);
    playbackRateEdit_ = create(0, L"EDIT", L"",
        ES_CENTER | ES_AUTOHSCROLL | WS_TABSTOP, PlaybackRateEditId);
    playbackRateSupport_ = create(
        0, L"STATIC", L"不支持", SS_LEFTNOWORDWRAP, 0);
    pitchLabel_ = create(
        0, L"STATIC", L"音调（半音）", SS_LEFTNOWORDWRAP, 0);
    pitchSlider_ = create(0, TRACKBAR_CLASSW, L"",
        TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PitchSliderId);
    pitchEdit_ = create(0, L"EDIT", L"",
        ES_CENTER | ES_AUTOHSCROLL | WS_TABSTOP, PitchEditId);
    pitchSupport_ = create(
        0, L"STATIC", L"不支持", SS_LEFTNOWORDWRAP, 0);
    expressivenessLabel_ = create(
        0, L"STATIC", L"表现力", SS_LEFTNOWORDWRAP, 0);
    expressivenessSlider_ = create(0, TRACKBAR_CLASSW, L"",
        TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, ExpressivenessSliderId);
    expressivenessEdit_ = create(0, L"EDIT", L"",
        ES_CENTER | ES_AUTOHSCROLL | WS_TABSTOP, ExpressivenessEditId);
    expressivenessHelp_ = create(0, L"STATIC",
        L"低值更稳定、克制；高值变化更多、随机性更强。\r\n"
        L"建议 0.60～1.20。",
        SS_LEFT, 0);
    previewVoiceButton_ = create(0, L"BUTTON", L"试听当前设置",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, PreviewVoiceButtonId);
    restoreVoiceBaselineButton_ = create(0, L"BUTTON", L"恢复已验收基线",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, RestoreVoiceBaselineButtonId);

    codecChunkFramesLabel_ = create(0, L"STATIC", L"Codec Chunk Frames", SS_LEFT, 0);
    codecChunkFramesEdit_ = create(0, L"EDIT", L"",
        ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, CodecChunkFramesEditId);
    codecChunkFramesHelp_ = create(0, L"STATIC",
        L"Streaming Codec 每次输出的码帧数。",
        SS_LEFT, 0);
    playbackPrebufferLabel_ = create(0, L"STATIC", L"播放预缓冲 (ms)", SS_LEFT, 0);
    playbackPrebufferEdit_ = create(0, L"EDIT", L"",
        ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, PlaybackPrebufferEditId);
    playbackPrebufferHelp_ = create(0, L"STATIC",
        L"开始播放前累计的 PCM 时长。增加可减少首包延迟，\r\n"
        L"但可能增加加载延迟。建议先在 80～120。",
        SS_LEFT, 0);
    streamingSummary_ = create(0, L"STATIC",
        L"Streaming 输出：按流式逐帧生成并输出，但可能增加首包延迟。建议先在 80～120。\r\n"
        L"Codec Chunk Frames=12 时建议预缓冲 1200～1600 ms。",
        SS_LEFT, 0);

    segmentationMinCharsLabel_ = create(0, L"STATIC", L"最小分段字数", SS_LEFT, 0);
    segmentationMinCharsEdit_ = create(0, L"EDIT", L"", ES_CENTER | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, SegmentationMinCharsEditId);
    segmentationMinCharsHelp_ = create(0, L"STATIC", L"达到该长度后开始优先寻找自然分段边界。", SS_LEFT, 0);
    segmentationTargetCharsLabel_ = create(0, L"STATIC", L"目标分段字数", SS_LEFT, 0);
    segmentationTargetCharsEdit_ = create(0, L"EDIT", L"", ES_CENTER | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, SegmentationTargetCharsEditId);
    segmentationTargetCharsHelp_ = create(0, L"STATIC", L"最希望形成的单段长度。", SS_LEFT, 0);
    segmentationSoftMaxCharsLabel_ = create(0, L"STATIC", L"软最大字数", SS_LEFT, 0);
    segmentationSoftMaxCharsEdit_ = create(0, L"EDIT", L"", ES_CENTER | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, SegmentationSoftMaxCharsEditId);
    segmentationSoftMaxCharsHelp_ = create(0, L"STATIC", L"超过目标后继续寻找边界，但通常不希望超过该长度。", SS_LEFT, 0);
    segmentationTailMergeMaxCharsLabel_ = create(0, L"STATIC", L"短尾合并最大字数", SS_LEFT, 0);
    segmentationTailMergeMaxCharsEdit_ = create(0, L"EDIT", L"", ES_CENTER | ES_AUTOHSCROLL | ES_NUMBER | WS_TABSTOP, SegmentationTailMergeMaxCharsEditId);
    segmentationTailMergeMaxCharsHelp_ = create(0, L"STATIC", L"最后剩余很短时，允许与上一段合并后的最大长度。", SS_LEFT, 0);

    temperatureLabel_ = create(0, L"STATIC", L"Temperature", SS_LEFT, 0);
    temperatureEdit_ = create(0, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, TemperatureEditId);
    temperatureHelp_ = create(0, L"STATIC", L"控制生成随机性，并与“表现力”双向同步。", SS_LEFT, 0);
    topKLabel_ = create(0, L"STATIC", L"Top-K", SS_LEFT, 0);
    topKEdit_ = create(0, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, TopKEditId);
    topKHelp_ = create(0, L"STATIC", L"每步只从概率最高的 K 个候选中采样。", SS_LEFT, 0);
    topPLabel_ = create(0, L"STATIC", L"Top-P", SS_LEFT, 0);
    topPEdit_ = create(0, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, TopPEditId);
    topPHelp_ = create(0, L"STATIC", L"限制累计概率候选范围。", SS_LEFT, 0);
    repetitionPenaltyLabel_ = create(0, L"STATIC", L"重复抑制", SS_LEFT, 0);
    repetitionPenaltyEdit_ = create(0, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, RepetitionPenaltyEditId);
    repetitionPenaltyHelp_ = create(0, L"STATIC", L"较高值会更强地抑制重复。", SS_LEFT, 0);
    seedModeLabel_ = create(0, L"STATIC", L"Seed Mode", SS_LEFT, 0);
    seedModeCombo_ = create(0, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, SeedModeComboId);
    seedLabel_ = create(0, L"STATIC", L"Fixed Seed", SS_LEFT, 0);
    seedEdit_ = create(0, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, SeedEditId);
    seedHelp_ = create(0, L"STATIC", L"Random 时每次 Speak 解析一次新 seed。", SS_LEFT, 0);
    subtalkerTemperatureLabel_ = create(0, L"STATIC", L"Subtalker Temp", SS_LEFT, 0);
    subtalkerTemperatureEdit_ = create(0, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, SubtalkerTemperatureEditId);
    subtalkerTemperatureHelp_ = create(0, L"STATIC", L"Code Predictor 采样温度。", SS_LEFT, 0);
    subtalkerTopKLabel_ = create(0, L"STATIC", L"Subtalker Top-K", SS_LEFT, 0);
    subtalkerTopKEdit_ = create(0, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, SubtalkerTopKEditId);
    subtalkerTopKHelp_ = create(0, L"STATIC", L"Code Predictor Top-K。", SS_LEFT, 0);
    subtalkerTopPLabel_ = create(0, L"STATIC", L"Subtalker Top-P", SS_LEFT, 0);
    subtalkerTopPEdit_ = create(0, L"EDIT", L"", ES_LEFT | ES_AUTOHSCROLL | WS_TABSTOP, SubtalkerTopPEditId);
    subtalkerTopPHelp_ = create(0, L"STATIC", L"Code Predictor Top-P。", SS_LEFT, 0);

    framedControls_ = {ttsEngineValue_};
    helpControls_ = {
        expressivenessHelp_, codecChunkFramesHelp_, playbackPrebufferHelp_,
        streamingSummary_, segmentationMinCharsHelp_, segmentationTargetCharsHelp_,
        segmentationSoftMaxCharsHelp_, segmentationTailMergeMaxCharsHelp_,
        temperatureHelp_, topKHelp_, topPHelp_, repetitionPenaltyHelp_, seedHelp_,
        subtalkerTemperatureHelp_, subtalkerTopKHelp_, subtalkerTopPHelp_,
        playbackRateSupport_, pitchSupport_};

    const std::array<HWND, 19> editControls{
        customVoiceInstructEdit_, volumeEdit_, playbackRateEdit_, pitchEdit_,
        expressivenessEdit_, codecChunkFramesEdit_, playbackPrebufferEdit_,
        segmentationMinCharsEdit_, segmentationTargetCharsEdit_,
        segmentationSoftMaxCharsEdit_, segmentationTailMergeMaxCharsEdit_,
        temperatureEdit_, topKEdit_, topPEdit_, repetitionPenaltyEdit_,
        seedEdit_, subtalkerTemperatureEdit_, subtalkerTopKEdit_,
        subtalkerTopPEdit_};
    for (HWND editControl : editControls)
    {
        RuntimeUiTheme::StyleEdit(editControl);
        SendMessageW(editControl, EM_SETMARGINS,
            EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(
                Dip(9, RuntimeUiTheme::GetLayoutDpi(windowHandle_)),
                Dip(7, RuntimeUiTheme::GetLayoutDpi(windowHandle_))));
    }
    const std::array<HWND, 4> comboControls{
        ttsModelCombo_, voiceProfileCombo_, customVoiceSpeakerCombo_,
        seedModeCombo_};
    for (HWND comboControl : comboControls)
    {
        RuntimeUiTheme::StyleComboBox(comboControl);
        SendMessageW(comboControl, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1),
            Dip(25, RuntimeUiTheme::GetLayoutDpi(windowHandle_)));
        SendMessageW(comboControl, CB_SETITEMHEIGHT, 0,
            Dip(25, RuntimeUiTheme::GetLayoutDpi(windowHandle_)));
    }
    RuntimeUiTheme::StyleCheckControl(ttsEnabledCheck_, true);
    const std::array<HWND, 4> actionButtons{
        refreshTtsButton_, applyVoiceButton_, previewVoiceButton_,
        restoreVoiceBaselineButton_};
    for (HWND actionButton : actionButtons)
        RuntimeUiTheme::StyleOwnerDrawButton(actionButton);

    SendMessageW(volumeSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 150));
    SendMessageW(volumeSlider_, TBM_SETTICFREQ, 10, 0);
    SendMessageW(playbackRateSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(75, 125));
    SendMessageW(playbackRateSlider_, TBM_SETTICFREQ, 5, 0);
    SendMessageW(pitchSlider_, TBM_SETRANGEMIN, TRUE, -40);
    SendMessageW(pitchSlider_, TBM_SETRANGEMAX, TRUE, 40);
    SendMessageW(pitchSlider_, TBM_SETTICFREQ, 10, 0);
    SendMessageW(expressivenessSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(10, 200));
    SendMessageW(expressivenessSlider_, TBM_SETTICFREQ, 10, 0);
    const std::array<HWND, 4> trackbarControls{
        volumeSlider_, playbackRateSlider_, pitchSlider_,
        expressivenessSlider_};
    for (HWND trackbarControl : trackbarControls)
        RuntimeUiTheme::StyleTrackbar(trackbarControl);
    SendMessageW(seedModeCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Fixed"));
    SendMessageW(seedModeCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Random"));
    assert(GetParent(ttsModelCombo_) == windowHandle_);
    assert(GetParent(customVoiceSpeakerCombo_) == windowHandle_);
    assert(GetParent(temperatureEdit_) == windowHandle_);
    assert(GetParent(topKEdit_) == windowHandle_);
    assert(GetParent(topPEdit_) == windowHandle_);
    assert(GetParent(seedEdit_) == windowHandle_);
    assert(GetParent(codecChunkFramesEdit_) == windowHandle_);
    assert(GetParent(segmentationMinCharsEdit_) == windowHandle_);
    assert(GetParent(segmentationTailMergeMaxCharsHelp_) == windowHandle_);
}

void TtsTuningPage::Paint(HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(windowHandle_, &client);
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    RuntimeUiTheme::Fill(deviceContext, client, RuntimeUiTheme::Background);
    for (const RECT& card : cardRectangles_)
        RuntimeUiTheme::DrawCard(deviceContext, card, dpi);

    const std::array<std::wstring_view, 5> titles{
        L"语音模型", L"采样设置", L"声音效果",
        L"流式输出", L"长文本分段"};
    for (std::size_t index = 0; index < cardRectangles_.size(); ++index)
    {
        RECT title = cardRectangles_[index];
        title.left += Dip(22, dpi);
        title.right -= Dip(22, dpi);
        title.top += Dip(16, dpi);
        title.bottom = title.top + Dip(22, dpi);
        RuntimeUiTheme::DrawSectionTitle(
            deviceContext, title, titles[index], sectionTitleFont_, dpi);
    }

    if (iconFont_ != nullptr)
    {
        const std::array<const wchar_t*, 4> effectIcons{
            L"\xE767", L"\xE945", L"\xE8D4", L"\xE7F8"};
        const HGDIOBJ oldFont = SelectObject(deviceContext, iconFont_);
        SetBkMode(deviceContext, TRANSPARENT);
        SetTextColor(deviceContext, RuntimeUiTheme::MutedText);
        for (std::size_t index = 0; index < effectIcons.size(); ++index)
        {
            RECT iconRectangle{
                cardRectangles_[2].left + Dip(22, dpi),
                cardRectangles_[2].top + Dip(50, dpi)
                    + static_cast<int>(index) * Dip(35, dpi),
                cardRectangles_[2].left + Dip(43, dpi),
                cardRectangles_[2].top + Dip(78, dpi)
                    + static_cast<int>(index) * Dip(35, dpi)};
            DrawTextW(deviceContext, effectIcons[index], -1, &iconRectangle,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(deviceContext, oldFont);
    }

    DrawInputFrames(deviceContext, dpi);
}

void TtsTuningPage::DrawOwnerDrawButton(
    const DRAWITEMSTRUCT& item) noexcept
{
    if (item.CtlType != ODT_BUTTON) return;
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    const bool enabled = IsWindowEnabled(item.hwndItem) != FALSE;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    const bool hot = (item.itemState & ODS_HOTLIGHT) != 0
        || RuntimeUiTheme::IsControlHot(item.hwndItem);

    if (item.CtlID == TtsEnabledCheckId)
    {
        RuntimeUiTheme::Fill(item.hDC, item.rcItem, RuntimeUiTheme::Surface);
        const bool checked = config_ != nullptr && config_->voice.enabled;
        RECT dot{
            item.rcItem.left + Dip(3, dpi),
            item.rcItem.top + (item.rcItem.bottom - item.rcItem.top) / 2
                - Dip(3, dpi),
            item.rcItem.left + Dip(9, dpi),
            item.rcItem.top + (item.rcItem.bottom - item.rcItem.top) / 2
                + Dip(3, dpi)};
        const COLORREF dotColor = checked
            ? RuntimeUiTheme::Success
            : RuntimeUiTheme::DisabledText;
        HBRUSH dotBrush = CreateSolidBrush(dotColor);
        HPEN dotPen = CreatePen(PS_SOLID, 1, dotColor);
        HGDIOBJ oldBrush = SelectObject(item.hDC, dotBrush);
        HGDIOBJ oldPen = SelectObject(item.hDC, dotPen);
        Ellipse(item.hDC, dot.left, dot.top, dot.right, dot.bottom);
        SelectObject(item.hDC, oldPen);
        SelectObject(item.hDC, oldBrush);
        DeleteObject(dotPen);
        DeleteObject(dotBrush);

        wchar_t text[64]{};
        GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
        RECT textRectangle = item.rcItem;
        textRectangle.left += Dip(20, dpi);
        textRectangle.right -= Dip(52, dpi);
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, RuntimeUiTheme::Text);
        HFONT font = reinterpret_cast<HFONT>(
            SendMessageW(item.hwndItem, WM_GETFONT, 0, 0));
        const HGDIOBJ oldFont = SelectObject(item.hDC, font);
        DrawTextW(item.hDC, text, -1, &textRectangle,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item.hDC, oldFont);

        const int trackWidth = Dip(36, dpi);
        const int trackHeight = Dip(20, dpi);
        RECT track{
            item.rcItem.right - trackWidth,
            item.rcItem.top + (item.rcItem.bottom - item.rcItem.top
                - trackHeight) / 2,
            item.rcItem.right,
            item.rcItem.top + (item.rcItem.bottom - item.rcItem.top
                + trackHeight) / 2};
        HPEN trackPen = CreatePen(PS_SOLID, 1,
            checked ? RuntimeUiTheme::Accent : RuntimeUiTheme::SliderTrack);
        HBRUSH trackBrush = CreateSolidBrush(
            checked ? RuntimeUiTheme::Accent : RuntimeUiTheme::SliderTrack);
        oldPen = SelectObject(item.hDC, trackPen);
        oldBrush = SelectObject(item.hDC, trackBrush);
        RoundRect(item.hDC, track.left, track.top, track.right, track.bottom,
            trackHeight, trackHeight);
        SelectObject(item.hDC, oldBrush);
        SelectObject(item.hDC, oldPen);
        DeleteObject(trackBrush);
        DeleteObject(trackPen);
        const int thumbSize = Dip(16, dpi);
        const int thumbLeft = checked
            ? track.right - thumbSize - Dip(2, dpi)
            : track.left + Dip(2, dpi);
        RECT thumb{
            thumbLeft,
            track.top + Dip(2, dpi),
            thumbLeft + thumbSize,
            track.top + Dip(2, dpi) + thumbSize};
        HPEN thumbPen = CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
        HBRUSH thumbBrush = CreateSolidBrush(RGB(255, 255, 255));
        oldPen = SelectObject(item.hDC, thumbPen);
        oldBrush = SelectObject(item.hDC, thumbBrush);
        Ellipse(item.hDC, thumb.left, thumb.top, thumb.right, thumb.bottom);
        SelectObject(item.hDC, oldBrush);
        SelectObject(item.hDC, oldPen);
        DeleteObject(thumbBrush);
        DeleteObject(thumbPen);
        return;
    }

    COLORREF background = RuntimeUiTheme::Surface;
    COLORREF border = RuntimeUiTheme::Accent;
    COLORREF foreground = RuntimeUiTheme::Accent;
    if (!enabled)
    {
        background = RuntimeUiTheme::SurfaceDisabled;
        border = RuntimeUiTheme::Border;
        foreground = RuntimeUiTheme::DisabledText;
    }
    else if (pressed)
    {
        background = RuntimeUiTheme::AccentTint;
        border = RuntimeUiTheme::AccentPressed;
    }
    else if (hot)
    {
        background = RuntimeUiTheme::AccentTint;
        border = RuntimeUiTheme::AccentHover;
    }
    if (enabled && focused)
        border = RuntimeUiTheme::BorderFocused;
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HBRUSH brush = CreateSolidBrush(background);
    const HGDIOBJ oldPen = SelectObject(item.hDC, pen);
    const HGDIOBJ oldBrush = SelectObject(item.hDC, brush);
    const int radius = Dip(8, dpi);
    RoundRect(item.hDC, item.rcItem.left, item.rcItem.top,
        item.rcItem.right, item.rcItem.bottom, radius, radius);
    SelectObject(item.hDC, oldBrush);
    SelectObject(item.hDC, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);

    const wchar_t* glyph = L"\xE72C";
    if (item.CtlID == ApplyVoiceButtonId) glyph = L"\xE73E";
    else if (item.CtlID == PreviewVoiceButtonId) glyph = L"\xE768";
    else if (item.CtlID == RestoreVoiceBaselineButtonId) glyph = L"\xE777";
    wchar_t text[128]{};
    GetWindowTextW(item.hwndItem, text, static_cast<int>(std::size(text)));
    RECT textRectangle = item.rcItem;
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, foreground);
    HFONT font = reinterpret_cast<HFONT>(
        SendMessageW(item.hwndItem, WM_GETFONT, 0, 0));
    HGDIOBJ oldFont = SelectObject(item.hDC, font);
    SIZE textSize{};
    GetTextExtentPoint32W(item.hDC, text,
        static_cast<int>(std::wcslen(text)), &textSize);
    const int iconWidth = Dip(17, dpi);
    const int groupWidth = iconWidth + Dip(8, dpi) + textSize.cx;
    RECT iconRectangle = item.rcItem;
    iconRectangle.left += std::max(0,
        static_cast<int>(
            item.rcItem.right - item.rcItem.left - groupWidth) / 2);
    iconRectangle.right = iconRectangle.left + iconWidth;
    textRectangle.left = iconRectangle.right + Dip(8, dpi);
    textRectangle.right = textRectangle.left + textSize.cx;
    if (iconFont_ != nullptr)
    {
        SelectObject(item.hDC, iconFont_);
        DrawTextW(item.hDC, glyph, -1, &iconRectangle,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(item.hDC, font);
    DrawTextW(item.hDC, text, -1, &textRectangle,
        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(item.hDC, oldFont);
}

LRESULT TtsTuningPage::DrawTrackbar(LPARAM notification) noexcept
{
    auto* customDraw = reinterpret_cast<NMCUSTOMDRAW*>(notification);
    if (customDraw == nullptr || customDraw->hdr.code != NM_CUSTOMDRAW)
        return 0;
    const HWND trackbar = customDraw->hdr.hwndFrom;
    if (trackbar != volumeSlider_ && trackbar != playbackRateSlider_
        && trackbar != pitchSlider_ && trackbar != expressivenessSlider_)
    {
        return 0;
    }
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    if (customDraw->dwDrawStage == CDDS_PREPAINT)
    {
        RECT client{};
        GetClientRect(trackbar, &client);
        RuntimeUiTheme::Fill(
            customDraw->hdc, client, RuntimeUiTheme::Surface);
        return CDRF_NOTIFYITEMDRAW;
    }
    if (customDraw->dwDrawStage != CDDS_ITEMPREPAINT)
        return CDRF_DODEFAULT;

    if (customDraw->dwItemSpec == TBCD_CHANNEL)
    {
        RECT client{};
        GetClientRect(trackbar, &client);
        const int left = Dip(7, dpi);
        const int right = std::max(
            left + 1, static_cast<int>(client.right) - Dip(7, dpi));
        const int trackY = Dip(12, dpi);
        RECT track{left, trackY - Dip(1, dpi), right, trackY + Dip(2, dpi)};
        RuntimeUiTheme::Fill(
            customDraw->hdc, track, RuntimeUiTheme::SliderTrack);
        const int minimum = static_cast<int>(
            SendMessageW(trackbar, TBM_GETRANGEMIN, 0, 0));
        const int maximum = static_cast<int>(
            SendMessageW(trackbar, TBM_GETRANGEMAX, 0, 0));
        const int position = static_cast<int>(
            SendMessageW(trackbar, TBM_GETPOS, 0, 0));
        const int fillRight = maximum > minimum
            ? left + MulDiv(position - minimum, right - left, maximum - minimum)
            : left;
        track.right = std::clamp(fillRight, left, right);
        RuntimeUiTheme::Fill(customDraw->hdc, track,
            IsWindowEnabled(trackbar)
                ? RuntimeUiTheme::Accent
                : RuntimeUiTheme::DisabledText);
        return CDRF_SKIPDEFAULT;
    }
    if (customDraw->dwItemSpec == TBCD_THUMB)
    {
        RECT thumb = customDraw->rc;
        const int centerX = (thumb.left + thumb.right) / 2;
        const int centerY = Dip(12, dpi);
        const int radius = Dip(6, dpi);
        thumb = RECT{centerX - radius, centerY - radius,
            centerX + radius, centerY + radius};
        const COLORREF thumbColor = IsWindowEnabled(trackbar)
            ? RuntimeUiTheme::Accent
            : RuntimeUiTheme::DisabledText;
        HPEN pen = CreatePen(PS_SOLID, 1, thumbColor);
        HBRUSH brush = CreateSolidBrush(thumbColor);
        const HGDIOBJ oldPen = SelectObject(customDraw->hdc, pen);
        const HGDIOBJ oldBrush = SelectObject(customDraw->hdc, brush);
        Ellipse(customDraw->hdc,
            thumb.left, thumb.top, thumb.right, thumb.bottom);
        SelectObject(customDraw->hdc, oldBrush);
        SelectObject(customDraw->hdc, oldPen);
        DeleteObject(brush);
        DeleteObject(pen);
        return CDRF_SKIPDEFAULT;
    }
    if (customDraw->dwItemSpec == TBCD_TICS)
    {
        RECT client{};
        GetClientRect(trackbar, &client);
        const int left = Dip(7, dpi);
        const int right = std::max(
            left + 1, static_cast<int>(client.right) - Dip(7, dpi));
        for (int index = 0; index <= 10; ++index)
        {
            const int x = left + MulDiv(index, right - left, 10);
            RECT tick{x, Dip(23, dpi), x + Dip(1, dpi), Dip(24, dpi)};
            RuntimeUiTheme::Fill(
                customDraw->hdc, tick, RuntimeUiTheme::SliderTrack);
        }
        return CDRF_SKIPDEFAULT;
    }
    return CDRF_DODEFAULT;
}

void TtsTuningPage::DrawInputFrames(
    HDC deviceContext,
    unsigned int dpi) noexcept
{
    for (HWND control : framedControls_)
    {
        if (control == nullptr || !IsWindowVisible(control)) continue;
        RECT rectangle{};
        GetWindowRect(control, &rectangle);
        MapWindowPoints(HWND_DESKTOP, windowHandle_,
            reinterpret_cast<POINT*>(&rectangle), 2);
        wchar_t className[32]{};
        GetClassNameW(control, className, static_cast<int>(std::size(className)));
        if (_wcsicmp(className, L"COMBOBOX") == 0)
            rectangle.bottom = rectangle.top + Dip(32, dpi);
        InflateRect(&rectangle, Dip(1, dpi), Dip(1, dpi));
        RuntimeUiTheme::DrawControlFrame(
            deviceContext,
            rectangle,
            dpi,
            IsWindowEnabled(control) != FALSE,
            GetFocus() == control);
    }
}

bool TtsTuningPage::IsHelpControl(HWND control) const noexcept
{
    return std::find(helpControls_.begin(), helpControls_.end(), control)
        != helpControls_.end();
}

void TtsTuningPage::UpdateInstructCount() noexcept
{
    if (customVoiceInstructEdit_ == nullptr
        || customVoiceInstructCount_ == nullptr)
    {
        return;
    }
    wchar_t text[32]{};
    std::swprintf(text, std::size(text), L"%d / 4096",
        GetWindowTextLengthW(customVoiceInstructEdit_));
    SetWindowTextW(customVoiceInstructCount_, text);
}

void TtsTuningPage::PopulateModels() noexcept
{
    if (windowHandle_ == nullptr || config_ == nullptr) return;
    SendMessageW(ttsModelCombo_, CB_RESETCONTENT, 0, 0);
    std::filesystem::path configuredModel;
    try
    {
        configuredModel = ResolveInstallRelativePath(
            installRoot_,
            config_->voice.modelDir);
    }
    catch (...)
    {
        configuredModel = config_->voice.modelDir;
    }
    int selected = -1;
    for (std::size_t index = 0; index < models_.size(); ++index)
    {
        SendMessageW(ttsModelCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(models_[index].displayName.c_str()));
        if (PathsEqual(models_[index].modelDir, configuredModel))
        {
            selected = static_cast<int>(index);
        }
    }
    SendMessageW(ttsModelCombo_, CB_SETCURSEL, selected, 0);
    UpdateVoiceSelectionText();
}

void TtsTuningPage::PopulateCustomVoiceSpeakers() noexcept
{
    SendMessageW(customVoiceSpeakerCombo_, CB_RESETCONTENT, 0, 0);
    int selected = -1;
    for (std::size_t index = 0; index < CustomVoiceSpeakers.size(); ++index)
    {
        const wchar_t* speaker = CustomVoiceSpeakers[index];
        SendMessageW(customVoiceSpeakerCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(speaker));
        if (_wcsicmp(speaker, config_->voice.customVoiceSpeaker.c_str()) == 0)
            selected = static_cast<int>(index);
    }
    if (selected < 0 && !config_->voice.customVoiceSpeaker.empty())
    {
        selected = static_cast<int>(SendMessageW(
            customVoiceSpeakerCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(config_->voice.customVoiceSpeaker.c_str())));
    }
    SendMessageW(customVoiceSpeakerCombo_, CB_SETCURSEL, selected, 0);
}

void TtsTuningPage::UpdateVoiceSelectionText() noexcept
{
    std::wstring selected = L"无";
    if (config_ != nullptr && !config_->voice.modelDir.empty())
        selected = config_->voice.modelDir.filename().wstring();
    SetWindowTextW(ttsSelectedValue_, selected.c_str());
}

void TtsTuningPage::UpdateControls() noexcept
{
    const VoiceRuntimeConfig& voice = config_->voice;
    PopulateCustomVoiceSpeakers();
    SetWindowTextW(customVoiceInstructEdit_, voice.customVoiceInstruct.c_str());
    UpdateInstructCount();
    SendMessageW(volumeSlider_, TBM_SETPOS, TRUE, std::lround(voice.volume * 100.0f));
    SetFloatText(volumeEdit_, voice.volume * 100.0f, 0);
    SendMessageW(playbackRateSlider_, TBM_SETPOS, TRUE,
        std::lround(voice.playbackRate * 100.0f));
    SetFloatText(playbackRateEdit_, voice.playbackRate, 2);
    SendMessageW(pitchSlider_, TBM_SETPOS, TRUE,
        std::lround(voice.pitchSemitones * 10.0f));
    SetFloatText(pitchEdit_, voice.pitchSemitones, 2);
    SendMessageW(expressivenessSlider_, TBM_SETPOS, TRUE,
        std::lround(voice.temperature * 100.0f));
    SetFloatText(expressivenessEdit_, voice.temperature, 2);
    SetFloatText(temperatureEdit_, voice.temperature, 2);
    SetIntegerText(topKEdit_, static_cast<std::uint32_t>(voice.topK));
    SetFloatText(topPEdit_, voice.topP, 2);
    SetFloatText(repetitionPenaltyEdit_, voice.repetitionPenalty, 2);
    SetFloatText(subtalkerTemperatureEdit_, voice.subtalkerTemperature, 2);
    SetIntegerText(subtalkerTopKEdit_, voice.subtalkerTopK);
    SetFloatText(subtalkerTopPEdit_, voice.subtalkerTopP, 2);
    SetIntegerText(codecChunkFramesEdit_, voice.codecChunkFrames);
    SetIntegerText(playbackPrebufferEdit_, voice.playbackPrebufferMs);
    SetIntegerText(segmentationMinCharsEdit_, voice.segmentationMinChars);
    SetIntegerText(segmentationTargetCharsEdit_, voice.segmentationTargetChars);
    SetIntegerText(segmentationSoftMaxCharsEdit_, voice.segmentationSoftMaxChars);
    SetIntegerText(segmentationTailMergeMaxCharsEdit_, voice.segmentationTailMergeMaxChars);
    SendMessageW(seedModeCombo_, CB_SETCURSEL,
        voice.seedMode == VoiceRuntimeConfig::SeedMode::Fixed ? 0 : 1, 0);
    SetIntegerText(seedEdit_, static_cast<std::uint64_t>(voice.seed));
}

void TtsTuningPage::UpdateAvailability() noexcept
{
    if (windowHandle_ == nullptr || config_ == nullptr) return;
    std::filesystem::path resolvedModel;
    try
    {
        resolvedModel = ResolveInstallRelativePath(
            installRoot_,
            config_->voice.modelDir);
    }
    catch (...)
    {
        resolvedModel = config_->voice.modelDir;
    }
    const TtsModelKind modelKind = TtsModelRegistry::GetModelKind(resolvedModel);
    const bool isBaseVoiceClone = modelKind == TtsModelKind::BaseVoiceClone;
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
    EnableWindow(seedEdit_,
        config_->voice.seedMode == VoiceRuntimeConfig::SeedMode::Fixed);
    EnableWindow(previewVoiceButton_,
        runtimeStatus_ == TtsRuntimeStatus::Ready && config_->voice.enabled);
}

void TtsTuningPage::HandleSliderChanged(HWND slider) noexcept
{
    if (updatingControls_ || slider == nullptr) return;
    updatingControls_ = true;
    if (slider == volumeSlider_)
    {
        config_->voice.volume = static_cast<float>(
            SendMessageW(slider, TBM_GETPOS, 0, 0)) / 100.0f;
        SetFloatText(volumeEdit_, config_->voice.volume * 100.0f, 0);
    }
    else if (slider == playbackRateSlider_)
    {
        config_->voice.playbackRate = static_cast<float>(
            SendMessageW(slider, TBM_GETPOS, 0, 0)) / 100.0f;
        SetFloatText(playbackRateEdit_, config_->voice.playbackRate, 2);
    }
    else if (slider == pitchSlider_)
    {
        config_->voice.pitchSemitones = static_cast<float>(
            SendMessageW(slider, TBM_GETPOS, 0, 0)) / 10.0f;
        SetFloatText(pitchEdit_, config_->voice.pitchSemitones, 2);
    }
    else if (slider == expressivenessSlider_)
    {
        config_->voice.temperature = static_cast<float>(
            SendMessageW(slider, TBM_GETPOS, 0, 0)) / 100.0f;
        SetFloatText(expressivenessEdit_, config_->voice.temperature, 2);
        SetFloatText(temperatureEdit_, config_->voice.temperature, 2);
    }
    else
    {
        updatingControls_ = false;
        return;
    }
    InvalidateRect(slider, nullptr, FALSE);
    updatingControls_ = false;
    NotifyVoiceChanged();
}

void TtsTuningPage::HandleEditChanged(int id) noexcept
{
    if (updatingControls_ || config_ == nullptr) return;
    if (id == CustomVoiceInstructEditId)
    {
        config_->voice.customVoiceInstruct = GetControlText(customVoiceInstructEdit_);
        NotifyVoiceChanged();
        return;
    }
    if (id == SeedEditId)
    {
        std::int64_t seed = 0;
        if (!TryReadNonNegativeInt64(seedEdit_, seed)) return;
        config_->voice.seed = seed;
        NotifyVoiceChanged();
        return;
    }
    if (id == SegmentationMinCharsEditId || id == SegmentationTargetCharsEditId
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
            || !TryReadUint32(segmentationTailMergeMaxCharsEdit_, tailMergeMaxChars)
            || !VoiceRuntimeConfig::AreSegmentationSettingsValid(
                static_cast<int>(minChars), static_cast<int>(targetChars),
                static_cast<int>(softMaxChars), static_cast<int>(tailMergeMaxChars)))
        {
            return;
        }
        config_->voice.segmentationMinChars = static_cast<int>(minChars);
        config_->voice.segmentationTargetChars = static_cast<int>(targetChars);
        config_->voice.segmentationSoftMaxChars = static_cast<int>(softMaxChars);
        config_->voice.segmentationTailMergeMaxChars = static_cast<int>(tailMergeMaxChars);
        NotifyVoiceChanged();
        return;
    }
    if (id == TopKEditId || id == SubtalkerTopKEditId
        || id == CodecChunkFramesEditId || id == PlaybackPrebufferEditId)
    {
        HWND edit = id == TopKEditId ? topKEdit_
            : (id == SubtalkerTopKEditId ? subtalkerTopKEdit_
            : (id == CodecChunkFramesEditId ? codecChunkFramesEdit_
                                             : playbackPrebufferEdit_));
        std::uint32_t value = 0;
        if (!TryReadUint32(edit, value)) return;
        if (id == TopKEditId)
        {
            if (value < static_cast<std::uint32_t>(VoiceRuntimeConfig::MinimumTopK)
                || value > static_cast<std::uint32_t>(VoiceRuntimeConfig::MaximumTopK)) return;
            config_->voice.topK = static_cast<int>(value);
        }
        else if (id == SubtalkerTopKEditId)
        {
            if (value < static_cast<std::uint32_t>(VoiceRuntimeConfig::MinimumSubtalkerTopK)
                || value > static_cast<std::uint32_t>(VoiceRuntimeConfig::MaximumSubtalkerTopK)) return;
            config_->voice.subtalkerTopK = static_cast<int>(value);
        }
        else if (id == CodecChunkFramesEditId)
        {
            if (value < static_cast<std::uint32_t>(VoiceRuntimeConfig::MinimumCodecChunkFrames)
                || value > static_cast<std::uint32_t>(VoiceRuntimeConfig::MaximumCodecChunkFrames)) return;
            config_->voice.codecChunkFrames = static_cast<int>(value);
        }
        else
        {
            if (value > static_cast<std::uint32_t>(VoiceRuntimeConfig::MaximumPlaybackPrebufferMs)) return;
            config_->voice.playbackPrebufferMs = static_cast<int>(value);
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
    else if (id == SubtalkerTopPEditId)
    {
        edit = subtalkerTopPEdit_;
        minimum = VoiceRuntimeConfig::MinimumSubtalkerTopP;
        maximum = VoiceRuntimeConfig::MaximumSubtalkerTopP;
    }
    else return;
    float value = 0.0f;
    if (!TryReadFloat(edit, value) || value < minimum || value > maximum) return;
    updatingControls_ = true;
    if (id == VolumeEditId)
    {
        config_->voice.volume = value / 100.0f;
        SendMessageW(volumeSlider_, TBM_SETPOS, TRUE, std::lround(value));
    }
    else if (id == PlaybackRateEditId)
    {
        config_->voice.playbackRate = value;
        SendMessageW(playbackRateSlider_, TBM_SETPOS, TRUE, std::lround(value * 100.0f));
    }
    else if (id == PitchEditId)
    {
        config_->voice.pitchSemitones = value;
        SendMessageW(pitchSlider_, TBM_SETPOS, TRUE, std::lround(value * 10.0f));
    }
    else if (id == ExpressivenessEditId || id == TemperatureEditId)
    {
        config_->voice.temperature = value;
        SendMessageW(expressivenessSlider_, TBM_SETPOS, TRUE, std::lround(value * 100.0f));
        SetFloatText(expressivenessEdit_, value, 2);
        SetFloatText(temperatureEdit_, value, 2);
    }
    else if (id == TopPEditId) config_->voice.topP = value;
    else if (id == RepetitionPenaltyEditId) config_->voice.repetitionPenalty = value;
    else if (id == SubtalkerTemperatureEditId) config_->voice.subtalkerTemperature = value;
    else config_->voice.subtalkerTopP = value;
    updatingControls_ = false;
    NotifyVoiceChanged();
}

void TtsTuningPage::RestoreEditValue(int id) noexcept
{
    if (config_ == nullptr) return;
    const VoiceRuntimeConfig& voice = config_->voice;
    HWND edit = nullptr;
    updatingControls_ = true;
    switch (id)
    {
    case CustomVoiceInstructEditId:
        edit = customVoiceInstructEdit_;
        SetWindowTextW(edit, voice.customVoiceInstruct.c_str());
        UpdateInstructCount();
        break;
    case VolumeEditId:
        edit = volumeEdit_;
        SetFloatText(edit, voice.volume * 100.0f, 0);
        break;
    case PlaybackRateEditId:
        edit = playbackRateEdit_;
        SetFloatText(edit, voice.playbackRate, 2);
        break;
    case PitchEditId:
        edit = pitchEdit_;
        SetFloatText(edit, voice.pitchSemitones, 2);
        break;
    case ExpressivenessEditId:
        edit = expressivenessEdit_;
        SetFloatText(edit, voice.temperature, 2);
        break;
    case TemperatureEditId:
        edit = temperatureEdit_;
        SetFloatText(edit, voice.temperature, 2);
        break;
    case TopKEditId:
        edit = topKEdit_;
        SetIntegerText(edit, static_cast<std::uint32_t>(voice.topK));
        break;
    case TopPEditId:
        edit = topPEdit_;
        SetFloatText(edit, voice.topP, 2);
        break;
    case RepetitionPenaltyEditId:
        edit = repetitionPenaltyEdit_;
        SetFloatText(edit, voice.repetitionPenalty, 2);
        break;
    case SeedEditId:
        edit = seedEdit_;
        SetIntegerText(edit, static_cast<std::uint64_t>(voice.seed));
        break;
    case SubtalkerTemperatureEditId:
        edit = subtalkerTemperatureEdit_;
        SetFloatText(edit, voice.subtalkerTemperature, 2);
        break;
    case SubtalkerTopKEditId:
        edit = subtalkerTopKEdit_;
        SetIntegerText(edit, voice.subtalkerTopK);
        break;
    case SubtalkerTopPEditId:
        edit = subtalkerTopPEdit_;
        SetFloatText(edit, voice.subtalkerTopP, 2);
        break;
    case CodecChunkFramesEditId:
        edit = codecChunkFramesEdit_;
        SetIntegerText(edit, voice.codecChunkFrames);
        break;
    case PlaybackPrebufferEditId:
        edit = playbackPrebufferEdit_;
        SetIntegerText(edit, voice.playbackPrebufferMs);
        break;
    case SegmentationMinCharsEditId:
        edit = segmentationMinCharsEdit_;
        SetIntegerText(edit, voice.segmentationMinChars);
        break;
    case SegmentationTargetCharsEditId:
        edit = segmentationTargetCharsEdit_;
        SetIntegerText(edit, voice.segmentationTargetChars);
        break;
    case SegmentationSoftMaxCharsEditId:
        edit = segmentationSoftMaxCharsEdit_;
        SetIntegerText(edit, voice.segmentationSoftMaxChars);
        break;
    case SegmentationTailMergeMaxCharsEditId:
        edit = segmentationTailMergeMaxCharsEdit_;
        SetIntegerText(edit, voice.segmentationTailMergeMaxChars);
        break;
    default:
        break;
    }
    updatingControls_ = false;
    if (edit != nullptr) InvalidateRect(edit, nullptr, FALSE);
}

void TtsTuningPage::NotifyVoiceChanged() noexcept
{
    config_->Validate();
    if (voiceChangedCallback_) voiceChangedCallback_(config_->voice);
}

void TtsTuningPage::RestoreVerifiedBaseline() noexcept
{
    VoiceRuntimeConfig& voice = config_->voice;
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
    voice.segmentationMinChars = VoiceRuntimeConfig::DefaultSegmentationMinChars;
    voice.segmentationTargetChars = VoiceRuntimeConfig::DefaultSegmentationTargetChars;
    voice.segmentationSoftMaxChars = VoiceRuntimeConfig::DefaultSegmentationSoftMaxChars;
    voice.segmentationTailMergeMaxChars = VoiceRuntimeConfig::DefaultSegmentationTailMergeMaxChars;
    voice.seedMode = VoiceRuntimeConfig::SeedMode::Fixed;
    voice.seed = VoiceRuntimeConfig::DefaultSeed;
    updatingControls_ = true;
    UpdateControls();
    updatingControls_ = false;
    UpdateAvailability();
    NotifyVoiceChanged();
}
