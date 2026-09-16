#pragma once

#include "platform/windows/FloatingToolVisuals.h"
#include "practice/LanguagePracticeSession.h"

#include <array>

class LanguagePracticeWindow final
{
public:
    explicit LanguagePracticeWindow(LanguagePracticeSession& session) : session_(session) {}
    ~LanguagePracticeWindow();
    void Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
        ChatRequestOptions options);
    void Hide() noexcept;
    void Destroy() noexcept;
    void Refresh();
    void ClampToWorkArea() noexcept;
    void SetTopmost(bool topmost) noexcept;
    [[nodiscard]] bool IsVisible() const noexcept;
    [[nodiscard]] bool PreTranslateMessage(const MSG& message) noexcept;
    [[nodiscard]] bool ConfirmExit();

private:
    enum Control { Close, Pause, End, Expand, Settings, English, Russian, Level, Topic,
        Chinese, ReadAloud, Start, Transcript, Input, Send, Microphone, Keyboard,
        Captions, Slow, Repeat, Meaning, Retry, VoiceMode, Notice, Count };
    static LRESULT CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK InputProcedure(HWND window, UINT message, WPARAM wParam,
        LPARAM lParam, UINT_PTR subclassId, DWORD_PTR data);
    LRESULT Handle(UINT message, WPARAM wParam, LPARAM lParam);
    void CreateControls();
    void Layout();
    void SetView(FloatingToolVisuals::PracticeView view);
    void Action(Control control);
    void SendDraft();
    std::wstring ReadInput() const;
    LanguagePracticeSession& session_;
    ChatRequestOptions options_;
    PracticeSettings draftSettings_;
    HWND window_ = nullptr;
    std::array<HWND, Count> controls_{};
    HFONT font_ = nullptr, smallFont_ = nullptr;
    UINT dpi_ = 96;
    FloatingToolVisuals::PracticeView view_ = FloatingToolVisuals::PracticeView::Setup;
    FloatingToolVisuals::Shadow shadow_;
    std::uint64_t revision_ = 0;
    std::wstring transcriptCache_;
    bool layingOut_ = false, captions_ = true, updatingInput_ = false;
};
