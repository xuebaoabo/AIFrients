#pragma once

#include <Windows.h>
#include <array>
#include <functional>
#include <string_view>
#include "platform/windows/FloatingToolVisuals.h"

enum class FloatingMenuAction { Memo, Todo, Focus, Reminder, Chat, Practice, More,
    GeneralSettings, CharacterSettings, ChatSettings, DataSettings, PrivacySettings,
    VoiceSettings, Tools, MemoPanel, TodoPanel, ReminderPanel, Daily, ProjectSpace,
    Pat, Wave, Wander, SceneReading, SceneTea, SceneRest, SceneDance, SceneFan,
    SceneNoodles, StopScene, StudyTime, WorkTime, RestTime, ResumeNormal,
    ResumeSchedule, ScheduleSettings, Emotions, CharacterResources, Encourage, Comfort, Goodnight, CancelMoment, RestCompanion, EndCompanionInteraction, EndIsolatedExperience, StyleQuiet, StyleDaily, StyleLively, StyleConfigured, StyleOnlyThisSession, StyleSaveDefault, StyleRestoreSaved, RestrictedSkillPackages, AbilityReference, MemoNote, TodoNote, ReminderNote };

class FloatingMenuWindow final
{
public:
    FloatingMenuWindow() = default;
    ~FloatingMenuWindow();
    FloatingMenuWindow(const FloatingMenuWindow&) = delete;
    FloatingMenuWindow& operator=(const FloatingMenuWindow&) = delete;
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost);
    void ShowTools() noexcept;
    void ShowDailyNotes() noexcept;
    void ShowInteractions() noexcept;
    void ShowStates() noexcept;
    void ShowExperienceHub() noexcept;
    void ShowMoments() noexcept;
    void SetExperienceHub(bool enabled) noexcept;
    void SetPresentationStyleStatus(std::wstring_view label, std::wstring_view notice = {}, bool canSave = true) noexcept;
    void SetMomentActive(bool active) noexcept;
    void SetInteractionAvailability(bool sceneSupported, bool wanderSupported,
        bool scheduled, bool emotionsSupported = false) noexcept;
    void SetCompanionStatus(std::wstring_view label, bool paused) noexcept;
    void SetCharacterResourceStatus(std::wstring_view label, bool persisted) noexcept;
    void Hide() noexcept;
    void Destroy() noexcept;
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] HWND GetHwnd() const noexcept { return window_; }
    [[nodiscard]] std::wstring_view GetCharacterResourceStatus() const noexcept { return resourceStatus_.data(); }
    [[nodiscard]] bool IsCharacterResourcePersisted() const noexcept { return resourcePersisted_; }
    [[nodiscard]] bool AreEmotionsSupported() const noexcept { return emotionsSupported_; }
    [[nodiscard]] bool AreScenesSupported() const noexcept { return sceneSupported_; }
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    std::function<void(FloatingMenuAction)> onAction;

private:
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void Layout() noexcept;
    void RefreshButtons() noexcept;
    void FocusButton(int index, int direction = 1) noexcept;
    void EnsureFocusVisible(HWND control) noexcept;
    void Paint(HDC dc, const RECT& bounds) noexcept;
    void PaintInteractionButton(const DRAWITEMSTRUCT& item) noexcept;
    void ActivateButton(int index) noexcept;
    [[nodiscard]] int ButtonCount() const noexcept;
    [[nodiscard]] bool IsHome() const noexcept;
    enum class Mode { ArcSettings, Tools, Interactions, SceneActions, States, Moments, ExperienceHub, PresentationStyles, DailyNotes, Settings };
    void ShowMode(Mode mode, int focusIndex = 0) noexcept;
    HWND window_ = nullptr;
    HWND owner_ = nullptr;
    std::array<HWND, 12> buttons_{};
    HFONT font_ = nullptr;
    HFONT titleFont_ = nullptr;
    HFONT hintFont_ = nullptr;
    UINT dpi_ = 96, fontDpi_ = 0, shapeDpi_ = 0;
    SIZE shapeSize_{};
    bool layingOut_ = false;
    int scrollOffset_ = 0, scrollMaximum_ = 0;
    RECT bodyViewport_{};
    int activeIndex_ = 0;
    Mode mode_ = Mode::ArcSettings;
    RECT anchor_{};
    RECT work_{};
    bool topmost_ = false;
    bool sceneSupported_ = false;
    bool wanderSupported_ = false;
    bool scheduled_ = false;
    bool emotionsSupported_ = false;
    bool schedulePaused_ = false;
    bool momentActive_ = false;
    bool experienceHub_ = false;
    std::array<wchar_t, 128> presentationStyleStatus_{L'原', L'设', L'置', L'\0'};
    std::array<wchar_t, 128> presentationStyleNotice_{};
    bool presentationStyleCanSave_ = true;
    bool resourcePersisted_ = false;
    std::array<wchar_t, 128> resourceStatus_{};
    std::array<wchar_t, 64> companionStatus_{L'普', L'通', L'陪', L'伴', L'\0'};
    FloatingToolVisuals::Shadow shadow_;
};
