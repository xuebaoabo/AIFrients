#include "platform/windows/CharacterTuningPage.h"

#include "platform/windows/DisplayMonitorInfo.h"
#include "platform/windows/RuntimeUiTheme.h"

#include <CommCtrl.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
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
constexpr wchar_t PageClassName[] = L"AIFriendsCharacterTuningPage";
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
constexpr int LifeEnabledToggleId = 401;
constexpr int LifeEditFirstId = 410;
constexpr int LifeEditCount = 6;
constexpr int LifeEditLastId = LifeEditFirstId + LifeEditCount - 1;
constexpr int RoamEditFirstId = 420;
constexpr int RoamEditCount = 3;
constexpr int RoamEditLastId = RoamEditFirstId + RoamEditCount - 1;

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
        ThrowLastError("CreateWindowExW for Character Tuning control failed");
    assert(GetParent(control) == parent);
    return control;
}

void SetFloatText(HWND edit, float value, int decimals) noexcept
{
    wchar_t text[64]{};
    const wchar_t* format = decimals == 3
        ? L"%.3f"
        : (decimals == 2 ? L"%.2f" : (decimals == 1 ? L"%.1f" : L"%.0f"));
    std::swprintf(text, std::size(text), format, value);
    SetWindowTextW(edit, text);
}

void SetIntText(HWND edit, int value) noexcept
{
    wchar_t text[64]{};
    std::swprintf(text, std::size(text), L"%d", value);
    SetWindowTextW(edit, text);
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

bool TryReadPositiveInt(HWND edit, int& value) noexcept
{
    wchar_t text[64]{};
    if (GetWindowTextW(edit, text, static_cast<int>(std::size(text))) <= 0)
        return false;
    wchar_t* end = nullptr;
    const long long parsed = std::wcstoll(text, &end, 10);
    while (end != nullptr && *end == L' ') ++end;
    if (end == nullptr || end == text || *end != L'\0'
        || parsed <= 0
        || parsed > std::numeric_limits<int>::max())
    {
        return false;
    }
    value = static_cast<int>(parsed);
    return true;
}

BOOL CALLBACK SetChildFont(HWND child, LPARAM font) noexcept
{
    SendMessageW(child, WM_SETFONT, static_cast<WPARAM>(font), TRUE);
    return TRUE;
}
}

CharacterTuningPage::~CharacterTuningPage()
{
    Destroy();
}

void CharacterTuningPage::Create(
    HINSTANCE instance,
    HWND parent,
    AIFriendsRuntimeConfig& config)
{
    if (windowHandle_ != nullptr)
        throw std::logic_error("Character Tuning Page already owns an HWND.");
    instance_ = instance;
    config_ = &config;
    INITCOMMONCONTROLSEX controls{};
    controls.dwSize = sizeof(controls);
    controls.dwICC = ICC_BAR_CLASSES;
    if (!InitCommonControlsEx(&controls))
        ThrowLastError("InitCommonControlsEx for Character Tuning Page failed");
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = &CharacterTuningPage::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = PageClassName;
    if (RegisterClassExW(&windowClass) == 0)
        ThrowLastError("RegisterClassExW for Character Tuning Page failed");
    windowClassRegistered_ = true;
    windowHandle_ = CreateWindowExW(
        WS_EX_CONTROLPARENT, PageClassName, L"",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, 1, 1, parent, nullptr, instance_, this);
    if (windowHandle_ == nullptr)
        ThrowLastError("CreateWindowExW for Character Tuning Page failed");
    assert(GetParent(windowHandle_) == parent);
}

void CharacterTuningPage::Destroy() noexcept
{
    placementChangedCallback_ = {};
    desktopChangedCallback_ = {};
    motionChangedCallback_ = {};
    lifeChangedCallback_ = {};
    roamChangedCallback_ = {};
    previewCallback_ = {};
    resumeRuntimeCallback_ = {};
    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
        DestroyWindow(windowHandle_);
    windowHandle_ = nullptr;
    if (surfaceBrush_ != nullptr) DeleteObject(surfaceBrush_);
    if (sectionTitleFont_ != nullptr) DeleteObject(sectionTitleFont_);
    if (iconFont_ != nullptr) DeleteObject(iconFont_);
    surfaceBrush_ = nullptr;
    sectionTitleFont_ = nullptr;
    iconFont_ = nullptr;
    desktopMonitorDevices_.clear();
    if (windowClassRegistered_ && instance_ != nullptr)
        UnregisterClassW(PageClassName, instance_);
    windowClassRegistered_ = false;
    instance_ = nullptr;
    config_ = nullptr;
}

void CharacterTuningPage::Show(bool visible) noexcept
{
    if (windowHandle_ != nullptr)
        ShowWindow(windowHandle_, visible ? SW_SHOW : SW_HIDE);
}

