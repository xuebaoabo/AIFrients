#include "platform/windows/LanguagePracticeWindow.h"
#include "platform/windows/FloatingToolStyle.h"

#include <CommCtrl.h>
#include <Windowsx.h>
#include <algorithm>
#include <stdexcept>

namespace V = FloatingToolVisuals;
namespace
{
constexpr int FirstId = 520;
constexpr UINT_PTR MeterTimer = 548;
std::wstring WindowText(HWND window)
{
    const int length = GetWindowTextLengthW(window);
    std::wstring text(static_cast<std::size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(window, text.data(), length + 1);
    text.resize(static_cast<std::size_t>(std::max(0, copied)));
    return text;
}
}

LanguagePracticeWindow::~LanguagePracticeWindow() { Destroy(); }

void LanguagePracticeWindow::Show(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost, ChatRequestOptions options)
{
    options_ = std::move(options);
    if (!window_)
    {
        WNDCLASSW type{};
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"AIFriends.LanguagePractice";
        type.lpfnWndProc = Procedure;
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Practice window registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, type.lpszClassName,
            L"外语练习 · 小棉", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 424, 498,
            owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Practice window creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
        dpi_ = dpi ? dpi : 96;
        FloatingToolStyle::Place(window_, anchor, work, dpi_, 424, 498, topmost);
    }
    SetTopmost(topmost);
    SetView(session_.Active() ? V::PracticeView::Compact : V::PracticeView::Setup);
    Refresh();
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false, 20);
    SetForegroundWindow(window_);
    SetFocus(controls_[session_.Active() ? Pause : English]);
}

