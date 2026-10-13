#include "platform/windows/LanguagePracticeWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/FloatingToolDialog.h"

#include <CommCtrl.h>
#include <Windowsx.h>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace V = FloatingToolVisuals;
namespace
{
constexpr int FirstId = 520;
constexpr UINT_PTR MeterTimer = 548;
const wchar_t* StartVoiceCaption(const LanguagePracticeSession& session) noexcept
{
    return session.VoiceSelectionChecking() ? L"模型检查中"
        : session.VoicePreparationBusy() ? L"语音加载中" : session.VoicePreparationFailed() ? L"重试语音"
        : session.VoiceReady() ? L"语音已就绪" : L"启动语音";
}
bool CanStartVoice(const LanguagePracticeSession& session, bool callbackBound) noexcept
{
    return !session.VoicePreparationBusy()
        && (!session.VoiceReady() || session.VoicePreparationFailed()) && callbackBound;
}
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

void LanguagePracticeWindow::ConfigureReviewStore(PracticeReviewStore& store)
{
    reviewWindow_ = std::make_unique<PracticeReviewWindow>(store);
    reviewWindow_->onReturnPractice = [this]
    {
        reviewOpened_ = false;
        voiceWindow_.Hide();
        if (localReviewOnly_ || !window_) return;
        SetView(session_.Active() ? V::PracticeView::Expanded : V::PracticeView::Setup);
        ShowWindow(window_, SW_SHOW); shadow_.Update(window_, dpi_, false, 20);
        SetForegroundWindow(window_); SetFocus(controls_[session_.Active() ? Pause : OpenReview]);
        // Returning restores the existing paused context. Resume is explicit.
    };
}

bool LanguagePracticeWindow::ShowAbilityReference(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost) noexcept
{
    if(!reviewWindow_||IsBusy())return false;
    try{
        if(!reviewWindow_->ShowAbilityReference(owner,anchor,work,dpi,topmost))return false;
        owner_=owner;anchor_=anchor;work_=work;dpi_=std::max(96U,dpi);topmost_=topmost;
        if(session_.Active())session_.Pause();localReviewOnly_=true;reviewOpened_=true;voiceWindow_.Hide();
        if(window_){ShowWindow(window_,SW_HIDE);shadow_.Update(window_,dpi_,false,20);}return true;
    }catch(...){return false;}
}

bool LanguagePracticeWindow::ShowLocalReview(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost) noexcept
{
    if (!reviewWindow_ || IsBusy()) return false;
    try
    {
        owner_ = owner; anchor_ = anchor; work_ = work; dpi_ = std::max(96U, dpi); topmost_ = topmost;
        if (session_.Active()) session_.Pause();
        const bool opened = reviewWindow_->Show(owner_, anchor_, work_, dpi_, topmost_, reviewWindow_->Language());
        if (!opened) return false;
        localReviewOnly_ = true; reviewOpened_ = true;
        voiceWindow_.Hide();
        if (window_) { ShowWindow(window_, SW_HIDE); shadow_.Update(window_, dpi_, false, 20); }
        return true;
    }
    catch (...) { return false; }
}

void LanguagePracticeWindow::DiscardForReset() noexcept
{
    if (reviewWindow_) reviewWindow_->DiscardForReset();
    reviewOpened_ = false;
    Hide();
}

void LanguagePracticeWindow::Show(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost, ChatRequestOptions options)
{
    localReviewOnly_ = false;
    options_ = std::move(options);
    owner_ = owner; anchor_ = anchor; work_ = work; topmost_ = topmost;
    voiceWindow_.onAction = [this](PracticeVoiceAction action) { VoiceAction(action); };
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
            L"外语练习 · 小棉", WS_POPUP | WS_CLIPCHILDREN | WS_VSCROLL, 0, 0, 480, 460,
            owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Practice window creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
        dpi_ = dpi ? dpi : 96;
        FloatingToolStyle::Place(window_, anchor, work, dpi_, 480, 460, topmost);
    }
    SetTopmost(topmost);
    if (reviewOpened_ && reviewWindow_)
    {
        session_.Pause();
        if (reviewWindow_->Show(owner_, anchor_, work_, dpi, topmost_, reviewWindow_->Language()))
        { ShowWindow(window_, SW_HIDE); shadow_.Update(window_, dpi_, false, 20); return; }
    }
    if (session_.Active() && !Lesson() && !session_.Keyboard())
    {
        ShowVoice(); Refresh(); return;
    }
    voiceWindow_.Hide();
    SetView(!session_.Active() ? V::PracticeView::Setup
        : session_.Keyboard() || view_ == V::PracticeView::Setup ? V::PracticeView::Expanded : view_);
    Refresh();
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false, 20);
    SetForegroundWindow(window_);
    SetFocus(controls_[!session_.Active() ? ConversationMode
        : Reading() && session_.Keyboard() ? Input
        : Lesson() ? session_.Exercise() ? Blank1 : Pause : session_.Keyboard() ? Input : Pause]);
}

bool LanguagePracticeWindow::IsEdit(Control control) const noexcept
{
    return control == Input || control == Transcript || control == Source || control == Question
        || control == Feedback || (control >= Blank1 && control <= Blank3);
}

bool LanguagePracticeWindow::Lesson() const noexcept
{
    return (session_.Active() ? session_.Settings().mode : draftSettings_.mode) != PracticeMode::Conversation;
}

bool LanguagePracticeWindow::Reading() const noexcept
{
    return (session_.Active() ? session_.Settings().mode : draftSettings_.mode) == PracticeMode::Reading;
}

bool LanguagePracticeWindow::VoiceRecoveryNeeded() const noexcept
{
    const auto input = session_.GetSpeechDiagnostics();
    return !session_.VoiceReady() || session_.VoicePreparationBusy() || session_.VoicePreparationFailed()
        || session_.MicrophoneBlocked() || input.lastError != PracticeInputError::None || input.captureCloseFailed;
}

bool LanguagePracticeWindow::VoiceRecoveryVisible() const noexcept
{
    return voiceDetails_ || VoiceRecoveryNeeded();
}

void LanguagePracticeWindow::ShowVoice()
{
    if (!session_.Active() || Lesson()) return;
    voiceWindow_.Show(owner_, anchor_, work_, dpi_, topmost_);
    if (window_) ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false, 20);
}

void LanguagePracticeWindow::ShowDetails(bool keyboard)
{
    if (keyboard) session_.SetKeyboard(true);
    history_ = true; captions_ = true;
    SetView(V::PracticeView::Expanded);
    if (voiceWindow_.IsVisible())
    {
        RECT anchor{}; GetWindowRect(voiceWindow_.GetHwnd(), &anchor);
        const auto work = FloatingToolStyle::WorkArea(voiceWindow_.GetHwnd());
        FloatingToolStyle::Place(window_, anchor, work, dpi_, 480, 560, topmost_);
    }
    ShowWindow(window_, SW_SHOW); shadow_.Update(window_, dpi_, false, 20);
    SetForegroundWindow(window_); SetFocus(controls_[keyboard ? Input : Transcript]);
}

void LanguagePracticeWindow::VoiceAction(PracticeVoiceAction action)
{
    switch (action)
    {
    case PracticeVoiceAction::Pause: Action(Pause); break;
    case PracticeVoiceAction::Details: ShowDetails(false); break;
    case PracticeVoiceAction::Keyboard: ShowDetails(true); break;
    case PracticeVoiceAction::StartVoice: Action(StartVoice); break;
    case PracticeVoiceAction::VoiceSettings: Action(VoiceSettings); break;
    case PracticeVoiceAction::Recovery:
        Action(VoiceDetails); voiceWindow_.Hide(); ShowWindow(window_, SW_SHOW);
        shadow_.Update(window_, dpi_, false, 20); SetForegroundWindow(window_); SetFocus(controls_[Notice]); break;
    case PracticeVoiceAction::Hide: Hide(); break;
    case PracticeVoiceAction::End:
        Action(End); ShowWindow(window_, SW_SHOW); shadow_.Update(window_, dpi_, false, 20);
        SetForegroundWindow(window_); break;
    }
    Refresh();
}