void CharacterTuningPage::Layout(
    int x,
    int y,
    int width,
    int height) noexcept
{
    if (windowHandle_ == nullptr) return;
    MoveWindow(windowHandle_, x, y, width, height, TRUE);
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    const int gap = Dip(16, dpi);
    const int compactGap = Dip(8, dpi);
    const int row = Dip(34, dpi);
    const int buttonHeight = Dip(40, dpi);
    const int padding = Dip(20, dpi);
    const int positionHeight = Dip(212, dpi);
    cardRectangles_[0] = RECT{0, 0, width, positionHeight};

    const int labelWidth = Dip(130, dpi);
    const int editWidth = Dip(96, dpi);
    const int sliderLeft = padding + labelWidth;
    const int editLeft = width - padding - editWidth;
    const int sliderWidth = std::max(1, editLeft - sliderLeft - compactGap);
    const std::array labels{positionXLabel_, positionYLabel_, scaleLabel_};
    const std::array sliders{positionXSlider_, positionYSlider_, scaleSlider_};
    const std::array edits{positionXEdit_, positionYEdit_, scaleEdit_};
    for (std::size_t index = 0; index < labels.size(); ++index)
    {
        const int top = Dip(54, dpi)
            + static_cast<int>(index) * Dip(50, dpi);
        MoveWindow(labels[index], padding, top + Dip(9, dpi), labelWidth, row, TRUE);
        MoveWindow(sliders[index], sliderLeft, top, sliderWidth, row, TRUE);
        MoveWindow(edits[index], editLeft, top + Dip(3, dpi), editWidth,
            row - Dip(6, dpi), TRUE);
    }

    const int expressionTop = positionHeight + gap;
    const int expressionHeight = Dip(224, dpi);
    const int expressionWidth = (width - gap) / 2;
    cardRectangles_[1] = RECT{
        0, expressionTop, expressionWidth, expressionTop + expressionHeight};
    const int previewLeft = padding;
    const int previewWidth = expressionWidth - padding * 2;
    const int buttonWidth = (previewWidth - compactGap * 2) / 3;
    const std::array first{idleButton_, thinkingButton_, smileButton_};
    const std::array second{happyButton_, shyButton_, surprisedButton_};
    for (std::size_t index = 0; index < first.size(); ++index)
    {
        const int left = previewLeft
            + static_cast<int>(index) * (buttonWidth + compactGap);
        MoveWindow(first[index], left, expressionTop + Dip(54, dpi),
            buttonWidth, buttonHeight, TRUE);
        MoveWindow(second[index], left,
            expressionTop + Dip(54, dpi) + buttonHeight + compactGap,
            buttonWidth, buttonHeight, TRUE);
    }
    MoveWindow(resumeRuntimeButton_, previewLeft,
        expressionTop + Dip(54, dpi) + (buttonHeight + compactGap) * 2,
        previewWidth, buttonHeight, TRUE);

    const int lifeLeft = expressionWidth + gap;
    cardRectangles_[2] = RECT{
        lifeLeft, expressionTop, width, expressionTop + expressionHeight};
    const int lifeInnerLeft = lifeLeft + padding;
    const int lifeInnerRight = width - padding;
    const int lifeLabelWidth = Dip(150, dpi);
    const int lifeEditWidth = Dip(82, dpi);
    const int lifeControlHeight = row - Dip(6, dpi);
    const int lifeRowPitch = Dip(34, dpi);
    const int lifeFirstRowTop = expressionTop + Dip(46, dpi);
    MoveWindow(lifeEnabledToggle_, lifeInnerLeft, lifeFirstRowTop,
        lifeInnerRight - lifeInnerLeft, row, TRUE);
    for (std::size_t index = 0; index < lifeLabels_.size(); ++index)
    {
        const int top = lifeFirstRowTop
            + static_cast<int>(index + 1) * lifeRowPitch;
        MoveWindow(lifeLabels_[index], lifeInnerLeft, top + Dip(3, dpi),
            lifeLabelWidth, lifeControlHeight, TRUE);
    }
    const int singleEditLeft = lifeInnerRight - lifeEditWidth;
    MoveWindow(lifeEdits_[0], singleEditLeft,
        lifeFirstRowTop + lifeRowPitch + Dip(3, dpi),
        lifeEditWidth, lifeControlHeight, TRUE);
    MoveWindow(lifeEdits_[3], singleEditLeft,
        lifeFirstRowTop + lifeRowPitch * 3 + Dip(3, dpi),
        lifeEditWidth, lifeControlHeight, TRUE);
    const int rangeSeparatorWidth = Dip(22, dpi);
    const int rangeWidth = lifeEditWidth * 2 + rangeSeparatorWidth;
    const int rangeLeft = lifeInnerRight - rangeWidth;
    for (std::size_t rangeIndex = 0; rangeIndex < lifeRangeSeparators_.size(); ++rangeIndex)
    {
        const int editIndex = rangeIndex == 0 ? 1 : 4;
        const int top = lifeFirstRowTop
            + static_cast<int>(rangeIndex * 2 + 2) * lifeRowPitch;
        MoveWindow(lifeEdits_[editIndex], rangeLeft, top + Dip(3, dpi),
            lifeEditWidth, lifeControlHeight, TRUE);
        MoveWindow(lifeRangeSeparators_[rangeIndex],
            rangeLeft + lifeEditWidth, top + Dip(3, dpi),
            rangeSeparatorWidth, lifeControlHeight, TRUE);
        MoveWindow(lifeEdits_[editIndex + 1],
            rangeLeft + lifeEditWidth + rangeSeparatorWidth,
            top + Dip(3, dpi), lifeEditWidth, lifeControlHeight, TRUE);
    }

    const int desktopTop = expressionTop + expressionHeight + gap;
    const int desktopHeight = Dip(92, dpi);
    const int systemCardWidth = (width - gap) / 2;
    cardRectangles_[3] = RECT{
        0, desktopTop, systemCardWidth, desktopTop + desktopHeight};
    const int monitorLabelWidth = Dip(138, dpi);
    MoveWindow(targetMonitorLabel_, padding, desktopTop + Dip(53, dpi),
        monitorLabelWidth, row, TRUE);
    MoveWindow(targetMonitorCombo_, padding + monitorLabelWidth,
        desktopTop + Dip(48, dpi),
        systemCardWidth - padding * 2 - monitorLabelWidth,
        Dip(220, dpi), TRUE);

    const int roamLeft = systemCardWidth + gap;
    cardRectangles_[4] = RECT{
        roamLeft, desktopTop, width, desktopTop + desktopHeight};
    const int roamControlTop = desktopTop + Dip(51, dpi);
    const int roamControlHeight = row - Dip(6, dpi);
    const int roamInnerLeft = roamLeft + padding;
    const int roamWalkLabelWidth = Dip(86, dpi);
    const int roamWalkEditWidth = Dip(64, dpi);
    const int roamWalkUnitWidth = Dip(30, dpi);
    MoveWindow(roamLabels_[0], roamInnerLeft, roamControlTop + Dip(3, dpi),
        roamWalkLabelWidth, roamControlHeight, TRUE);
    MoveWindow(roamEdits_[0], roamInnerLeft + roamWalkLabelWidth,
        roamControlTop, roamWalkEditWidth, roamControlHeight, TRUE);
    MoveWindow(roamUnits_[0],
        roamInnerLeft + roamWalkLabelWidth + roamWalkEditWidth,
        roamControlTop + Dip(3, dpi), roamWalkUnitWidth, roamControlHeight, TRUE);

    const int roamSpeedLeft =
        roamInnerLeft + roamWalkLabelWidth + roamWalkEditWidth
        + roamWalkUnitWidth + compactGap;
    const int roamSpeedLabelWidth = Dip(86, dpi);
    const int roamSpeedEditWidth = Dip(56, dpi);
    const int roamSpeedSeparatorWidth = Dip(20, dpi);
    const int roamSpeedUnitWidth = Dip(52, dpi);
    MoveWindow(roamLabels_[1], roamSpeedLeft,
        roamControlTop + Dip(3, dpi), roamSpeedLabelWidth, roamControlHeight, TRUE);
    MoveWindow(roamEdits_[1], roamSpeedLeft + roamSpeedLabelWidth,
        roamControlTop, roamSpeedEditWidth, roamControlHeight, TRUE);
    MoveWindow(roamRangeSeparator_,
        roamSpeedLeft + roamSpeedLabelWidth + roamSpeedEditWidth,
        roamControlTop + Dip(3, dpi), roamSpeedSeparatorWidth,
        roamControlHeight, TRUE);
    MoveWindow(roamEdits_[2],
        roamSpeedLeft + roamSpeedLabelWidth + roamSpeedEditWidth
            + roamSpeedSeparatorWidth,
        roamControlTop, roamSpeedEditWidth, roamControlHeight, TRUE);
    MoveWindow(roamUnits_[1],
        roamSpeedLeft + roamSpeedLabelWidth + roamSpeedEditWidth * 2
            + roamSpeedSeparatorWidth,
        roamControlTop + Dip(3, dpi), roamSpeedUnitWidth,
        roamControlHeight, TRUE);

    const int motionTop = desktopTop + desktopHeight + gap;
    const int motionHeight = Dip(250, dpi);
    cardRectangles_[5] = RECT{0, motionTop, width, motionTop + motionHeight};
    const int motionInnerLeft = padding;
    const int motionInnerTop = motionTop + Dip(50, dpi);
    const int motionInnerWidth = width - padding * 2;
    const int columnWidth = (motionInnerWidth - gap * 2) / 3;
    const int motionLabelWidth = Dip(112, dpi);
    const int motionEditWidth = Dip(78, dpi);
    const std::array<int, 3> starts{0, 4, 8};
    const std::array<int, 3> counts{4, 4, 3};
    for (std::size_t column = 0; column < starts.size(); ++column)
    {
        const int left = motionInnerLeft
            + static_cast<int>(column) * (columnWidth + gap);
        cardRectangles_[column + 6] = RECT{
            left, motionInnerTop, left + columnWidth,
            motionTop + motionHeight - Dip(14, dpi)};
        for (int rowIndex = 0; rowIndex < counts[column]; ++rowIndex)
        {
            const int item = starts[column] + rowIndex;
            const int top = motionInnerTop + Dip(40, dpi)
                + rowIndex * Dip(35, dpi);
            MoveWindow(motionLabels_[static_cast<std::size_t>(item)],
                left + Dip(16, dpi), top + Dip(7, dpi), motionLabelWidth, row, TRUE);
            MoveWindow(motionEdits_[static_cast<std::size_t>(item)],
                left + columnWidth - Dip(16, dpi) - motionEditWidth,
                top + Dip(3, dpi), motionEditWidth, row - Dip(6, dpi), TRUE);
        }
    }
    InvalidateRect(windowHandle_, nullptr, FALSE);
}

