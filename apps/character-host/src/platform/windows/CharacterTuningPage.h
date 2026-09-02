#pragma once

#include "character/CharacterExpression.h"
#include "tuning/RuntimeTuningConfig.h"

#include <Windows.h>

#include <array>
#include <functional>
#include <string>
#include <vector>

class CharacterTuningPage final
{
public:
    using PlacementChangedCallback = std::function<void(const CharacterPlacementTuning&)>;
    using DesktopChangedCallback = std::function<void(const DesktopRuntimeConfig&)>;
    using MotionChangedCallback = std::function<void(const MotionRuntimeConfig&)>;
    using LifeChangedCallback = std::function<void(const CharacterLifeRuntimeConfig&)>;
    using RoamChangedCallback = std::function<void(const RoamRuntimeConfig&)>;
    using PreviewCallback = std::function<void(CharacterExpression)>;
    using ActionCallback = std::function<void()>;

    CharacterTuningPage() = default;
    ~CharacterTuningPage();
    CharacterTuningPage(const CharacterTuningPage&) = delete;
    CharacterTuningPage& operator=(const CharacterTuningPage&) = delete;

    void Create(HINSTANCE instance, HWND parent, AIFriendsRuntimeConfig& config);
    void Destroy() noexcept;
    [[nodiscard]] HWND Hwnd() const noexcept { return windowHandle_; }
    void Show(bool visible) noexcept;
    void Layout(int x, int y, int widthPx, int heightPx) noexcept;
    void RefreshFromConfig() noexcept;
    void SyncToConfig() noexcept;
    void PrepareForShow() noexcept;
    void SetFont(HFONT controlFont) noexcept;

    void SetPlacementChangedCallback(PlacementChangedCallback callback) noexcept;
    void SetDesktopChangedCallback(DesktopChangedCallback callback) noexcept;
    void SetMotionChangedCallback(MotionChangedCallback callback) noexcept;
    void SetLifeChangedCallback(LifeChangedCallback callback) noexcept;
    void SetRoamChangedCallback(RoamChangedCallback callback) noexcept;
    void SetPreviewCallback(PreviewCallback callback) noexcept;
    void SetResumeRuntimeCallback(ActionCallback callback) noexcept;

private:
    static LRESULT CALLBACK WindowProcedure(
        HWND windowHandle, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Paint(HDC deviceContext) noexcept;
    void DrawOwnerDrawButton(const DRAWITEMSTRUCT& item) noexcept;
    void PopulateDesktopMonitors() noexcept;
    void UpdateMotionTuningControls() noexcept;
    void UpdateLifeTuningControls() noexcept;
    void UpdateRoamTuningControls() noexcept;
    void HandleSliderChanged(HWND slider) noexcept;
    void HandleEditChanged(int controlId) noexcept;
    void HandleMotionEditChanged(int controlId) noexcept;
    void HandleLifeEditChanged(int controlId) noexcept;
    void HandleRoamEditChanged(int controlId) noexcept;
    void RestoreEditValue(int controlId) noexcept;
    void NotifyPlacementChanged() noexcept;

    HINSTANCE instance_ = nullptr;
    HWND windowHandle_ = nullptr;
    AIFriendsRuntimeConfig* config_ = nullptr;
    HWND positionXLabel_ = nullptr;
    HWND positionXSlider_ = nullptr;
    HWND positionXEdit_ = nullptr;
    HWND positionYLabel_ = nullptr;
    HWND positionYSlider_ = nullptr;
    HWND positionYEdit_ = nullptr;
    HWND scaleLabel_ = nullptr;
    HWND scaleSlider_ = nullptr;
    HWND scaleEdit_ = nullptr;
    HWND idleButton_ = nullptr;
    HWND thinkingButton_ = nullptr;
    HWND smileButton_ = nullptr;
    HWND happyButton_ = nullptr;
    HWND shyButton_ = nullptr;
    HWND surprisedButton_ = nullptr;
    HWND resumeRuntimeButton_ = nullptr;
    HWND targetMonitorLabel_ = nullptr;
    HWND targetMonitorCombo_ = nullptr;
    HWND lifeEnabledToggle_ = nullptr;
    std::array<HWND, 4> lifeLabels_{};
    std::array<HWND, 6> lifeEdits_{};
    std::array<HWND, 2> lifeRangeSeparators_{};
    std::array<HWND, 11> motionLabels_{};
    std::array<HWND, 11> motionEdits_{};
    std::array<HWND, 2> roamLabels_{};
    std::array<HWND, 3> roamEdits_{};
    std::array<HWND, 2> roamUnits_{};
    HWND roamRangeSeparator_ = nullptr;
    HBRUSH surfaceBrush_ = nullptr;
    HFONT sectionTitleFont_ = nullptr;
    HFONT iconFont_ = nullptr;
    std::array<RECT, 9> cardRectangles_{};
    std::vector<std::wstring> desktopMonitorDevices_;
    PlacementChangedCallback placementChangedCallback_;
    DesktopChangedCallback desktopChangedCallback_;
    MotionChangedCallback motionChangedCallback_;
    LifeChangedCallback lifeChangedCallback_;
    RoamChangedCallback roamChangedCallback_;
    PreviewCallback previewCallback_;
    ActionCallback resumeRuntimeCallback_;
    bool windowClassRegistered_ = false;
    bool updatingControls_ = false;
};