void LanguagePracticeWindow::CreateControls()
{
    V::PrepareReminderToastArt(); // Reuse the existing chibi Xiaomian portrait.
    constexpr const wchar_t* labels[]{L"关闭", L"暂停", L"结束", L"展开", L"设置",
        L"English  英语", L"Русский  俄语", L"难度", L"话题", L"需要时用中文解释",
        L"朗读：开", L"开始练习", L"练习字幕", L"输入练习内容", L"发送",
        L"麦克风：关", L"键盘输入", L"字幕：开", L"慢一点", L"再说一遍", L"什么意思",
        L"重试上一条", L"练习说明"};
    for (int i = 0; i < Count; ++i)
    {
        const bool combo = i == Level || i == Topic;
        const bool edit = i == Input || i == Transcript;
        const bool label = i == Notice;
        DWORD style = WS_CHILD | WS_TABSTOP;
        if (combo) style |= CBS_DROPDOWNLIST | WS_VSCROLL;
        else if (edit) style |= ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN
            | (i == Transcript ? ES_READONLY | WS_VSCROLL : 0);
        else if (label) style = WS_CHILD | SS_LEFT;
        else style |= BS_OWNERDRAW;
        controls_[i] = CreateWindowExW(0,
            combo ? L"COMBOBOX" : edit ? L"EDIT" : label ? L"STATIC" : L"BUTTON",
            edit ? L"" : labels[i], style, 0, 0, 0, 0, window_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(FirstId + i)), GetModuleHandleW(nullptr), nullptr);
        if (!controls_[i]) throw std::runtime_error("Practice control creation failed");
        if (!combo && !edit && !label) V::StyleButton(controls_[i]);
    }
    for (const auto* label : {L"入门", L"初级", L"中级", L"高级"})
        SendMessageW(controls_[Level], CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    for (const auto* label : {L"日常生活", L"自我介绍", L"餐厅点餐", L"购物", L"旅行"})
        SendMessageW(controls_[Topic], CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    SendMessageW(controls_[Level], CB_SETCURSEL, 0, 0);
    SendMessageW(controls_[Topic], CB_SETCURSEL, 0, 0);
    SendMessageW(controls_[Input], EM_SETLIMITTEXT, 2000, 0);
    SendMessageW(controls_[Transcript], EM_SETLIMITTEXT, 120000, 0);
    if (!SetWindowSubclass(controls_[Input], InputProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("Practice input setup failed");
    SetWindowTextW(controls_[Input], session_.Draft().c_str());
    if (!SetTimer(window_, MeterTimer, 100, nullptr))
        throw std::runtime_error("Practice UI timer unavailable");
}

void LanguagePracticeWindow::Hide() noexcept
{
    session_.Pause();
    if (window_) ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false, 20);
}
void LanguagePracticeWindow::Destroy() noexcept
{
    session_.Pause();
    shadow_.Destroy();
    if (window_) { KillTimer(window_, MeterTimer); DestroyWindow(window_); }
    if (font_) DeleteObject(font_);
    if (smallFont_) DeleteObject(smallFont_);
    font_ = smallFont_ = nullptr;
    controls_ = {}; transcriptCache_.clear(); revision_ = 0;
}
bool LanguagePracticeWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void LanguagePracticeWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void LanguagePracticeWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void LanguagePracticeWindow::SetView(V::PracticeView view)
{
    view_ = view;
    const bool compact = view == V::PracticeView::Compact;
    SetWindowPos(window_, nullptr, 0, 0, RuntimeUiTheme::Scale(compact ? 408 : 424, dpi_),
        RuntimeUiTheme::Scale(compact ? 80 : view == V::PracticeView::Setup ? 498 : 444, dpi_),
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    ClampToWorkArea(); Layout(); revision_ = 0; Refresh();
}

void LanguagePracticeWindow::Layout()
{
    if (!window_ || layingOut_ || !controls_[0]) return;
    layingOut_ = true;
    const auto previous = font_, previousSmall = smallFont_;
    font_ = FloatingToolStyle::Font(dpi_, 16);
    smallFont_ = FloatingToolStyle::Font(dpi_, 12);
    for (const auto child : controls_)
    {
        ShowWindow(child, SW_HIDE);
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
    }
    RECT client{}; GetClientRect(window_, &client);
    const float width = static_cast<float>(client.right) * 96.0f / dpi_;
    const auto place = [&](Control id, float x, float y, float w, float h)
    {
        const auto r = V::Pixels({x, y, x + w, y + h}, dpi_);
        MoveWindow(controls_[id], r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
        ShowWindow(controls_[id], SW_SHOW);
    };
    if (view_ == V::PracticeView::Setup)
    {
        place(Close, width - 58, 18, 38, 32);
        place(English, 24, 130, (width - 58) / 2, 38);
        place(Russian, width / 2 + 5, 130, (width - 58) / 2, 38);
        place(Level, 24, 206, width - 48, 180);
        place(Topic, 24, 278, width - 48, 190);
        place(Chinese, 24, 323, width - 48, 32);
        place(ReadAloud, 24, 361, (width - 58) / 2, 32);
        place(Microphone, width / 2 + 5, 361, (width - 58) / 2, 32);
        place(Notice, 24, 401, width - 48, 36);
        place(Start, 54, 443, width - 108, 40);
        SetWindowTextW(controls_[Start], session_.Active() ? L"返回练习" : L"开始练习");
    }
    else
    {
        place(Pause, width - 130, 20, 44, 40);
        place(End, width - 81, 20, 44, 40);
        place(Expand, width - 34, 20, 29, 40);
        SetWindowTextW(controls_[Expand], view_ == V::PracticeView::Compact ? L"⌃" : L"⌄");
        if (view_ == V::PracticeView::Expanded)
        {
            place(Pause, width - 126, 9, 50, 31);
            place(End, width - 72, 9, 42, 31);
            place(Expand, width - 29, 9, 24, 31);
            if (captions_) place(Transcript, 24, 101, width - 48, 133);
            place(Slow, 20, 247, 76, 30);
            place(Repeat, 103, 247, 86, 30);
            place(Meaning, 196, 247, 90, 30);
            place(Retry, 293, 247, width - 313, 30);
            place(Input, 24, 294, width - 121, 45);
            place(Send, width - 80, 286, 60, 62);
            place(Microphone, 20, 356, 116, 32);
            place(ReadAloud, 143, 356, 104, 32);
            place(Keyboard, 254, 356, width - 274, 32);
            place(Captions, 20, 399, 87, 30);
            place(Settings, width - 70, 399, 50, 30);
            place(Notice, 114, 399, width - 191, 34);
        }
    }
    SendMessageW(controls_[Notice], WM_SETFONT, reinterpret_cast<WPARAM>(smallFont_), TRUE);
    if (previous) DeleteObject(previous);
    if (previousSmall) DeleteObject(previousSmall);
    V::ShapeWindow(window_, dpi_, false, 20);
    shadow_.Update(window_, dpi_, false, 20);
    InvalidateRect(window_, nullptr, TRUE);
    layingOut_ = false;
}

void LanguagePracticeWindow::Refresh()
{
    if (!window_ || !controls_[0] || revision_ == session_.Revision()) return;
    revision_ = session_.Revision();
    const auto caption = [&](Control id, const wchar_t* text) { SetWindowTextW(controls_[id], text); };
    caption(Pause, session_.Paused() ? L"继续" : L"暂停");
    caption(ReadAloud, session_.ReadAloud() ? L"朗读：开" : L"朗读：关");
    caption(Microphone, !session_.Microphone() ? L"麦克风：关"
        : session_.MicrophoneBlocked() ? L"麦克风：未就绪" : L"麦克风：开");
    caption(Keyboard, session_.Keyboard() ? L"回到语音" : L"键盘输入");
    caption(Captions, captions_ ? L"字幕：开" : L"字幕：关");
    caption(Chinese, draftSettings_.chineseHelp ? L"✓ 需要时用中文解释" : L"中文辅助：仅在求助时");
    EnableWindow(controls_[Send], session_.CanSubmit());
    EnableWindow(controls_[Retry], session_.CanRetry());
    EnableWindow(controls_[Microphone], TRUE); // Selection/retry never pretends capture has opened.
    for (const auto id : {Slow, Repeat, Meaning}) EnableWindow(controls_[id], session_.CanSubmit());
    for (const auto id : {English, Russian, Level, Topic, Chinese}) EnableWindow(controls_[id], !session_.Active());
    std::wstring notice = L"Enter 发送 · Shift+Enter 换行\r\n未发送草稿会保留";
    if (view_ == V::PracticeView::Setup)
    {
        if (session_.Active()) notice = session_.ProviderNotice() + L"；返回后可继续。";
        else if (session_.HasPendingRequest()) notice = L"上一条请求仍在结束，完成后可开始新练习。";
        else notice = options_.provider == ChatProvider::DeepSeek
            ? L"DeepSeek 计入原有用量；识别在本机。不存录音与个人记忆。"
            : L"Ollama 对话、本地语音识别。不存录音与个人记忆。";
    }
    SetWindowTextW(controls_[Notice], notice.c_str());
    const auto transcript = session_.Transcript();
    if (transcript != transcriptCache_)
    {
        transcriptCache_ = transcript;
        SetWindowTextW(controls_[Transcript], transcript.c_str());
        SendMessageW(controls_[Transcript], EM_SETSEL, transcript.size(), transcript.size());
        SendMessageW(controls_[Transcript], EM_SCROLLCARET, 0, 0);
    }
    if (view_ == V::PracticeView::Setup)
        EnableWindow(controls_[Start], session_.Active() || !session_.HasPendingRequest());
    InvalidateRect(window_, nullptr, FALSE);
    for (const auto child : controls_) if (IsWindowVisible(child)) InvalidateRect(child, nullptr, FALSE);
}

std::wstring LanguagePracticeWindow::ReadInput() const { return WindowText(controls_[Input]); }
void LanguagePracticeWindow::SendDraft()
{
    if (FloatingToolStyle::ImeActive(controls_[Input])) return;
    session_.SetKeyboard(true);
    if (session_.Submit(ReadInput()))
    {
        updatingInput_ = true;
        SetWindowTextW(controls_[Input], L""); session_.SetDraft({});
        updatingInput_ = false;
    }
    Refresh();
}

void LanguagePracticeWindow::Action(Control control)
{
    switch (control)
    {
    case Close: Hide(); break;
    case English: draftSettings_.language = PracticeLanguage::English; break;
    case Russian: draftSettings_.language = PracticeLanguage::Russian; break;
    case Chinese: draftSettings_.chineseHelp = !draftSettings_.chineseHelp; break;
    case ReadAloud: session_.SetReadAloud(!session_.ReadAloud()); break;
    case Microphone: session_.SetMicrophone(!session_.Microphone()); break;
    case Start:
        if (!session_.Active())
        {
            draftSettings_.level = static_cast<int>(SendMessageW(controls_[Level], CB_GETCURSEL, 0, 0));
            draftSettings_.topic = static_cast<int>(SendMessageW(controls_[Topic], CB_GETCURSEL, 0, 0));
            if (!session_.Start(draftSettings_, options_))
            {
                MessageBoxW(window_, session_.Status().c_str(), L"外语练习", MB_OK | MB_ICONINFORMATION);
                break;
            }
        }
        SetView(V::PracticeView::Compact); SetFocus(controls_[Expand]); break;
    case Pause: if (session_.Paused()) session_.Resume(); else session_.Pause(); break;
    case End: session_.End(); SetView(V::PracticeView::Setup); break;
    case Expand:
        SetView(view_ == V::PracticeView::Compact ? V::PracticeView::Expanded : V::PracticeView::Compact);
        SetFocus(controls_[Expand]); break;
    case Settings: session_.Pause(); SetView(V::PracticeView::Setup); break;
    case Send: SendDraft(); break;
    case Keyboard:
        session_.SetKeyboard(!session_.Keyboard());
        SetFocus(controls_[session_.Keyboard() ? Input : Keyboard]); break;
    case Captions: captions_ = !captions_; Layout(); break;
    case Slow: static_cast<void>(session_.Submit(L"慢一点")); break;
    case Repeat: static_cast<void>(session_.Submit(L"再说一遍")); break;
    case Meaning: static_cast<void>(session_.Submit(L"这句话什么意思")); break;
    case Retry: session_.Retry(); break;
    default: break;
    }
    revision_ = 0; Refresh();
}

bool LanguagePracticeWindow::ConfirmExit()
{
    session_.Pause();
    if (session_.Draft().empty()) return true;
    const int answer = MessageBoxW(window_, L"外语练习还有未发送草稿，退出后将丢弃。是否退出？",
        L"小棉 · 外语练习", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (answer != IDYES) { if (window_) { ShowWindow(window_, SW_SHOW); SetView(V::PracticeView::Expanded); } return false; }
    return true;
}

bool LanguagePracticeWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    try
    {
        if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
        {
            if (FloatingToolStyle::ImeActive(controls_[Input])) return false;
            if (view_ == V::PracticeView::Expanded) SetView(V::PracticeView::Compact); else Hide();
            return true;
        }
        if (message.hwnd == controls_[Input] && message.message == WM_KEYDOWN && message.wParam == VK_RETURN)
        {
            if (FloatingToolStyle::ImeActive(controls_[Input]) || (GetKeyState(VK_SHIFT) & 0x8000)) return false;
            SendDraft(); return true;
        }
        if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN)
        {
            for (int i = 0; i < Count; ++i)
                if (i != Level && i != Topic && i != Input && i != Transcript && i != Notice
                    && message.hwnd == controls_[i] && IsWindowEnabled(message.hwnd))
                { Action(static_cast<Control>(i)); return true; }
        }
        // Do not let dialog navigation consume multiline typing / IME keys.
        if (message.hwnd == controls_[Input] && message.message != WM_KEYDOWN) return false;
        if (message.hwnd == controls_[Input] && message.wParam != VK_TAB) return false;
        return IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
    }
    catch (...) { session_.Pause(); return true; }
}

LRESULT CALLBACK LanguagePracticeWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<LanguagePracticeWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<LanguagePracticeWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    LRESULT result = 0;
    try { result = self->Handle(message, wParam, lParam); }
    catch (...) { self->session_.Pause(); }
    if (message == WM_NCDESTROY)
    {
        self->shadow_.Destroy(); self->window_ = nullptr;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    }
    return result;
}

LRESULT CALLBACK LanguagePracticeWindow::InputProcedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR subclassId, DWORD_PTR data)
{
    const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_NCDESTROY) { RemoveWindowSubclass(window, InputProcedure, subclassId); return result; }
    if (message == WM_PAINT && GetWindowTextLengthW(window) == 0 && !FloatingToolStyle::ImeActive(window))
    {
        auto* self = reinterpret_cast<LanguagePracticeWindow*>(data);
        const HDC dc = GetDC(window);
        if (dc)
        {
            const int saved = SaveDC(dc);
            RECT r{}; SendMessageW(window, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&r));
            if (self->font_) SelectObject(dc, self->font_);
            SetTextColor(dc, RGB(152, 154, 146)); SetBkMode(dc, TRANSPARENT);
            DrawTextW(dc, L"输入内容…", -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
            if (saved) RestoreDC(dc, saved);
            ReleaseDC(window, dc);
        }
    }
    return result;
}