void CharacterTuningPage::RefreshFromConfig() noexcept
{
    if (windowHandle_ == nullptr || config_ == nullptr) return;
    updatingControls_ = true;
    const CharacterPlacementTuning& placement = config_->character.placement;
    SendMessageW(positionXSlider_, TBM_SETPOS, TRUE, std::lround(placement.x));
    SendMessageW(positionYSlider_, TBM_SETPOS, TRUE, std::lround(placement.y));
    SendMessageW(scaleSlider_, TBM_SETPOS, TRUE,
        std::lround(placement.scale * 100.0f));
    SetFloatText(positionXEdit_, placement.x, 2);
    SetFloatText(positionYEdit_, placement.y, 2);
    SetFloatText(scaleEdit_, placement.scale, 2);
    PopulateDesktopMonitors();
    UpdateLifeTuningControls();
    UpdateMotionTuningControls();
    UpdateRoamTuningControls();
    updatingControls_ = false;
}

void CharacterTuningPage::SyncToConfig() noexcept
{
    PlacementChangedCallback placementCallback = std::exchange(
        placementChangedCallback_, PlacementChangedCallback{});
    MotionChangedCallback motionCallback = std::exchange(
        motionChangedCallback_, MotionChangedCallback{});
    LifeChangedCallback lifeCallback = std::exchange(
        lifeChangedCallback_, LifeChangedCallback{});
    RoamChangedCallback roamCallback = std::exchange(
        roamChangedCallback_, RoamChangedCallback{});
    config_->life.enabled = SendMessageW(
        lifeEnabledToggle_, BM_GETCHECK, 0, 0) == BST_CHECKED;
    HandleEditChanged(PositionXEditId);
    HandleEditChanged(PositionYEditId);
    HandleEditChanged(ScaleEditId);
    for (int id = MotionEditFirstId; id <= MotionEditLastId; ++id)
        HandleMotionEditChanged(id);
    for (int id = LifeEditFirstId; id <= LifeEditLastId; ++id)
        HandleLifeEditChanged(id);
    for (int id = RoamEditFirstId; id <= RoamEditLastId; ++id)
        HandleRoamEditChanged(id);
    placementChangedCallback_ = std::move(placementCallback);
    motionChangedCallback_ = std::move(motionCallback);
    lifeChangedCallback_ = std::move(lifeCallback);
    roamChangedCallback_ = std::move(roamCallback);
}

