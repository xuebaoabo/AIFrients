#include "platform/windows/PracticeVoiceWindow.h"
#include "platform/windows/FloatingToolStyle.h"

#include <Windowsx.h>
#include <stdexcept>

namespace V = FloatingToolVisuals;
namespace
{
constexpr UINT_PTR RefreshTimer = 1;
constexpr int Width = 240, Height = 238;
int HitButton(POINT point, UINT dpi) noexcept
{
    const float x = static_cast<float>(point.x) * 96 / dpi;
    const float y = static_cast<float>(point.y) * 96 / dpi;
    if (y < 198 || y > 230) return -1;
    for (int i = 0; i < 3; ++i)
        if (x >= 12 + i * 74 && x <= 80 + i * 74) return i;
    return -1;
}
}

PracticeVoiceWindow::~PracticeVoiceWindow() { Destroy(); }

void PracticeVoiceWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    if (!window_)
    {
        WNDCLASSW type{};
        type.hInstance = GetModuleHandleW(nullptr); type.lpfnWndProc = Procedure;
        type.lpszClassName = L"AIFriends.PracticeVoice"; type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Voice overlay registration failed");
        if (!CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, type.lpszClassName,
            L"实时语音 · 小棉", WS_POPUP, 0, 0, 1, 1, owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Voice overlay creation failed");
        if (!SetTimer(window_, RefreshTimer, 50, nullptr))
            throw std::runtime_error("Voice overlay timer unavailable");
    }
    if (!positioned_)
    {
        dpi_ = dpi ? dpi : 96;
        FloatingToolStyle::Place(window_, anchor, work, dpi_, Width, Height, topmost);
        positioned_ = true;
    }
    SetTopmost(topmost); ClampToWorkArea();
    revision_ = 0; Refresh();
    ShowWindow(window_, SW_SHOWNOACTIVATE);
}

void PracticeVoiceWindow::Hide() noexcept { if (window_) ShowWindow(window_, SW_HIDE); }
void PracticeVoiceWindow::ReleaseSurface() noexcept
{
    if (surfaceDc_ && previousBitmap_) SelectObject(surfaceDc_, previousBitmap_);
    if (surface_) DeleteObject(surface_);
    if (surfaceDc_) DeleteDC(surfaceDc_);
    surfaceDc_ = nullptr; surface_ = nullptr; previousBitmap_ = nullptr;
    width_ = height_ = 0;
}
void PracticeVoiceWindow::Destroy() noexcept
{
    if (window_) DestroyWindow(window_);
    ReleaseSurface(); positioned_ = false; revision_ = 0;
}
bool PracticeVoiceWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void PracticeVoiceWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void PracticeVoiceWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void PracticeVoiceWindow::Paint(HDC dc, const RECT& bounds)
{
    V::PracticePresentation p;
    const auto title = session_.Title(), status = session_.VoicePreparationBusy() || session_.VoicePreparationFailed()
        ? session_.VoicePreparationStatus() : session_.Status();
    p.title = title; p.status = status;
    p.speechLevel = session_.SpeechLevel(); p.paused = session_.Paused();
    p.speaking = session_.Phase() == PracticePhase::Speaking;
    const bool capturing = session_.Active() && !session_.Paused() && !session_.Keyboard() && session_.Microphone();
    p.listening = capturing && session_.InputPhase() == PracticeInputPhase::Listening;
    p.hearing = capturing && session_.InputPhase() == PracticeInputPhase::Hearing;
    p.voiceNeedsStart = session_.ReadAloud() && (!session_.VoiceReady() || session_.VoiceSelectionChecking());
    p.voiceLoading = session_.VoicePreparationBusy();
    p.keyboardInput = session_.Keyboard(); p.inputFailed = session_.MicrophoneBlocked();
    p.inputPreparing = session_.InputPhase() == PracticeInputPhase::Loading || session_.InputPhase() == PracticeInputPhase::Opening;
    p.transcribing = session_.InputPhase() == PracticeInputPhase::Transcribing;
    p.replyPreparing = session_.Phase() == PracticePhase::PreparingSpeech && session_.VoiceReady();
    p.thinking = session_.Phase() == PracticePhase::Thinking;
    p.animation = static_cast<float>(GetTickCount64() % 1600) / 1600;
    V::PaintPracticeVoice(dc, bounds, dpi_, p);
}