void LanguagePracticeWindow::CreateControls()
{
    constexpr const wchar_t* labels[]{L"关闭", L"暂停", L"结束", L"展开", L"设置",
        L"English  英语", L"Русский  俄语", L"难度", L"话题", L"中文辅助：按需",
        L"朗读：开", L"开始练习", L"练习字幕", L"输入练习内容", L"发送",
        L"麦克风：关", L"键盘输入", L"字幕：开", L"慢一点", L"再说一遍", L"什么意思",
        L"重试上一条", L"语音对话", L"练习状态", L"实时对话", L"翻译填空",
        L"中文题目", L"补全译文", L"第 1 空", L"第 2 空", L"第 3 空",
        L"检查答案", L"提示", L"查看答案", L"下一题", L"答题反馈", L"语音悬浮窗",
        L"更多选项", L"启动语音", L"声音设置", L"朗读训练", L"本次错题", L"下一错题", L"返回当前", L"语音状态", L"保存到复习", L"持久复习", L"本轮句数", L"听反馈"};
    for (int i = 0; i < Count; ++i)
    {
        const bool combo = i == Level || i == Topic || i == ReadingQuestions;
        const bool edit = IsEdit(static_cast<Control>(i)) || i == Notice;
        const bool blank = i >= Blank1 && i <= Blank3;
        const bool label = i == Notice;
        DWORD style = WS_CHILD | WS_TABSTOP;
        if (combo) style |= CBS_DROPDOWNLIST | WS_VSCROLL;
        else if (blank) style |= ES_AUTOHSCROLL;
        else if (edit) style |= ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN
            | (i != Input ? ES_READONLY | WS_VSCROLL : 0);
        else if (label) style = WS_CHILD | SS_LEFT;
        else style |= BS_OWNERDRAW | BS_NOTIFY;
        controls_[i] = CreateWindowExW(0,
            combo ? L"COMBOBOX" : edit ? L"EDIT" : label ? L"STATIC" : L"BUTTON",
            blank ? labels[i] : edit ? L"" : labels[i], style, 0, 0, 0, 0, window_,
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
    for (const auto* label : {L"单题 · 1 句", L"多题 · 5 句", L"多题 · 10 句", L"连续练习 · 按需下一句"})
        SendMessageW(controls_[ReadingQuestions], CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    SendMessageW(controls_[ReadingQuestions], CB_SETCURSEL, 0, 0);
    SendMessageW(controls_[Input], EM_SETLIMITTEXT, 2000, 0);
    SendMessageW(controls_[Transcript], EM_SETLIMITTEXT, 120000, 0);
    if (!SetWindowSubclass(controls_[Input], InputProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
        throw std::runtime_error("Practice input setup failed");
    for (const auto id : {Blank1, Blank2, Blank3})
    {
        SendMessageW(controls_[id], EM_SETLIMITTEXT, 64, 0);
        SetWindowTextW(controls_[id], L"");
        if (!SetWindowSubclass(controls_[id], InputProcedure, 1, reinterpret_cast<DWORD_PTR>(this)))
            throw std::runtime_error("Translation input setup failed");
    }
    SetWindowTextW(controls_[Input], (Reading() ? session_.ReadingDraft() : session_.Draft()).c_str());
    if (!SetTimer(window_, MeterTimer, 50, nullptr))
        throw std::runtime_error("Practice UI timer unavailable");
}

void LanguagePracticeWindow::Hide() noexcept
{
    if (IsBusy()) return;
    session_.Pause();
    if (reviewWindow_) reviewWindow_->Hide();
    voiceWindow_.Hide();
    if (window_) ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false, 20);
}
void LanguagePracticeWindow::Destroy() noexcept
{
    session_.Pause();
    if (reviewWindow_) reviewWindow_->Destroy();
    reviewOpened_ = false;
    voiceWindow_.Destroy();
    shadow_.Destroy();
    if (window_) { KillTimer(window_, MeterTimer); DestroyWindow(window_); }
    if (font_) DeleteObject(font_);
    if (smallFont_) DeleteObject(smallFont_);
    if (lessonFont_) DeleteObject(lessonFont_);
    font_ = smallFont_ = lessonFont_ = nullptr;
    controls_ = {}; transcriptCache_.clear(); revision_ = 0; questionNumber_ = 0;
}
bool LanguagePracticeWindow::IsVisible() const noexcept { return (window_ && IsWindowVisible(window_)) || voiceWindow_.IsVisible() || (reviewWindow_ && reviewWindow_->IsVisible()); }
void LanguagePracticeWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); voiceWindow_.ClampToWorkArea(); if (reviewWindow_) reviewWindow_->ClampToWorkArea(); }
void LanguagePracticeWindow::SetTopmost(bool topmost) noexcept
{
    topmost_ = topmost; voiceWindow_.SetTopmost(topmost);
    if (reviewWindow_) reviewWindow_->SetTopmost(topmost);
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

void LanguagePracticeWindow::SetView(V::PracticeView view)
{
    if (view_ != view) scrollOffset_ = 0;
    view_ = view;
    const bool compact = view == V::PracticeView::Compact;
    const bool largeLesson = Lesson() && view == V::PracticeView::Expanded;
    auto style = GetWindowLongPtrW(window_, GWL_STYLE);
    SetWindowLongPtrW(window_, GWL_STYLE, largeLesson ? style | WS_THICKFRAME : style & ~static_cast<LONG_PTR>(WS_THICKFRAME));
    SetWindowPos(window_, nullptr, 0, 0, RuntimeUiTheme::Scale(largeLesson ? 920 : compact ? 460 : 560, dpi_),
        RuntimeUiTheme::Scale(compact ? 148 : view == V::PracticeView::Setup ? (advanced_ ? 708 : 566) + (Reading() ? 70 : 0)
            : Lesson() ? 790 : 710, dpi_),
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    ClampToWorkArea(); Layout(); revision_ = 0; Refresh();
}

void LanguagePracticeWindow::Layout()
{
    if (!window_ || layingOut_ || !controls_[0]) return;
    layingOut_ = true;
    struct Guard { bool& flag; ~Guard() { flag = false; } } guard{layingOut_};
    RuntimeUiTheme::SetLayoutDpi(window_,dpi_);
    const auto s = [this](int n) { return RuntimeUiTheme::Scale(n, dpi_); };
    RECT client{}; GetClientRect(window_, &client);
    const bool compact = view_ == V::PracticeView::Compact;
    const int header = compact ? 64 : 76, footer = compact ? 0 : 74;
    const int bodyHeight = std::max(1, static_cast<int>(client.bottom) - s(header + footer));
    int content = compact ? 0 : view_ == V::PracticeView::Setup
        ? (advanced_ ? 558 : 414) + (Reading() ? 70 : 0) : Lesson() ? Reading() && session_.Keyboard() ? 774 : 676 : advanced_ ? 614 : 550;
    if(!compact&&Lesson()&&!Reading()&&session_.Exercise()) {
        const int initialWidth=MulDiv(client.right,96,dpi_);
        const auto sentence=V::ArrangePracticeSentence(session_.Exercise()->parts,
            {20.0f,308.0f,static_cast<float>(initialWidth-20),420.0f},initialWidth>=800?21.0f:18.0f);
        content=std::max(content,static_cast<int>(std::ceil(sentence.bottom))-header+268);
    }
    scrollMaximum_ = std::max(0, s(content) - bodyHeight);
    scrollOffset_ = std::clamp(scrollOffset_, 0, scrollMaximum_);
    SCROLLINFO sc{sizeof(SCROLLINFO)}; sc.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    sc.nMax = s(content) - 1; sc.nPage = bodyHeight; sc.nPos = scrollOffset_;
    SetScrollInfo(window_, SB_VERT, &sc, TRUE); GetClientRect(window_, &client);
    const int width = MulDiv(client.right, 96, dpi_);
    const int bodyBottom = std::max(s(header) + 1, static_cast<int>(client.bottom) - s(footer));
    const auto old = font_, oldSmall = smallFont_, oldLesson = lessonFont_;
    font_ = FloatingToolStyle::Font(dpi_, 14); smallFont_ = FloatingToolStyle::Font(dpi_, 11);
    lessonFont_ = FloatingToolStyle::Font(dpi_, width >= 800 ? 21 : 18, FW_MEDIUM);
    bodyControls_.fill(false);
    for (auto child : controls_) {
        ShowWindow(child, SW_HIDE); SetWindowRgn(child, nullptr, FALSE);
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font_), FALSE);
    }
    const auto fixed = [&](Control id, int x, int y, int w, int h) {
        MoveWindow(controls_[id], s(x), y, s(std::max(1,w)), s(h), TRUE);
        ShowWindow(controls_[id], SW_SHOW);
    };
    const auto place = [&](Control id, int x, int y, int w, int h) {
        const int top = s(header + y) - scrollOffset_;
        bodyControls_[id] = true;
        MoveWindow(controls_[id], s(x), top, s(std::max(1,w)), s(h), TRUE);
        const int closedHeight = (id == Level || id == Topic || id == ReadingQuestions) ? s(38) : s(h);
        const int a = std::clamp(s(header) - top, 0, closedHeight);
        const int b = std::max(a, std::clamp(bodyBottom - top, 0, closedHeight));
        HRGN region = CreateRectRgn(0, a, s(std::max(1,w)), b);
        if (region && !SetWindowRgn(controls_[id], region, FALSE)) DeleteObject(region);
        ShowWindow(controls_[id], SW_SHOW);
    };
    const int half = (width - 48) / 2, third = (width - 56) / 3, quarter = (width - 64) / 4;
    for (int i=0;i<Count;++i) if (!IsEdit(static_cast<Control>(i)) && i!=Notice && i!=Level && i!=Topic && i!=ReadingQuestions)
        RuntimeUiTheme::SetButtonRole(controls_[i], RuntimeUiTheme::ButtonRole::Secondary);
    for (auto id : {Close, Expand, More, VoiceDetails, Settings, SaveReview, OpenReview})
        RuntimeUiTheme::SetButtonRole(controls_[id], RuntimeUiTheme::ButtonRole::Quiet);
    for (auto id : {Start, Send, CheckAnswer})
        RuntimeUiTheme::SetButtonRole(controls_[id], RuntimeUiTheme::ButtonRole::Primary);
    RuntimeUiTheme::SetButtonRole(controls_[End], RuntimeUiTheme::ButtonRole::Danger);
    if (view_ == V::PracticeView::Setup) {
        fixed(Close,width-76,s(19),56,36); fixed(OpenReview,width-198,s(19),114,36);
        place(ConversationMode,20,38,third,42); place(TranslationMode,28+third,38,third,42);
        place(ReadingMode,36+third*2,38,third,42);
        place(English,20,124,half,38); place(Russian,28+half,124,half,38);
        place(Level,20,196,half,190); place(Topic,28+half,196,half,190);
        const int gap = Reading() ? 70 : 0;
        if (Reading()) place(ReadingQuestions,20,266,width-40,190);
        place(More,20,246+gap,quarter,36); place(StartVoice,28+quarter,246+gap,quarter,36);
        place(VoiceSettings,36+quarter*2,246+gap,quarter,36); place(VoiceDetails,44+quarter*3,246+gap,quarter,36);
        if (advanced_) {
            place(VoiceMode,20,316+gap,half,36); place(Keyboard,28+half,316+gap,half,36);
            place(Chinese,20,360+gap,width-40,36); place(ReadAloud,20,404+gap,half,36);
            place(Microphone,28+half,404+gap,half,36);
        }
        place(Notice,20,(advanced_?456:300)+gap,width-40,advanced_?88:96);
        fixed(Start,20,std::max(s(header),static_cast<int>(client.bottom)-s(54)),width-40,38);
        SetWindowTextW(controls_[Start],session_.Active()?L"继续练习":L"开始练习");
    } else {
        fixed(Pause,width-244,s(19),64,36); fixed(End,width-172,s(19),92,36);
        if (!compact) fixed(VoiceDetails,width-368,s(19),116,36);
        fixed(Expand,width-72,s(19),52,36); SetWindowTextW(controls_[Expand],compact?L"展开":L"收起");
        if (!compact) {
            place(SaveReview,20,14,half,34); place(OpenReview,28+half,14,half,34);
            const int footerY = std::max(s(header),static_cast<int>(client.bottom)-s(54));
            if (Lesson()) {
                SetWindowTextW(controls_[End],L"结束练习");
                place(Source,20,88,width-40,108);
                SendMessageW(controls_[Source],WM_SETFONT,reinterpret_cast<WPARAM>(lessonFont_),FALSE);
                int answerBottom=344;
                sentenceArea_={20.0f,308.0f,static_cast<float>(width-20),420.0f};
                if (!Reading() && session_.Exercise()) {
                    const auto sentence=V::ArrangePracticeSentence(session_.Exercise()->parts,sentenceArea_,width>=800?21.0f:18.0f);
                    answerBottom=static_cast<int>(std::ceil(sentence.bottom))-header;
                    for (std::size_t i=0;i<session_.Exercise()->blanks.size();++i) {
                        const auto r=sentence.blanks[i]; const auto id=static_cast<Control>(Blank1+i);
                        place(id,static_cast<int>(r.left),static_cast<int>(r.top)-header,
                            static_cast<int>(std::ceil(r.right-r.left)),static_cast<int>(std::ceil(r.bottom-r.top)));
                        SendMessageW(controls_[id],WM_SETFONT,reinterpret_cast<WPARAM>(lessonFont_),FALSE);
                    }
                } else {
                    place(Question,20,236,width-40,100);
                    SendMessageW(controls_[Question],WM_SETFONT,reinterpret_cast<WPARAM>(lessonFont_),FALSE);
                    if (session_.Keyboard()) {place(Input,20,370,width-40,72);answerBottom=442;}
                }
                const int y=std::max(382,answerBottom+42);
                place(Feedback,20,y,width-40,112); place(Hint,20,y+124,half,36);
                place(Reading()?Keyboard:Reveal,28+half,y+124,half,36);
                place(More,20,y+172,Reading()?half:quarter,34);
                if (Reading()) place(FeedbackVoice,28+half,y+172,half,34);
                if (!Reading()) {
                    place(ReviewMistakes,28+quarter,y+172,quarter,34);
                    place(NextMistake,36+quarter*2,y+172,quarter,34);
                    place(ReturnCurrent,44+quarter*3,y+172,quarter,34);
                }
                const bool manual=Reading()&&session_.Keyboard();
                fixed(CheckAnswer,20,footerY,manual?third:half,38);
                if(manual)fixed(Send,28+third,footerY,third,38);
                fixed(NextQuestion,manual?36+third*2:28+half,footerY,manual?third:half,38);
            } else {
                SetWindowTextW(controls_[End],L"结束");
                if(captions_)place(Transcript,20,88,width-40,160);
                for(const auto [n,id]:{std::pair{0,Slow},std::pair{1,Repeat},std::pair{2,Meaning},std::pair{3,Retry}})
                    place(id,20+n*(quarter+8),260,quarter,36);
                place(Input,20,332,width-40,96);
                if(advanced_) {
                    place(VoiceMode,20,452,third,36);place(Keyboard,28+third,452,third,36);
                    place(Microphone,36+third*2,452,third,36);
                    place(ReadAloud,20,500,half,36);place(Captions,28+half,500,half,36);
                } else place(Record,20,452,half,34);
                place(StartVoice,20,advanced_?550:500,half,36);
                place(VoiceSettings,28+half,advanced_?550:500,half,36);
                fixed(More,20,footerY,third,38);fixed(Settings,28+third,footerY,third,38);
                fixed(Send,36+third*2,footerY,width-56-third*2,38);
            }
        }
    }
    SendMessageW(controls_[Notice],WM_SETFONT,reinterpret_cast<WPARAM>(smallFont_),FALSE);
    UpdateTranslationScrollbars();
    if(old)DeleteObject(old);if(oldSmall)DeleteObject(oldSmall);if(oldLesson)DeleteObject(oldLesson);
    V::ShapeWindow(window_,dpi_,false,20);shadow_.Update(window_,dpi_,false,20);
    InvalidateRect(window_,nullptr,TRUE);
}

void LanguagePracticeWindow::UpdateTranslationScrollbars()
{
    if (!Lesson() || !font_) return;
    for (const auto id : {Source, Question, Feedback, Input})
    {
        if (id == Input && (!Reading() || !session_.Keyboard())) continue;
        const HDC dc = GetDC(controls_[id]);
        if (!dc) continue;
        const auto previous = SelectObject(dc, reinterpret_cast<HFONT>(SendMessageW(controls_[id], WM_GETFONT, 0, 0)));
        TEXTMETRICW metrics{}; GetTextMetricsW(dc, &metrics);
        RECT client{}; GetClientRect(controls_[id], &client);
        const auto lines = SendMessageW(controls_[id], EM_GETLINECOUNT, 0, 0);
        ShowScrollBar(controls_[id], SB_VERT, lines * std::max(1L, metrics.tmHeight) > client.bottom - 4);
        SelectObject(dc, previous); ReleaseDC(controls_[id], dc);
    }
}

void LanguagePracticeWindow::Refresh()
{
    if (reviewWindow_ && reviewWindow_->IsVisible()) { reviewWindow_->Refresh(); return; }
    if (onGetVoiceSelectionState) session_.SetVoiceSelectionState(onGetVoiceSelectionState());
    if (voiceWindow_.IsVisible()) voiceWindow_.Refresh();
    if (!window_ || !controls_[0] || revision_ == session_.Revision()) return;
    revision_ = session_.Revision();
    const bool readingManual = Reading() && session_.Keyboard();
    if (voiceReady_ != session_.VoiceReady() || retryVisible_ != session_.CanRetry()
        || readingManual_ != readingManual || voiceRecovery_ != VoiceRecoveryVisible())
    {
        voiceReady_ = session_.VoiceReady(); retryVisible_ = session_.CanRetry();
        readingManual_ = readingManual; voiceRecovery_ = VoiceRecoveryVisible();
        if (view_ == V::PracticeView::Setup) { SetView(view_); return; }
        Layout();
    }
    const auto caption = [&](Control id, const wchar_t* text) { SetWindowTextW(controls_[id], text); };
    caption(Pause, session_.Paused() ? L"继续" : L"暂停");
    caption(ReadAloud, session_.ReadAloud() ? L"朗读：开" : L"朗读：关");
    caption(Microphone, !session_.Microphone() ? L"麦克风：关"
        : session_.MicrophoneBlocked() ? L"麦克风：未就绪" : L"麦克风：开");
    caption(Captions, captions_ ? L"字幕：开" : L"字幕：关");
    caption(Record, L"返回语音悬浮窗");
    caption(More, advanced_ ? L"收起选项" : L"更多选项");
    caption(CheckAnswer, session_.CanRetry() ? L"重试出题" : Reading() ? session_.MicrophoneBlocked() ? L"重试收音" : session_.ReadingListening() ? L"正在听你读"
        : session_.ReadingResult() ? L"再读一次" : L"开始朗读" : L"检查答案");
    caption(NextQuestion, Reading() ? session_.ReadingRoundComplete() ? L"再练一组" : L"下一句" : L"下一题");
    caption(Hint, Reading() ? L"听示范" : L"提示");
    caption(Keyboard, Reading() ? L"手动核对" : L"键盘输入");
    caption(Send, Reading() ? L"核对词句" : L"发送");
    caption(StartVoice, StartVoiceCaption(session_));
    caption(VoiceDetails, voiceDetails_ && !VoiceRecoveryNeeded() ? L"简要状态" : L"语音状态");
    caption(Chinese, draftSettings_.chineseHelp ? L"中文辅助：按需" : L"中文辅助：仅求助");
    EnableWindow(controls_[Send], Reading() ? session_.Keyboard() && session_.CanCheckReading() : session_.CanSubmit());
    EnableWindow(controls_[Input], Reading() ? session_.Active() && !session_.HasPendingRequest() : TRUE);
    EnableWindow(controls_[Retry], session_.CanRetry());
    EnableWindow(controls_[Microphone], !Lesson());
    EnableWindow(controls_[VoiceMode], !Lesson());
    EnableWindow(controls_[Slow], session_.CanReplayReply());
    EnableWindow(controls_[Repeat], session_.CanReplayReply());
    EnableWindow(controls_[Meaning], session_.CanSubmit());
    EnableWindow(controls_[Record], session_.Active() && !Lesson());
    EnableWindow(controls_[FeedbackVoice], session_.CanReplayReadingFeedback());
    for (const auto id : {English, Russian, Level, Topic, Chinese, ConversationMode, TranslationMode, ReadingMode, ReadingQuestions})
        EnableWindow(controls_[id], !session_.Active());
    EnableWindow(controls_[CheckAnswer], session_.CanRetry() || (Reading() ? session_.CanBeginReading() : session_.CanCheckTranslation()));
    EnableWindow(controls_[NextQuestion], Reading() ? session_.CanNextReading() || (session_.CanCheckReading() && session_.ReadingRoundComplete()) : session_.CanNextTranslation());
    EnableWindow(controls_[Hint], Reading() ? session_.CanReplayReply() : session_.CanSubmit() && session_.Exercise() && !session_.TranslationRevealed());
    EnableWindow(controls_[Reveal], session_.CanSubmit() && session_.Exercise() && !session_.TranslationRevealed());
    EnableWindow(controls_[ReviewMistakes], session_.CanBeginTranslationReview());
    EnableWindow(controls_[NextMistake], session_.CanNextTranslationMistake());
    EnableWindow(controls_[ReturnCurrent], session_.CanReturnFromTranslationReview());
    EnableWindow(controls_[StartVoice], CanStartVoice(session_, static_cast<bool>(onStartVoice)));
    EnableWindow(controls_[VoiceSettings], static_cast<bool>(onOpenVoiceSettings));
    EnableWindow(controls_[OpenReview], reviewWindow_ && !IsBusy());
    EnableWindow(controls_[SaveReview], reviewWindow_ && !IsBusy() && !session_.ReviewSources().empty());
    std::wstring notice;
    if (view_ == V::PracticeView::Setup)
    {
        if (VoiceRecoveryVisible())
        {
            notice = session_.VoicePreparationStatus()
                + L"\r\n语音不可用时，可关闭朗读并用键盘练习。\r\n\r\n" + session_.VoicePreparationDetails();
            notice += options_.provider == ChatProvider::DeepSeek
                ? L"\r\n\r\n使用当前 DeepSeek 配置 · 出题与对话会产生原有 API 用量"
                : L"\r\n\r\n使用当前 Ollama 配置 · 练习仅在本次会话中保留";
        }
        else if (session_.Active()) notice = L"结束当前练习后，可更换语言与话题。";
        else if (session_.HasPendingRequest()) notice = L"正在结束上一条请求…";
        else if (!session_.VoiceReady()) notice = session_.VoicePreparationStatus();
        else notice = options_.provider == ChatProvider::DeepSeek
            ? L"使用当前 DeepSeek 配置 · 出题与对话会产生原有 API 用量"
            : L"使用当前 Ollama 配置 · 练习仅在本次会话中保留";
    }
    const bool newQuestion = questionNumber_ != session_.QuestionNumber();
    if (newQuestion)
    {
        questionNumber_ = session_.QuestionNumber();
        updatingInput_ = true;
        for (const auto id : {Blank1, Blank2, Blank3}) SetWindowTextW(controls_[id], L"");
        updatingInput_ = false;
        Layout();
    }
    if (Reading())
    {
        const auto& exercise = session_.Reading();
        const auto setText = [&](Control id, const std::wstring& text)
        { if (WindowText(controls_[id]) != text) SetWindowTextW(controls_[id], text.c_str()); };
        setText(Source, exercise ? session_.ReadingProgress() + L"\r\n" + exercise->source : L"正在准备朗读句子…");
        setText(Question, exercise ? exercise->sentence : L"");
        setText(Feedback, session_.ReadingFeedback());
        updatingInput_ = true;
        setText(Input, session_.ReadingDraft());
        updatingInput_ = false;
        UpdateTranslationScrollbars();
    }
    else if (Lesson())
    {
        const auto& exercise = session_.Exercise();
        const auto setText = [&](Control id, const std::wstring& text)
        { if (WindowText(controls_[id]) != text) SetWindowTextW(controls_[id], text.c_str()); };
        setText(Source, exercise ? exercise->source : L"等待题目…");
        setText(Question, exercise ? exercise->Question() : L"小棉正在准备填空题。答案会在作答后显示。");
        setText(Feedback, session_.TranslationFeedback());
        updatingInput_ = true;
        const auto& drafts = session_.TranslationDrafts();
        for (std::size_t i = 0; i < 3; ++i)
        {
            const auto id = static_cast<Control>(Blank1 + i);
            if (i < drafts.size()) setText(id, drafts[i]);
            SendMessageW(controls_[id], EM_SETREADONLY, session_.TranslationRevealed(), 0);
            EnableWindow(controls_[id], session_.Active() && !session_.Paused() && !session_.HasPendingRequest());
        }
        updatingInput_ = false;
        UpdateTranslationScrollbars();
        if (newQuestion && exercise && view_ == V::PracticeView::Expanded && IsVisible()
            && GetForegroundWindow() == window_) SetFocus(controls_[Blank1]);
    }
    else if (WindowText(controls_[Input]) != session_.Draft())
    {
        updatingInput_ = true;
        SetWindowTextW(controls_[Input], session_.Draft().c_str());
        updatingInput_ = false;
    }
    if (WindowText(controls_[Notice]) != notice) SetWindowTextW(controls_[Notice], notice.c_str());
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

void LanguagePracticeWindow::Paint(HDC dc, const RECT& bounds)
{
    V::PracticePresentation p;
    const auto title = session_.Title(), status = session_.Status();
    const auto& playback = session_.Playback();
    p.title = title; p.status = status; p.current = playback.Current();
    p.speechLevel = session_.SpeechLevel(); p.progress = playback.Progress();
    p.lineIndex = playback.LineIndex(); p.lineCount = playback.LineCount();
    p.translation = Lesson(); p.captions = captions_; p.history = history_ && captions_;
    p.readingMode = Reading();
    p.advanced = advanced_;
    p.speaking = session_.Phase() == PracticePhase::Speaking;
    p.paused = session_.Paused();
    const bool capturing = session_.Active() && !session_.Paused() && !session_.Keyboard() && session_.Microphone();
    p.listening = capturing && session_.InputPhase() == PracticeInputPhase::Listening;
    p.hearing = capturing && session_.InputPhase() == PracticeInputPhase::Hearing;
    p.animation = static_cast<float>(GetTickCount64() % 1600) / 1600;
    std::array<std::wstring, 3> marks;
    if (Reading() && session_.Reading())
    {
        if (view_ != V::PracticeView::Expanded) p.sentenceParts = &session_.Reading()->parts;
        p.questionNumber = session_.QuestionNumber();
    }
    if (p.translation && session_.Exercise())
    {
        p.sentenceParts = &session_.Exercise()->parts;
        p.questionNumber = session_.QuestionNumber(); p.blankCount = session_.Exercise()->blanks.size();
        if (view_ == V::PracticeView::Compact) p.current = session_.Exercise()->source;
        p.revealed = session_.TranslationRevealed();
        for (std::size_t i = 0; i < p.blankCount; ++i)
        {
            const auto& results = session_.TranslationResults();
            p.correct[i] = i < results.size() && results[i];
            marks[i] = p.revealed ? session_.Exercise()->blanks[i].answer
                : i < results.size() ? results[i] ? L"正确" : L"再想一想" : L"";
            p.marks[i] = marks[i];
        }
    }
    if (view_ == V::PracticeView::Compact)
    {
        V::PaintPractice(dc, bounds, dpi_, view_, p);
        return;
    }
    RuntimeUiTheme::DrawPageSurface(dc, bounds, dpi_);
    const auto s = [this](int n) { return RuntimeUiTheme::Scale(n, dpi_); };
    RECT header{0,0,bounds.right,s(76)}, footer{0,std::max(s(76),static_cast<int>(bounds.bottom)-s(74)),bounds.right,bounds.bottom};
    RuntimeUiTheme::DrawHeaderSurface(dc,header,dpi_);
    RuntimeUiTheme::DrawFooterSurface(dc,footer,dpi_);
    const int saved=SaveDC(dc);
    SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RuntimeUiTheme::Text);
    if(lessonFont_)SelectObject(dc,lessonFont_);
    RECT titleRect{s(20),s(14),bounds.right-s(view_==V::PracticeView::Setup?210:384),s(42)};
    const wchar_t* pageTitle=view_==V::PracticeView::Setup?L"外语练习":Reading()?L"词句练习":Lesson()?L"翻译填空":L"和小棉练对话";
    DrawTextW(dc,pageTitle,-1,&titleRect,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    if(smallFont_)SelectObject(dc,smallFont_);
    SetTextColor(dc,RuntimeUiTheme::MutedText);
    RECT sub{s(20),s(47),bounds.right-s(20),s(68)};
    const wchar_t* description=view_==V::PracticeView::Setup?L"选一种方式，从一次真实练习开始。"
        :Lesson()?L"先作答，再看反馈；想回顾的内容可以存入复习。":L"用自己的话表达，按自己的节奏继续。";
    DrawTextW(dc,description,-1,&sub,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    RECT state{s(20),footer.top+s(2),bounds.right-s(20),footer.top+s(18)};
    DrawTextW(dc,status.c_str(),static_cast<int>(status.size()),&state,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    IntersectClipRect(dc,0,s(76),bounds.right,footer.top);
    const auto label=[&](const wchar_t* text,int y) {
        RECT r{s(20),s(76+y)-scrollOffset_,bounds.right-s(20),s(76+y+24)-scrollOffset_};
        SetTextColor(dc,RuntimeUiTheme::MutedText);
        if(font_)SelectObject(dc,font_);
        DrawTextW(dc,text,-1,&r,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    };
    if(view_==V::PracticeView::Setup) {
        label(L"练习方式",8);label(L"练习语言",94);label(L"难度与话题",168);
        if(Reading())label(L"本轮练习句数",238);
        if(advanced_)label(L"输入与辅助选项",286+(Reading()?70:0));
    } else if(Lesson()) {
        label(L"01  看懂题目",58);label(Reading()?L"02  用自己的方式作答":L"02  补全句子",206);
        if(!Reading()&&session_.Exercise()) {
            const auto sentence=V::ArrangePracticeSentence(session_.Exercise()->parts,sentenceArea_,
                MulDiv(bounds.right,96,dpi_)>=800?21.0f:18.0f);
            if(lessonFont_)SelectObject(dc,lessonFont_);
            SetTextColor(dc,RuntimeUiTheme::Text);
            for(const auto& run:sentence.runs) {
                RECT r=V::Pixels(run.bounds,dpi_);r.top-=scrollOffset_;r.bottom-=scrollOffset_;
                DrawTextW(dc,run.text.data(),static_cast<int>(run.text.size()),&r,DT_LEFT|DT_SINGLELINE|DT_NOPREFIX);
            }
            if(smallFont_)SelectObject(dc,smallFont_);
            for(std::size_t i=0;i<p.blankCount&&i<3;++i)if(!p.marks[i].empty()){
                RECT mark=V::Pixels(sentence.blanks[i],dpi_);
                mark.top=mark.bottom+s(4)-scrollOffset_;mark.bottom=mark.top+s(22);
                SetTextColor(dc,p.revealed?RuntimeUiTheme::MutedText:p.correct[i]?RuntimeUiTheme::Success:RuntimeUiTheme::Danger);
                DrawTextW(dc,p.marks[i].data(),static_cast<int>(p.marks[i].size()),&mark,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
            }
        }
        RECT feedback{};GetWindowRect(controls_[Feedback],&feedback);MapWindowPoints(nullptr,window_,reinterpret_cast<POINT*>(&feedback),2);
        if(font_)SelectObject(dc,font_);SetTextColor(dc,RuntimeUiTheme::MutedText);
        RECT caption{s(20),feedback.top-s(28),bounds.right-s(20),feedback.top-s(4)};
        DrawTextW(dc,L"03  核对与反馈",-1,&caption,DT_SINGLELINE|DT_NOPREFIX);
        if(Reading()&&session_.Keyboard())label(L"你的文字作答",340);
    } else {
        label(L"对话与字幕",58);label(L"你的表达",302);
    }
    if(saved)RestoreDC(dc,saved);
}

std::wstring LanguagePracticeWindow::ReadInput() const { return WindowText(controls_[Input]); }
void LanguagePracticeWindow::SendDraft()
{
    if (FloatingToolStyle::ImeActive(controls_[Input])) return;
    if (Reading())
    {
        // WM_COMMAND and Enter must obey the same gate as the visible button.
        if (!session_.Keyboard() || !session_.CanCheckReading()) return;
        session_.SetReadingDraft(ReadInput());
        static_cast<void>(session_.Submit(session_.ReadingDraft()));
        Refresh();
        return;
    }
    if (Lesson()) return;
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
    if (IsBusy()) return;
    if (session_.Active() && (control == English || control == Russian || control == Level
        || control == Topic || control == Chinese || control == ConversationMode
        || control == TranslationMode || control == ReadingMode || control == ReadingQuestions)) return;
    switch (control)
    {
    case OpenReview:
    case SaveReview:
    {
        if (!reviewWindow_) break;
        for (const auto input : {Input, Blank1, Blank2, Blank3})
        {
            const HWND edit = controls_[input];
            if (GetFocus() != edit) continue;
            if (const HIMC context = ImmGetContext(edit))
            { ImmNotifyIME(context, NI_COMPOSITIONSTR, CPS_COMPLETE, 0); ImmReleaseContext(edit, context); }
        }
        const auto sources = session_.ReviewSources();
        const auto language = session_.Active() ? session_.Settings().language : draftSettings_.language;
        if (control == SaveReview && sources.empty()) break;
        session_.Pause(); voiceWindow_.Hide();
        const bool opened = control == SaveReview
            ? reviewWindow_->ShowCapture(owner_, anchor_, work_, dpi_, topmost_, sources)
            : reviewWindow_->Show(owner_, anchor_, work_, dpi_, topmost_, language);
        if (opened) { reviewOpened_ = true; ShowWindow(window_, SW_HIDE); shadow_.Update(window_, dpi_, false, 20); }
        break;
    }
    case Close: Hide(); break;
    case English: draftSettings_.language = PracticeLanguage::English; break;
    case Russian: draftSettings_.language = PracticeLanguage::Russian; break;
    case ConversationMode: draftSettings_.mode = PracticeMode::Conversation; session_.SetKeyboard(false); SetView(view_); break;
    case TranslationMode: draftSettings_.mode = PracticeMode::Translation; SetView(view_); break;
    case ReadingMode: draftSettings_.mode = PracticeMode::Reading; SetView(view_); break;
    case Chinese: draftSettings_.chineseHelp = !draftSettings_.chineseHelp; break;
    case ReadAloud: session_.SetReadAloud(!session_.ReadAloud()); break;
    case Microphone: session_.SetMicrophone(!session_.Microphone()); break;
    case Start:
        if (!session_.Active())
        {
            const bool keyboard = session_.Keyboard();
            draftSettings_.level = static_cast<int>(SendMessageW(controls_[Level], CB_GETCURSEL, 0, 0));
            draftSettings_.topic = static_cast<int>(SendMessageW(controls_[Topic], CB_GETCURSEL, 0, 0));
            constexpr int limits[]{1,5,10,0};
            const auto selected = std::clamp<int>(static_cast<int>(SendMessageW(controls_[ReadingQuestions], CB_GETCURSEL, 0, 0)),0,3);
            draftSettings_.readingQuestionLimit = limits[selected];
            const bool started = session_.Start(draftSettings_, options_);
            session_.SetKeyboard(keyboard);
            if (!started)
            {
                if (session_.Active()) SetView(V::PracticeView::Expanded);
                static_cast<void>(FloatingToolDialog::Show(window_, session_.Status().c_str(), L"外语练习", MB_OK | MB_ICONINFORMATION));
                if (session_.CanRetry()) SetFocus(controls_[Retry]);
                break;
            }
        }
        SetView(V::PracticeView::Expanded);
        if (!Lesson() && !session_.Keyboard()) { ShowVoice(); break; }
        SetFocus(controls_[Reading() && session_.Keyboard() ? Input
            : Lesson() ? session_.Exercise() ? Blank1 : Pause : session_.Keyboard() ? Input : Pause]); break;
    case Pause: if (session_.Paused()) session_.Resume(); else session_.Pause(); break;
    case End:
        if (Reading() && !ConfirmReadingNavigation(L"朗读文字尚未核对，结束练习后将丢弃。是否结束练习？", false)) break;
        if (Lesson() && !Reading() && !ConfirmTranslationNavigation(
            L"填空练习还有未检查的答案，结束练习后将丢弃。是否结束练习？", true, false)) break;
        session_.End(); voiceWindow_.Hide(); SetView(V::PracticeView::Setup); break;
    case Expand:
        if (!Lesson() && session_.Active()) { ShowVoice(); break; }
        SetView(view_ == V::PracticeView::Compact ? V::PracticeView::Expanded : V::PracticeView::Compact);
        SetFocus(controls_[Expand]); break;
    case Settings:
        if (Reading() && session_.Keyboard() && FloatingToolStyle::ImeActive(controls_[Input])) return;
        if (Lesson() && !Reading() && TranslationImeActive()) return;
        session_.Pause(); SetView(V::PracticeView::Setup); break;
    case Send: SendDraft(); break;
    case VoiceMode:
        session_.SetKeyboard(false);
        if (session_.Active() && !Lesson()) ShowVoice(); break;
    case Keyboard:
        session_.SetKeyboard(true);
        if (session_.Active() && !Lesson()) { ShowDetails(true); break; }
        if (session_.Active() && Reading())
        {
            if (view_ != V::PracticeView::Expanded) SetView(V::PracticeView::Expanded);
            else Layout();
        }
        SetFocus(controls_[view_ == V::PracticeView::Expanded ? Input : Keyboard]); break;
    case Captions: captions_ = !captions_; SetView(view_); break;
    case Slow: session_.ReplayReply(true); break;
    case Repeat: session_.ReplayReply(); break;
    case Meaning: static_cast<void>(session_.Submit(L"这句话什么意思")); break;
    case Retry:
        if (!session_.CanRetry()) break;
        if (Reading() && !ConfirmReadingNavigation(
            L"朗读文字尚未核对，重试成功生成句子后将丢弃当前草稿。是否继续？")) break;
        if (Lesson() && !Reading() && TranslationImeActive()) return;
        session_.Retry(); break;
    case CheckAnswer:
        if (Reading() && session_.Keyboard() && FloatingToolStyle::ImeActive(controls_[Input])) return;
        if (!Reading() && std::any_of(controls_.begin() + Blank1, controls_.begin() + Blank3 + 1,
            [](HWND input) { return FloatingToolStyle::ImeActive(input); })) return;
        if (session_.CanRetry()) Action(Retry);
        else if (Reading())
        {
            if (session_.BeginReading()) { Layout(); SetFocus(controls_[CheckAnswer]); }
        }
        else static_cast<void>(session_.CheckTranslation());
        break;
    case FeedbackVoice:
        session_.SetReadAloud(true); static_cast<void>(session_.ReplayReadingFeedback()); break;
    case Hint:
        if (Reading()) { session_.SetReadAloud(true); session_.ReplayReply(); }
        else session_.ShowTranslationHint(); break;
    case Reveal: session_.RevealTranslation(); break;
    case NextQuestion:
        if (Reading())
        {
            if (session_.CanCheckReading() && session_.ReadingResult()
                && ConfirmReadingNavigation(L"朗读文字尚未核对，下一句成功生成后将丢弃当前草稿。是否继续？"))
            {
                if (session_.ReadingRoundComplete()) static_cast<void>(session_.RestartReadingRound());
                else static_cast<void>(session_.NextReading());
            }
        }
        else if (session_.CanNextTranslation() && !TranslationImeActive())
            static_cast<void>(session_.NextTranslation());
        break;
    case ReviewMistakes:
        if (session_.CanBeginTranslationReview() && !TranslationImeActive())
            static_cast<void>(session_.BeginTranslationReview());
        break;
    case NextMistake:
        if (session_.CanNextTranslationMistake() && ConfirmTranslationNavigation(
            L"复习答案尚未检查，切换错题后将丢弃当前草稿。是否继续？"))
            static_cast<void>(session_.NextTranslationMistake());
        break;
    case ReturnCurrent:
        if (session_.CanReturnFromTranslationReview() && ConfirmTranslationNavigation(
            L"复习答案尚未检查，返回原题后将丢弃当前草稿。是否返回原题？"))
            static_cast<void>(session_.ReturnFromTranslationReview());
        break;
    case Record: session_.SetKeyboard(false); ShowVoice(); break;
    case More:
        if (Lesson() && session_.Active())
        {
            const HMENU menu = CreatePopupMenu(); if (!menu) break;
            AppendMenuW(menu, MF_STRING, 1, session_.ReadAloud() ? L"关闭答案朗读" : L"开启答案朗读");
            AppendMenuW(menu, MF_STRING | (session_.CanReplayReply() ? 0 : MF_GRAYED), 2, L"再听一遍答案");
            AppendMenuW(menu, MF_STRING | (session_.CanRetry() ? 0 : MF_GRAYED), 3, L"重试出题");
            AppendMenuW(menu, MF_STRING | (CanStartVoice(session_, static_cast<bool>(onStartVoice)) ? 0 : MF_GRAYED),
                4, StartVoiceCaption(session_));
            AppendMenuW(menu, MF_STRING | (onOpenVoiceSettings ? 0 : MF_GRAYED), 5, L"声音设置");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); AppendMenuW(menu, MF_STRING, 6, L"练习设置");
            AppendMenuW(menu, MF_STRING, 7, L"语音状态与恢复");
            RECT button{}; GetWindowRect(controls_[More], &button);
            const int choice = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_BOTTOMALIGN, button.left, button.top, window_, nullptr);
            DestroyMenu(menu);
            constexpr Control actions[]{ReadAloud, Repeat, Retry, StartVoice, VoiceSettings, Settings, VoiceDetails};
            if (choice >= 1 && choice <= 7) Action(actions[choice - 1]);
        }
        else { advanced_ = !advanced_; SetView(view_); }
        break;
    case StartVoice:
        if (onGetVoiceSelectionState) session_.SetVoiceSelectionState(onGetVoiceSelectionState());
        if (session_.VoicePreparationBusy()) break;
        if (onStartVoice)
        {
            const bool accepted = onStartVoice();
            if (onGetVoiceSelectionState) session_.SetVoiceSelectionState(onGetVoiceSelectionState());
            if (!accepted && !session_.VoicePreparationBusy())
                static_cast<void>(FloatingToolDialog::Show(window_, session_.VoicePreparationDetails().c_str(), L"启动语音", MB_OK | MB_ICONINFORMATION));
        }
        break;
    case VoiceDetails:
        if (Reading() && session_.Keyboard() && FloatingToolStyle::ImeActive(controls_[Input])) return;
        if (Lesson() && !Reading() && TranslationImeActive()) return;
        voiceDetails_ = view_ != V::PracticeView::Setup || VoiceRecoveryNeeded() || !voiceDetails_;
        if (view_ != V::PracticeView::Setup) session_.Pause();
        SetView(V::PracticeView::Setup); SetFocus(controls_[Notice]); break;
    case VoiceSettings: session_.Pause(); if (onOpenVoiceSettings) onOpenVoiceSettings(); break;
    default: break;
    }
    revision_ = 0; Refresh();
}

bool LanguagePracticeWindow::ConfirmExit()
{
    if (reviewWindow_ && !reviewWindow_->ConfirmExit()) return false;
    session_.Pause();
    if (session_.Draft().empty() && !session_.HasUnfinishedTranslationDraft()
        && !session_.HasUnfinishedReadingDraft()) return true;
    const int answer = FloatingToolDialog::Show(window_, L"外语练习还有未发送草稿、未检查的填空或未核对的朗读文字，退出后将丢弃。是否退出？",
        L"小棉 · 外语练习", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    if (answer != IDYES) { if (window_) { ShowWindow(window_, SW_SHOW); SetView(V::PracticeView::Expanded); } return false; }
    return true;
}

bool LanguagePracticeWindow::ConfirmReadingNavigation(const wchar_t* prompt, bool resumeOnConfirm)
{
    if (Reading() && session_.Keyboard() && FloatingToolStyle::ImeActive(controls_[Input])) return false;
    if (!session_.HasUnfinishedReadingDraft()) return true;
    const bool wasPaused = session_.Paused();
    session_.Pause();
    const bool confirmed = FloatingToolDialog::Show(window_, prompt, L"小棉 · 外语练习",
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    if (!wasPaused && (!confirmed || resumeOnConfirm)) session_.Resume(true);
    return confirmed;
}

bool LanguagePracticeWindow::TranslationImeActive() const noexcept
{
    return std::any_of(controls_.begin() + Blank1, controls_.begin() + Blank3 + 1,
        [](HWND input) { return FloatingToolStyle::ImeActive(input); });
}

bool LanguagePracticeWindow::ConfirmTranslationNavigation(const wchar_t* prompt,
    bool includeOriginalDraft, bool resumeOnConfirm)
{
    if (TranslationImeActive()) return false;
    if (!(includeOriginalDraft ? session_.HasUnfinishedTranslationDraft()
        : session_.HasUnfinishedCurrentTranslationDraft())) return true;
    const bool wasPaused = session_.Paused();
    session_.Pause();
    const bool confirmed = FloatingToolDialog::Show(window_, prompt, L"小棉 · 外语练习",
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
    if (!wasPaused && (!confirmed || resumeOnConfirm)) session_.Resume(true);
    return confirmed;
}

bool LanguagePracticeWindow::PreTranslateMessage(const MSG& message) noexcept
{
    try
    {
        if (reviewWindow_ && reviewWindow_->PreTranslateMessage(message)) return true;
        if (voiceWindow_.PreTranslateMessage(message)) return true;
        if (!window_ || !IsWindowVisible(window_) || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
        if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
        {
            if (FloatingToolStyle::ImeActive(message.hwnd)) return false;
            if (!Lesson() && session_.Active()) ShowVoice();
            else if (view_ == V::PracticeView::Expanded) SetView(V::PracticeView::Compact); else Hide();
            return true;
        }
        if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN
            && (message.hwnd == controls_[Blank1] || message.hwnd == controls_[Blank2] || message.hwnd == controls_[Blank3]))
        {
            if (FloatingToolStyle::ImeActive(message.hwnd)) return false;
            Action(CheckAnswer); return true;
        }
        if (message.hwnd == controls_[Input] && message.message == WM_KEYDOWN && message.wParam == VK_RETURN)
        {
            if (FloatingToolStyle::ImeActive(controls_[Input]) || (GetKeyState(VK_SHIFT) & 0x8000)) return false;
            SendDraft(); return true;
        }
        if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN)
        {
            for (int i = 0; i < Count; ++i)
                if (i != Level && i != Topic && i != ReadingQuestions && !IsEdit(static_cast<Control>(i)) && i != Notice
                    && message.hwnd == controls_[i] && IsWindowEnabled(message.hwnd))
                { Action(static_cast<Control>(i)); return true; }
        }
        // Do not let dialog navigation consume multiline typing / IME keys.
        for (int i = 0; i < Count; ++i)
            if (IsEdit(static_cast<Control>(i)) && message.hwnd == controls_[i]
                && (message.message != WM_KEYDOWN || message.wParam != VK_TAB)) return false;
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
    if ((message == WM_PAINT || message == WM_PRINTCLIENT) && GetWindowTextLengthW(window) == 0 && !FloatingToolStyle::ImeActive(window))
    {
        auto* self = reinterpret_cast<LanguagePracticeWindow*>(data);
        const HDC dc = message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : GetDC(window);
        if (dc)
        {
            const int saved = SaveDC(dc);
            RECT r{}; GetClientRect(window, &r);
            if (self->font_) SelectObject(dc, self->font_);
            SetTextColor(dc, RGB(105, 119, 107)); SetBkMode(dc, TRANSPARENT);
            const int id = GetDlgCtrlID(window) - FirstId;
            const auto placeholder = id >= Blank1 && id <= Blank3
                ? L"填写第 " + std::to_wstring(id - Blank1 + 1) + L" 空"
                : std::wstring(self->Reading() ? L"输入要核对的词句…" : L"输入内容…");
            DrawTextW(dc, placeholder.c_str(), -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
            if (saved) RestoreDC(dc, saved);
            if (message != WM_PRINTCLIENT) ReleaseDC(window, dc);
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
    case WM_NCCALCSIZE:
        if (Lesson() && view_ == V::PracticeView::Expanded) return 0;
        break;
    case WM_GETMINMAXINFO:
        if (Lesson() && view_ == V::PracticeView::Expanded)
        {
            auto& limits = *reinterpret_cast<MINMAXINFO*>(lParam);
            const auto work = FloatingToolStyle::WorkArea(window_);
            limits.ptMinTrackSize = {std::min(RuntimeUiTheme::Scale(640, dpi_), static_cast<int>(work.right - work.left)),
                std::min(RuntimeUiTheme::Scale(560, dpi_), static_cast<int>(work.bottom - work.top))};
            return 0;
        }
        break;
    case WM_SIZE: Layout(); return 0;
    case WM_VSCROLL:
        {
            SCROLLINFO sc{sizeof(SCROLLINFO)};sc.fMask=SIF_ALL;GetScrollInfo(window_,SB_VERT,&sc);
            const int step=RuntimeUiTheme::Scale(36,dpi_);
            switch(LOWORD(wParam)) {
            case SB_LINEUP:scrollOffset_-=step;break;case SB_LINEDOWN:scrollOffset_+=step;break;
            case SB_PAGEUP:scrollOffset_-=sc.nPage;break;case SB_PAGEDOWN:scrollOffset_+=sc.nPage;break;
            case SB_THUMBTRACK:scrollOffset_=sc.nTrackPos;break;case SB_TOP:scrollOffset_=0;break;
            case SB_BOTTOM:scrollOffset_=scrollMaximum_;break;
            } Layout();return 0;
        }
    case WM_MOUSEWHEEL:
        if(scrollMaximum_) {scrollOffset_-=GET_WHEEL_DELTA_WPARAM(wParam)*RuntimeUiTheme::Scale(48,dpi_)/WHEEL_DELTA;Layout();return 0;}break;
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
            if (Lesson() && view_ == V::PracticeView::Expanded)
            {
                RECT bounds{}; GetClientRect(window_, &bounds);
                const int edge = RuntimeUiTheme::Scale(6, dpi_);
                const bool left = p.x < edge, right = p.x >= bounds.right - edge;
                const bool top = p.y < edge, bottom = p.y >= bounds.bottom - edge;
                if (top) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
                if (bottom) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
                if (left) return HTLEFT;
                if (right) return HTRIGHT;
            }
            if (p.y < RuntimeUiTheme::Scale(view_ == V::PracticeView::Compact ? 66 : 84, dpi_)) return HTCAPTION;
        }
        break;
    case WM_TIMER:
        if (wParam == MeterTimer && IsVisible())
        {
            Refresh();
            if (view_ != V::PracticeView::Setup && (session_.Phase() == PracticePhase::Speaking
                || session_.InputPhase() == PracticeInputPhase::Listening
                || session_.InputPhase() == PracticeInputPhase::Hearing))
                InvalidateRect(window_, nullptr, FALSE);
        }
        return 0;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORLISTBOX:
        {
            const bool notice = reinterpret_cast<HWND>(lParam) == controls_[Notice];
            COLORREF background = RuntimeUiTheme::Field;
            COLORREF foreground = notice ? RuntimeUiTheme::MutedText : RuntimeUiTheme::Text;
            const auto& results = session_.TranslationResults();
            for (std::size_t i = 0; i < 3; ++i)
                if (reinterpret_cast<HWND>(lParam) == controls_[Blank1 + i])
                {
                    if (i < results.size())
                    {
                        background = RuntimeUiTheme::SurfaceRaised;
                        foreground = results[i] ? RuntimeUiTheme::Success : RuntimeUiTheme::Danger;
                    }
                    else background = RuntimeUiTheme::Field;
                }
            SetTextColor(reinterpret_cast<HDC>(wParam), foreground);
            SetBkColor(reinterpret_cast<HDC>(wParam), background);
            SetDCBrushColor(reinterpret_cast<HDC>(wParam), background);
            return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
        }
    case WM_PAINT:
        {
            PAINTSTRUCT p{}; HDC dc = BeginPaint(window_, &p);
            RECT bounds{}; GetClientRect(window_, &bounds);
            Paint(dc, bounds);
            EndPaint(window_, &p);
        }
        return 0;
    case WM_PRINTCLIENT:
        {
            RECT bounds{}; GetClientRect(window_, &bounds);
            Paint(reinterpret_cast<HDC>(wParam), bounds);
        }
        return 0;
    case WM_DRAWITEM:
        {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            const int id = static_cast<int>(item.CtlID) - FirstId;
            if (id < 0 || id >= Count) break;
            const bool selected = (id == English && draftSettings_.language == PracticeLanguage::English)
                || (id == Russian && draftSettings_.language == PracticeLanguage::Russian)
                || (id == ConversationMode && !Lesson()) || (id == TranslationMode && Lesson() && !Reading())
                || (id == ReadingMode && Reading())
                || (id == VoiceMode && !Lesson() && !session_.Keyboard())
                || (id == Keyboard && ((Lesson() && !Reading()) || session_.Keyboard()));
            const auto role = id == End ? RuntimeUiTheme::ButtonRole::Danger
                : id == Start || id == Send || id == CheckAnswer ? RuntimeUiTheme::ButtonRole::Primary
                : id == English || id == Russian || id == ConversationMode || id == TranslationMode || id == ReadingMode
                    || id == VoiceMode || id == Keyboard ? RuntimeUiTheme::ButtonRole::Segment
                : id == Close || id == Expand || id == More || id == Settings || id == SaveReview || id == OpenReview
                    ? RuntimeUiTheme::ButtonRole::Quiet : RuntimeUiTheme::ButtonRole::Secondary;
            RuntimeUiTheme::DrawButton(item,role,selected);
        }
        return TRUE;
    case WM_COMMAND:
        {
            const int id = LOWORD(wParam) - FirstId;
            if (id < 0 || id >= Count) break;
            if(!layingOut_&&bodyControls_[id]&&GetFocus()==controls_[id]) {
                RECT child{},client{};GetWindowRect(controls_[id],&child);GetClientRect(window_,&client);
                MapWindowPoints(nullptr,window_,reinterpret_cast<POINT*>(&child),2);
                const int top=RuntimeUiTheme::Scale(76,dpi_),bottom=client.bottom-RuntimeUiTheme::Scale(74,dpi_);
                const int closedHeight=(id==Level||id==Topic)?RuntimeUiTheme::Scale(38,dpi_):child.bottom-child.top;
                const int correction=child.top<top?child.top-top:child.top+closedHeight>bottom?std::min(child.top-top,child.top+closedHeight-bottom):0;
                if(correction){scrollOffset_+=correction;Layout();}
            }
            if (id == Input && HIWORD(wParam) == EN_CHANGE && !updatingInput_)
            {
                if (Reading()) session_.SetReadingDraft(ReadInput());
                else session_.SetDraft(ReadInput());
                Refresh();
            }
            else if (id >= Blank1 && id <= Blank3 && HIWORD(wParam) == EN_CHANGE && !updatingInput_)
            {
                session_.SetTranslationDraft(static_cast<std::size_t>(id - Blank1), WindowText(controls_[id]));
                Refresh();
            }
            else if (id == Input && HIWORD(wParam) == EN_SETFOCUS) { session_.SetKeyboard(true); Refresh(); }
            else if (HIWORD(wParam) == BN_CLICKED) Action(static_cast<Control>(id));
        }
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