void CharacterTuningPage::PrepareForShow() noexcept
{
    updatingControls_ = true;
    PopulateDesktopMonitors();
    UpdateLifeTuningControls();
    UpdateRoamTuningControls();
    updatingControls_ = false;
}

void CharacterTuningPage::SetFont(HFONT controlFont) noexcept
{
    if (windowHandle_ == nullptr) return;
    EnumChildWindows(
        windowHandle_, SetChildFont, reinterpret_cast<LPARAM>(controlFont));
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    for (HWND editControl : motionEdits_)
    {
        SendMessageW(editControl, EM_SETMARGINS,
            EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(Dip(8, dpi), Dip(7, dpi)));
    }
    for (HWND editControl : lifeEdits_)
    {
        SendMessageW(editControl, EM_SETMARGINS,
            EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(Dip(8, dpi), Dip(7, dpi)));
    }
    for (HWND editControl : roamEdits_)
    {
        SendMessageW(editControl, EM_SETMARGINS,
            EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(Dip(8, dpi), Dip(7, dpi)));
    }
    for (HWND editControl : {positionXEdit_, positionYEdit_, scaleEdit_})
    {
        SendMessageW(editControl, EM_SETMARGINS,
            EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(Dip(8, dpi), Dip(7, dpi)));
    }
    SendMessageW(targetMonitorCombo_, CB_SETITEMHEIGHT,
        static_cast<WPARAM>(-1), Dip(25, dpi));
    SendMessageW(targetMonitorCombo_, CB_SETITEMHEIGHT, 0, Dip(25, dpi));
    HFONT newSectionFont = RuntimeUiTheme::CreateUiFont(
        dpi, 17, FW_SEMIBOLD);
    if (newSectionFont != nullptr)
    {
        HFONT oldFont = std::exchange(sectionTitleFont_, newSectionFont);
        if (oldFont != nullptr) DeleteObject(oldFont);
    }
    HFONT newIconFont = RuntimeUiTheme::CreateIconFont(
        RuntimeUiTheme::GetLayoutDpi(windowHandle_), 15);
    if (newIconFont != nullptr)
    {
        HFONT oldFont = std::exchange(iconFont_, newIconFont);
        if (oldFont != nullptr) DeleteObject(oldFont);
    }
}

void CharacterTuningPage::SetPlacementChangedCallback(
    PlacementChangedCallback callback) noexcept
{
    placementChangedCallback_ = std::move(callback);
}

void CharacterTuningPage::SetDesktopChangedCallback(
    DesktopChangedCallback callback) noexcept
{
    desktopChangedCallback_ = std::move(callback);
}

void CharacterTuningPage::SetMotionChangedCallback(
    MotionChangedCallback callback) noexcept
{
    motionChangedCallback_ = std::move(callback);
}

void CharacterTuningPage::SetLifeChangedCallback(
    LifeChangedCallback callback) noexcept
{
    lifeChangedCallback_ = std::move(callback);
}

void CharacterTuningPage::SetRoamChangedCallback(
    RoamChangedCallback callback) noexcept
{
    roamChangedCallback_ = std::move(callback);
}

void CharacterTuningPage::SetPreviewCallback(PreviewCallback callback) noexcept
{
    previewCallback_ = std::move(callback);
}

void CharacterTuningPage::SetResumeRuntimeCallback(ActionCallback callback) noexcept
{
    resumeRuntimeCallback_ = std::move(callback);
}

LRESULT CALLBACK CharacterTuningPage::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    CharacterTuningPage* page = reinterpret_cast<CharacterTuningPage*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        page = static_cast<CharacterTuningPage*>(create->lpCreateParams);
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