LRESULT LanguagePracticeWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: Hide(); return 0;
    case WM_POWERBROADCAST:
        if (wParam == PBT_APMSUSPEND) { session_.Pause(); Refresh(); }
        return TRUE; // Waking the computer does not silently re-enable capture.
    case WM_ERASEBKGND: return 1;
    case WM_SIZE: Layout(); return 0;
    case WM_WINDOWPOSCHANGED: shadow_.Update(window_, dpi_, false, 20); break;
    case WM_DISPLAYCHANGE:
    case WM_SETTINGCHANGE: ClampToWorkArea(); return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam);
        {
            const auto& r = *reinterpret_cast<RECT*>(lParam);
            SetWindowPos(window_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        ClampToWorkArea(); Layout(); return 0;
    case WM_NCHITTEST:
        {
            POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; ScreenToClient(window_, &p);
            if (p.y < RuntimeUiTheme::Scale(view_ == V::PracticeView::Compact ? 80 : 84, dpi_)) return HTCAPTION;
        }
        break;
    case WM_TIMER:
        if (wParam == MeterTimer && IsVisible())
        {
            Refresh();
            if (view_ == V::PracticeView::Compact && (session_.Phase() == PracticePhase::Speaking
                || session_.InputPhase() == PracticeInputPhase::Listening
                || session_.InputPhase() == PracticeInputPhase::Hearing))
                InvalidateRect(window_, nullptr, FALSE);
        }
        return 0;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wParam), RGB(61, 63, 55));
        SetBkColor(reinterpret_cast<HDC>(wParam), V::InputColor);
        SetDCBrushColor(reinterpret_cast<HDC>(wParam), V::InputColor);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    case WM_PAINT:
        {
            PAINTSTRUCT p{}; HDC dc = BeginPaint(window_, &p);
            RECT bounds{}; GetClientRect(window_, &bounds);
            V::PaintPractice(dc, bounds, dpi_, view_, session_.Title(), session_.Status(), session_.SpeechLevel());
            EndPaint(window_, &p);
        }
        return 0;
    case WM_DRAWITEM:
        {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            const int id = static_cast<int>(item.CtlID) - FirstId;
            if (id < 0 || id >= Count) break;
            const bool selected = (id == English && draftSettings_.language == PracticeLanguage::English)
                || (id == Russian && draftSettings_.language == PracticeLanguage::Russian);
            V::PaintPracticeButton(item, dpi_, WindowText(item.hwndItem), id == Start || id == Send || selected, id == End);
        }
        return TRUE;
    case WM_COMMAND:
        {
            const int id = LOWORD(wParam) - FirstId;
            if (id < 0 || id >= Count) break;
            if (id == Input && HIWORD(wParam) == EN_CHANGE && !updatingInput_) session_.SetDraft(ReadInput());
            else if (id == Input && HIWORD(wParam) == EN_SETFOCUS) { session_.SetKeyboard(true); Refresh(); }
            else if (HIWORD(wParam) == BN_CLICKED) Action(static_cast<Control>(id));
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