void PracticeVoiceWindow::Refresh()
{
    if (!window_) return;
    const bool animated = !session_.Paused() && (session_.Phase() == PracticePhase::Speaking
        || session_.Phase() == PracticePhase::PreparingSpeech || session_.Phase() == PracticePhase::Thinking
        || session_.InputPhase() == PracticeInputPhase::Listening || session_.InputPhase() == PracticeInputPhase::Hearing
        || session_.InputPhase() == PracticeInputPhase::Loading || session_.InputPhase() == PracticeInputPhase::Opening
        || session_.InputPhase() == PracticeInputPhase::Transcribing
        || session_.VoicePreparationBusy());
    if (revision_ == session_.Revision() && !animated) return;
    revision_ = session_.Revision();
    RECT bounds{}; GetClientRect(window_, &bounds);
    if (!surfaceDc_ || width_ != bounds.right || height_ != bounds.bottom)
    {
        ReleaseSurface();
        surfaceDc_ = CreateCompatibleDC(nullptr);
        BITMAPINFO info{}; info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = bounds.right; info.bmiHeader.biHeight = -bounds.bottom;
        info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
        void* pixels = nullptr;
        surface_ = CreateDIBSection(surfaceDc_, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (!surfaceDc_ || !surface_ || !pixels) { ReleaseSurface(); return; }
        previousBitmap_ = SelectObject(surfaceDc_, surface_);
        width_ = bounds.right; height_ = bounds.bottom;
    }
    Paint(surfaceDc_, bounds); GdiFlush();
    RECT screen{}; GetWindowRect(window_, &screen);
    POINT position{screen.left, screen.top}, source{}; SIZE size{width_, height_};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(window_, nullptr, &position, &size, surfaceDc_, &source, 0, &blend, ULW_ALPHA);
}

bool PracticeVoiceWindow::PreTranslateMessage(const MSG& message)
{
    if (!IsVisible() || message.hwnd != window_ || message.message != WM_KEYDOWN) return false;
    if (message.wParam == VK_SPACE || message.wParam == VK_RETURN)
    {
        if (onAction)
        {
            if (session_.ReadAloud() && session_.VoicePreparationBusy()) return true;
            if (!session_.ReadAloud() || session_.VoiceReady()) onAction(PracticeVoiceAction::Pause);
            else onAction(PracticeVoiceAction::StartVoice);
        }
        return true;
    }
    if (message.wParam == VK_ESCAPE) { if (onAction) onAction(PracticeVoiceAction::Hide); return true; }
    return false;
}

void PracticeVoiceWindow::ContextMenu()
{
    const HMENU menu = CreatePopupMenu(); if (!menu) return;
    AppendMenuW(menu, MF_STRING, 1, L"查看字幕与对话");
    AppendMenuW(menu, MF_STRING, 2, L"切换键盘输入");
    AppendMenuW(menu, MF_STRING | (session_.VoicePreparationBusy() ? MF_GRAYED : 0), 3,
        session_.VoicePreparationFailed() ? L"重试语音" : L"启动语音");
    AppendMenuW(menu, MF_STRING, 4, L"声音设置");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, 5, L"结束练习"); AppendMenuW(menu, MF_STRING, 6, L"隐藏并暂停");
    AppendMenuW(menu, MF_STRING, 7, L"语音状态与恢复");
    POINT point{}; GetCursorPos(&point); SetForegroundWindow(window_);
    const int choice = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, point.x, point.y, window_, nullptr);
    DestroyMenu(menu);
    constexpr PracticeVoiceAction actions[]{PracticeVoiceAction::Details, PracticeVoiceAction::Keyboard,
        PracticeVoiceAction::StartVoice, PracticeVoiceAction::VoiceSettings, PracticeVoiceAction::End, PracticeVoiceAction::Hide,
        PracticeVoiceAction::Recovery};
    if (choice >= 1 && choice <= 7 && onAction) onAction(actions[choice - 1]);
}

LRESULT CALLBACK PracticeVoiceWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<PracticeVoiceWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<PracticeVoiceWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window; SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    LRESULT result = 0;
    try { result = self->Handle(message, wParam, lParam); }
    catch (...) { self->session_.Pause(); }
    if (message == WM_NCDESTROY) { self->window_ = nullptr; SetWindowLongPtrW(window, GWLP_USERDATA, 0); }
    return result;
}

LRESULT PracticeVoiceWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: if (onAction) onAction(PracticeVoiceAction::Hide); return 0;
    case WM_DESTROY: KillTimer(window_, RefreshTimer); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_TIMER: if (IsVisible()) Refresh(); return 0;
    case WM_PRINTCLIENT: { RECT bounds{}; GetClientRect(window_, &bounds); Paint(reinterpret_cast<HDC>(wParam), bounds); } return 0;
    case WM_NCHITTEST:
        { POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; ScreenToClient(window_, &point); return HitButton(point, dpi_) >= 0 ? HTCLIENT : HTCAPTION; }
    case WM_LBUTTONUP:
        {
            const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const auto hit = HitButton(point, dpi_);
            if (hit >= 0 && onAction)
            {
                if (hit == 0 && session_.ReadAloud() && session_.VoicePreparationBusy()) return 0;
                onAction(hit == 0 ? session_.ReadAloud() && !session_.VoiceReady() ? PracticeVoiceAction::StartVoice : PracticeVoiceAction::Pause
                    : hit == 1 ? PracticeVoiceAction::Details : PracticeVoiceAction::End);
                Refresh();
            }
        }
        return 0;
    case WM_CONTEXTMENU: ContextMenu(); return 0;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        { const auto& bounds = *reinterpret_cast<RECT*>(lParam); SetWindowPos(window_, nullptr, bounds.left, bounds.top,
            RuntimeUiTheme::Scale(Width, dpi_), RuntimeUiTheme::Scale(Height, dpi_), SWP_NOZORDER | SWP_NOACTIVATE); }
        ClampToWorkArea(); revision_ = 0; Refresh(); return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