LRESULT CharacterTuningPage::HandleMessage(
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
            surfaceBrush_ = CreateSolidBrush(RuntimeUiTheme::Surface);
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
            return 0;
        }
        if (notification == EN_KILLFOCUS)
        {
            RestoreEditValue(id);
            return 0;
        }
        if (id == TargetMonitorComboId && notification == CBN_SELCHANGE)
        {
            const int index = static_cast<int>(SendMessageW(
                targetMonitorCombo_, CB_GETCURSEL, 0, 0));
            if (!updatingControls_ && index >= 0
                && static_cast<std::size_t>(index) < desktopMonitorDevices_.size())
            {
                config_->desktop.targetMonitorDevice =
                    desktopMonitorDevices_[static_cast<std::size_t>(index)];
                if (desktopChangedCallback_)
                    desktopChangedCallback_(config_->desktop);
            }
            return 0;
        }
        if (notification != BN_CLICKED) break;
        if (id == LifeEnabledToggleId)
        {
            config_->life.enabled = SendMessageW(
                lifeEnabledToggle_, BM_GETCHECK, 0, 0) == BST_CHECKED;
            config_->life.Validate();
            if (lifeChangedCallback_) lifeChangedCallback_(config_->life);
            InvalidateRect(lifeEnabledToggle_, nullptr, FALSE);
            return 0;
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
        if (id == ResumeRuntimeButtonId && resumeRuntimeCallback_)
        {
            resumeRuntimeCallback_();
            return 0;
        }
        break;
    }
    case WM_NOTIFY:
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void CharacterTuningPage::CreateControls()
{
    auto create = [&](DWORD ex, const wchar_t* type, const wchar_t* text,
                      DWORD style, int id)
    {
        return CreateControl(instance_, windowHandle_, ex, type, text, style, id);
    };
    positionXLabel_ = create(0, L"STATIC", L"水平位置 X", SS_LEFT, 0);
    positionXSlider_ = create(0, TRACKBAR_CLASSW, L"",
        TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PositionXSliderId);
    positionXEdit_ = create(0, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, PositionXEditId);
    positionYLabel_ = create(0, L"STATIC", L"垂直位置 Y", SS_LEFT, 0);
    positionYSlider_ = create(0, TRACKBAR_CLASSW, L"",
        TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, PositionYSliderId);
    positionYEdit_ = create(0, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, PositionYEditId);
    scaleLabel_ = create(0, L"STATIC", L"缩放", SS_LEFT, 0);
    scaleSlider_ = create(0, TRACKBAR_CLASSW, L"",
        TBS_HORZ | TBS_AUTOTICKS | WS_TABSTOP, ScaleSliderId);
    scaleEdit_ = create(0, L"EDIT", L"",
        ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP, ScaleEditId);
    idleButton_ = create(0, L"BUTTON", L"待机", BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, IdleButtonId);
    thinkingButton_ = create(0, L"BUTTON", L"思考", BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ThinkingButtonId);
    smileButton_ = create(0, L"BUTTON", L"微笑", BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, SmileButtonId);
    happyButton_ = create(0, L"BUTTON", L"开心", BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, HappyButtonId);
    shyButton_ = create(0, L"BUTTON", L"害羞", BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ShyButtonId);
    surprisedButton_ = create(0, L"BUTTON", L"惊讶", BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, SurprisedButtonId);
    resumeRuntimeButton_ = create(0, L"BUTTON", L"恢复自动状态",
        BS_OWNERDRAW | BS_NOTIFY | WS_TABSTOP, ResumeRuntimeButtonId);
    targetMonitorLabel_ = create(0, L"STATIC", L"Target Monitor", SS_LEFT, 0);
    targetMonitorCombo_ = create(0, L"COMBOBOX", L"",
        CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, TargetMonitorComboId);
    const std::array<const wchar_t*, 2> roamLabels{
        L"Walk Frame", L"Roam Speed"};
    for (std::size_t index = 0; index < roamLabels_.size(); ++index)
        roamLabels_[index] = create(0, L"STATIC", roamLabels[index], SS_LEFT, 0);
    for (std::size_t index = 0; index < roamEdits_.size(); ++index)
    {
        roamEdits_[index] = create(0, L"EDIT", L"",
            ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP,
            RoamEditFirstId + static_cast<int>(index));
    }
    roamUnits_[0] = create(0, L"STATIC", L"ms", SS_LEFT, 0);
    roamUnits_[1] = create(0, L"STATIC", L"DIP/s", SS_LEFT, 0);
    roamRangeSeparator_ = create(0, L"STATIC", L"–", SS_CENTER, 0);
    lifeEnabledToggle_ = create(0, L"BUTTON", L"生命动画",
        BS_AUTOCHECKBOX | WS_TABSTOP, LifeEnabledToggleId);
    const std::array<const wchar_t*, 4> lifeLabels{
        L"呼吸强度", L"呼吸周期（秒）",
        L"Idle 微动作强度", L"Idle 间隔（秒）"};
    for (std::size_t index = 0; index < lifeLabels_.size(); ++index)
        lifeLabels_[index] = create(0, L"STATIC", lifeLabels[index], SS_LEFT, 0);
    for (std::size_t index = 0; index < lifeEdits_.size(); ++index)
    {
        lifeEdits_[index] = create(0, L"EDIT", L"",
            ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP,
            LifeEditFirstId + static_cast<int>(index));
    }
    for (HWND& separator : lifeRangeSeparators_)
        separator = create(0, L"STATIC", L"—", SS_CENTER, 0);
    const std::array<const wchar_t*, MotionEditCount> labels{
        L"Horizontal (%)", L"Vertical (%)", L"Scale (%)", L"Period (s)",
        L"Horizontal (%)", L"Vertical (%)", L"Scale (%)", L"Period (s)",
        L"Lift (%)", L"Scale (%)", L"Duration (s)"};
    for (std::size_t index = 0; index < motionLabels_.size(); ++index)
    {
        motionLabels_[index] = create(0, L"STATIC", labels[index], SS_LEFT, 0);
        motionEdits_[index] = create(0, L"EDIT", L"",
            ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP,
            MotionEditFirstId + static_cast<int>(index));
    }
    SendMessageW(positionXSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 2560));
    SendMessageW(positionYSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(0, 1600));
    SendMessageW(scaleSlider_, TBM_SETRANGE, TRUE, MAKELPARAM(10, 150));
    SendMessageW(positionXSlider_, TBM_SETTICFREQ, 256, 0);
    SendMessageW(positionYSlider_, TBM_SETTICFREQ, 160, 0);
    SendMessageW(scaleSlider_, TBM_SETTICFREQ, 10, 0);
    const std::array<HWND, 23> editControls{
        positionXEdit_, positionYEdit_, scaleEdit_,
        lifeEdits_[0], lifeEdits_[1], lifeEdits_[2],
        lifeEdits_[3], lifeEdits_[4], lifeEdits_[5],
        motionEdits_[0], motionEdits_[1], motionEdits_[2], motionEdits_[3],
        motionEdits_[4], motionEdits_[5], motionEdits_[6], motionEdits_[7],
        motionEdits_[8], motionEdits_[9], motionEdits_[10],
        roamEdits_[0], roamEdits_[1], roamEdits_[2]};
    for (HWND editControl : editControls)
    {
        RuntimeUiTheme::StyleEdit(editControl);
        SendMessageW(editControl, EM_SETMARGINS,
            EC_LEFTMARGIN | EC_RIGHTMARGIN,
            MAKELPARAM(
                Dip(8, RuntimeUiTheme::GetLayoutDpi(windowHandle_)),
                Dip(7, RuntimeUiTheme::GetLayoutDpi(windowHandle_))));
    }
    RuntimeUiTheme::StyleComboBox(targetMonitorCombo_);
    RuntimeUiTheme::StyleCheckControl(lifeEnabledToggle_, true);
    SendMessageW(targetMonitorCombo_, CB_SETITEMHEIGHT, static_cast<WPARAM>(-1),
        Dip(25, RuntimeUiTheme::GetLayoutDpi(windowHandle_)));
    SendMessageW(targetMonitorCombo_, CB_SETITEMHEIGHT, 0,
        Dip(25, RuntimeUiTheme::GetLayoutDpi(windowHandle_)));
    for (HWND slider : {positionXSlider_, positionYSlider_, scaleSlider_})
        RuntimeUiTheme::StyleTrackbar(slider);
    for (HWND button : {idleButton_, thinkingButton_, smileButton_,
        happyButton_, shyButton_, surprisedButton_, resumeRuntimeButton_})
    {
        RuntimeUiTheme::StyleOwnerDrawButton(button);
    }
    assert(GetParent(positionXSlider_) == windowHandle_);
    assert(GetParent(idleButton_) == windowHandle_);
    assert(GetParent(targetMonitorCombo_) == windowHandle_);
    assert(GetParent(lifeEnabledToggle_) == windowHandle_);
    assert(GetParent(roamEdits_[0]) == windowHandle_);
}

void CharacterTuningPage::Paint(HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(windowHandle_, &client);
    const unsigned int dpi = RuntimeUiTheme::GetLayoutDpi(windowHandle_);
    RuntimeUiTheme::Fill(deviceContext, client, RuntimeUiTheme::Background);
    for (const RECT& card : cardRectangles_)
        RuntimeUiTheme::DrawCard(deviceContext, card, dpi);

    const std::array<std::wstring_view, 9> titles{
        L"角色位置", L"表情预览", L"角色生命", L"Desktop", L"漫游",
        L"Motion", L"Idle", L"Thinking", L"Reacting"};
    for (std::size_t index = 0; index < cardRectangles_.size(); ++index)
    {
        RECT title = cardRectangles_[index];
        title.left += Dip(20, dpi);
        title.right -= Dip(20, dpi);
        title.top += Dip(16, dpi);
        title.bottom = title.top + Dip(24, dpi);
        RuntimeUiTheme::DrawSectionTitle(
            deviceContext, title, titles[index], sectionTitleFont_, dpi);
    }
}

void CharacterTuningPage::DrawOwnerDrawButton(
    const DRAWITEMSTRUCT& item) noexcept
{
    std::wstring_view glyph;
    HFONT glyphFont = nullptr;
    switch (item.CtlID)
    {
    case IdleButtonId: glyph = L"○"; break;
    case ThinkingButtonId: glyph = L"◌"; break;
    case SmileButtonId: glyph = L"☺"; break;
    case HappyButtonId: glyph = L"☻"; break;
    case ShyButtonId: glyph = L"◒"; break;
    case SurprisedButtonId: glyph = L"⊙"; break;
    case ResumeRuntimeButtonId:
        glyph = L"\xE777";
        glyphFont = iconFont_;
        break;
    default:
        return;
    }
    RuntimeUiTheme::DrawOutlineButton(item, glyph, glyphFont);
}

void CharacterTuningPage::PopulateDesktopMonitors() noexcept
{
    if (targetMonitorCombo_ == nullptr || config_ == nullptr) return;
    SendMessageW(targetMonitorCombo_, CB_RESETCONTENT, 0, 0);
    desktopMonitorDevices_.clear();
    desktopMonitorDevices_.push_back(L"primary");
    SendMessageW(targetMonitorCombo_, CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(L"Primary Monitor"));
    int selectedIndex = 0;
    const bool selectPrimary =
        IsPrimaryMonitorDevice(config_->desktop.targetMonitorDevice);
    bool configuredMonitorFound = selectPrimary;
    const std::vector<DisplayMonitorInfo> monitors = EnumerateDisplayMonitorInfo();
    for (const DisplayMonitorInfo& monitor : monitors)
    {
        const int monitorWidth =
            monitor.monitorRectangle.right - monitor.monitorRectangle.left;
        const int monitorHeight =
            monitor.monitorRectangle.bottom - monitor.monitorRectangle.top;
        std::wostringstream displayName;
        displayName << monitor.deviceName << L" — "
                    << monitorWidth << L" × " << monitorHeight;
        if (monitor.isPrimary) displayName << L" — Primary";
        desktopMonitorDevices_.push_back(monitor.deviceName);
        SendMessageW(targetMonitorCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(displayName.str().c_str()));
        if (!selectPrimary && _wcsicmp(
                config_->desktop.targetMonitorDevice.c_str(),
                monitor.deviceName.c_str()) == 0)
        {
            selectedIndex = static_cast<int>(desktopMonitorDevices_.size() - 1U);
            configuredMonitorFound = true;
        }
    }
    if (!configuredMonitorFound)
    {
        const std::wstring unavailable =
            config_->desktop.targetMonitorDevice + L" — Unavailable";
        desktopMonitorDevices_.push_back(config_->desktop.targetMonitorDevice);
        SendMessageW(targetMonitorCombo_, CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(unavailable.c_str()));
        selectedIndex = static_cast<int>(desktopMonitorDevices_.size() - 1U);
    }
    SendMessageW(targetMonitorCombo_, CB_SETCURSEL, selectedIndex, 0);
}

void CharacterTuningPage::UpdateMotionTuningControls() noexcept
{
    const MotionRuntimeConfig& motion = config_->motion;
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

void CharacterTuningPage::UpdateLifeTuningControls() noexcept
{
    const CharacterLifeRuntimeConfig& life = config_->life;
    SendMessageW(lifeEnabledToggle_, BM_SETCHECK,
        life.enabled ? BST_CHECKED : BST_UNCHECKED, 0);
    SetFloatText(lifeEdits_[0], life.breathStrength, 2);
    SetFloatText(lifeEdits_[1], life.breathMinPeriodSeconds, 1);
    SetFloatText(lifeEdits_[2], life.breathMaxPeriodSeconds, 1);
    SetFloatText(lifeEdits_[3], life.idleMicroStrength, 2);
    SetFloatText(lifeEdits_[4], life.idleMinIntervalSeconds, 1);
    SetFloatText(lifeEdits_[5], life.idleMaxIntervalSeconds, 1);
}

void CharacterTuningPage::UpdateRoamTuningControls() noexcept
{
    const RoamRuntimeConfig& roam = config_->roam;
    SetIntText(roamEdits_[0], roam.walkFrameDurationMs);
    SetFloatText(roamEdits_[1], roam.speedMinDipPerSecond, 1);
    SetFloatText(roamEdits_[2], roam.speedMaxDipPerSecond, 1);
}

void CharacterTuningPage::HandleSliderChanged(HWND slider) noexcept
{
    if (updatingControls_ || slider == nullptr) return;
    updatingControls_ = true;
    CharacterPlacementTuning& placement = config_->character.placement;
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
        placement.scale = static_cast<float>(
            SendMessageW(slider, TBM_GETPOS, 0, 0)) / 100.0f;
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

void CharacterTuningPage::HandleEditChanged(int id) noexcept
{
    if (updatingControls_) return;
    if (id >= MotionEditFirstId && id <= MotionEditLastId)
    {
        HandleMotionEditChanged(id);
        return;
    }
    if (id >= LifeEditFirstId && id <= LifeEditLastId)
    {
        HandleLifeEditChanged(id);
        return;
    }
    if (id >= RoamEditFirstId && id <= RoamEditLastId)
    {
        HandleRoamEditChanged(id);
        return;
    }
    HWND edit = nullptr;
    HWND slider = nullptr;
    float minimum = 0.0f;
    float maximum = 0.0f;
    float multiplier = 1.0f;
    float* target = nullptr;
    CharacterPlacementTuning& placement = config_->character.placement;
    if (id == PositionXEditId)
    {
        edit = positionXEdit_; slider = positionXSlider_;
        minimum = CharacterPlacementTuning::MinimumX;
        maximum = CharacterPlacementTuning::MaximumX;
        target = &placement.x;
    }
    else if (id == PositionYEditId)
    {
        edit = positionYEdit_; slider = positionYSlider_;
        minimum = CharacterPlacementTuning::MinimumY;
        maximum = CharacterPlacementTuning::MaximumY;
        target = &placement.y;
    }
    else if (id == ScaleEditId)
    {
        edit = scaleEdit_; slider = scaleSlider_;
        minimum = CharacterPlacementTuning::MinimumScale;
        maximum = CharacterPlacementTuning::MaximumScale;
        multiplier = 100.0f;
        target = &placement.scale;
    }
    else return;
    float value = 0.0f;
    if (!TryReadFloat(edit, value) || value < minimum || value > maximum) return;
    *target = value;
    updatingControls_ = true;
    SendMessageW(slider, TBM_SETPOS, TRUE, std::lround(value * multiplier));
    updatingControls_ = false;
    NotifyPlacementChanged();
}

void CharacterTuningPage::HandleMotionEditChanged(int id) noexcept
{
    const int index = id - MotionEditFirstId;
    if (index < 0 || index >= MotionEditCount) return;
    float value = 0.0f;
    if (!TryReadFloat(motionEdits_[static_cast<std::size_t>(index)], value)) return;
    float minimum = 0.0f;
    float maximum = 0.0f;
    bool percentage = true;
    float* target = nullptr;
    switch (index)
    {
    case 0: maximum = LoopMotionRuntimeConfig::MaximumHorizontalAmplitudeRatio * 100.0f; target = &config_->motion.idle.horizontalAmplitudeRatio; break;
    case 1: maximum = LoopMotionRuntimeConfig::MaximumVerticalAmplitudeRatio * 100.0f; target = &config_->motion.idle.verticalAmplitudeRatio; break;
    case 2: maximum = LoopMotionRuntimeConfig::MaximumScaleAmplitude * 100.0f; target = &config_->motion.idle.scaleAmplitude; break;
    case 3: minimum = LoopMotionRuntimeConfig::MinimumPeriodSeconds; maximum = LoopMotionRuntimeConfig::MaximumPeriodSeconds; percentage = false; target = &config_->motion.idle.periodSeconds; break;
    case 4: maximum = LoopMotionRuntimeConfig::MaximumHorizontalAmplitudeRatio * 100.0f; target = &config_->motion.thinking.horizontalAmplitudeRatio; break;
    case 5: maximum = LoopMotionRuntimeConfig::MaximumVerticalAmplitudeRatio * 100.0f; target = &config_->motion.thinking.verticalAmplitudeRatio; break;
    case 6: maximum = LoopMotionRuntimeConfig::MaximumScaleAmplitude * 100.0f; target = &config_->motion.thinking.scaleAmplitude; break;
    case 7: minimum = LoopMotionRuntimeConfig::MinimumPeriodSeconds; maximum = LoopMotionRuntimeConfig::MaximumPeriodSeconds; percentage = false; target = &config_->motion.thinking.periodSeconds; break;
    case 8: maximum = ReactingMotionRuntimeConfig::MaximumLiftRatio * 100.0f; target = &config_->motion.reacting.liftRatio; break;
    case 9: maximum = ReactingMotionRuntimeConfig::MaximumScaleAmplitude * 100.0f; target = &config_->motion.reacting.scaleAmplitude; break;
    case 10: minimum = ReactingMotionRuntimeConfig::MinimumDurationSeconds; maximum = ReactingMotionRuntimeConfig::MaximumDurationSeconds; percentage = false; target = &config_->motion.reacting.durationSeconds; break;
    default: return;
    }
    if (value < minimum || value > maximum || target == nullptr) return;
    *target = percentage ? value / 100.0f : value;
    config_->motion.Validate();
    if (motionChangedCallback_) motionChangedCallback_(config_->motion);
}

void CharacterTuningPage::HandleLifeEditChanged(int id) noexcept
{
    const int index = id - LifeEditFirstId;
    if (index < 0 || index >= LifeEditCount) return;
    float value = 0.0f;
    if (!TryReadFloat(lifeEdits_[static_cast<std::size_t>(index)], value)) return;

    const CharacterLifeRuntimeConfig previous = config_->life;
    CharacterLifeRuntimeConfig updated = previous;
    switch (index)
    {
    case 0: updated.breathStrength = value; break;
    case 1: updated.breathMinPeriodSeconds = value; break;
    case 2: updated.breathMaxPeriodSeconds = value; break;
    case 3: updated.idleMicroStrength = value; break;
    case 4: updated.idleMinIntervalSeconds = value; break;
    case 5: updated.idleMaxIntervalSeconds = value; break;
    default: return;
    }
    updated.Validate();
    config_->life = updated;

    const bool rangeWasCorrected =
        (index != 1 && updated.breathMinPeriodSeconds != previous.breathMinPeriodSeconds)
        || (index != 2 && updated.breathMaxPeriodSeconds != previous.breathMaxPeriodSeconds)
        || (index != 4 && updated.idleMinIntervalSeconds != previous.idleMinIntervalSeconds)
        || (index != 5 && updated.idleMaxIntervalSeconds != previous.idleMaxIntervalSeconds);
    const std::array<float, LifeEditCount> committedValues{
        updated.breathStrength,
        updated.breathMinPeriodSeconds,
        updated.breathMaxPeriodSeconds,
        updated.idleMicroStrength,
        updated.idleMinIntervalSeconds,
        updated.idleMaxIntervalSeconds};
    if (rangeWasCorrected
        || committedValues[static_cast<std::size_t>(index)] != value)
    {
        updatingControls_ = true;
        UpdateLifeTuningControls();
        updatingControls_ = false;
    }
    if (lifeChangedCallback_) lifeChangedCallback_(config_->life);
}

void CharacterTuningPage::HandleRoamEditChanged(int id) noexcept
{
    const int index = id - RoamEditFirstId;
    if (index < 0 || index >= RoamEditCount) return;

    RoamRuntimeConfig updated = config_->roam;
    if (index == 0)
    {
        int value = 0;
        if (!TryReadPositiveInt(
                roamEdits_[static_cast<std::size_t>(index)], value)) return;
        updated.walkFrameDurationMs = value;
    }
    else
    {
        float value = 0.0f;
        if (!TryReadFloat(
                roamEdits_[static_cast<std::size_t>(index)], value)
            || value <= 0.0f) return;
        if (index == 1) updated.speedMinDipPerSecond = value;
        else updated.speedMaxDipPerSecond = value;
        if (updated.speedMinDipPerSecond > updated.speedMaxDipPerSecond)
            return;
    }

    config_->roam = updated;
    if (roamChangedCallback_) roamChangedCallback_(config_->roam);
}

void CharacterTuningPage::RestoreEditValue(int id) noexcept
{
    updatingControls_ = true;
    if (id == PositionXEditId)
        SetFloatText(positionXEdit_, config_->character.placement.x, 2);
    else if (id == PositionYEditId)
        SetFloatText(positionYEdit_, config_->character.placement.y, 2);
    else if (id == ScaleEditId)
        SetFloatText(scaleEdit_, config_->character.placement.scale, 2);
    else if (id >= MotionEditFirstId && id <= MotionEditLastId)
    {
        const int index = id - MotionEditFirstId;
        const MotionRuntimeConfig& motion = config_->motion;
        switch (index)
        {
        case 0: SetFloatText(motionEdits_[0], motion.idle.horizontalAmplitudeRatio * 100.0f, 3); break;
        case 1: SetFloatText(motionEdits_[1], motion.idle.verticalAmplitudeRatio * 100.0f, 3); break;
        case 2: SetFloatText(motionEdits_[2], motion.idle.scaleAmplitude * 100.0f, 3); break;
        case 3: SetFloatText(motionEdits_[3], motion.idle.periodSeconds, 2); break;
        case 4: SetFloatText(motionEdits_[4], motion.thinking.horizontalAmplitudeRatio * 100.0f, 3); break;
        case 5: SetFloatText(motionEdits_[5], motion.thinking.verticalAmplitudeRatio * 100.0f, 3); break;
        case 6: SetFloatText(motionEdits_[6], motion.thinking.scaleAmplitude * 100.0f, 3); break;
        case 7: SetFloatText(motionEdits_[7], motion.thinking.periodSeconds, 2); break;
        case 8: SetFloatText(motionEdits_[8], motion.reacting.liftRatio * 100.0f, 3); break;
        case 9: SetFloatText(motionEdits_[9], motion.reacting.scaleAmplitude * 100.0f, 3); break;
        case 10: SetFloatText(motionEdits_[10], motion.reacting.durationSeconds, 2); break;
        default: break;
        }
    }
    else if (id >= LifeEditFirstId && id <= LifeEditLastId)
    {
        const int index = id - LifeEditFirstId;
        const CharacterLifeRuntimeConfig& life = config_->life;
        const std::array<float, LifeEditCount> values{
            life.breathStrength,
            life.breathMinPeriodSeconds,
            life.breathMaxPeriodSeconds,
            life.idleMicroStrength,
            life.idleMinIntervalSeconds,
            life.idleMaxIntervalSeconds};
        const int decimals = index == 0 || index == 3 ? 2 : 1;
        SetFloatText(lifeEdits_[static_cast<std::size_t>(index)],
            values[static_cast<std::size_t>(index)], decimals);
    }
    else if (id >= RoamEditFirstId && id <= RoamEditLastId)
    {
        const int index = id - RoamEditFirstId;
        if (index == 0)
        {
            SetIntText(roamEdits_[0], config_->roam.walkFrameDurationMs);
        }
        else
        {
            const float value = index == 1
                ? config_->roam.speedMinDipPerSecond
                : config_->roam.speedMaxDipPerSecond;
            SetFloatText(roamEdits_[static_cast<std::size_t>(index)], value, 1);
        }
    }
    updatingControls_ = false;
}

void CharacterTuningPage::NotifyPlacementChanged() noexcept
{
    if (placementChangedCallback_)
        placementChangedCallback_(config_->character.placement);
}
