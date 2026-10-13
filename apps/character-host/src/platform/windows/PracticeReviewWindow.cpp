#include "platform/windows/PracticeReviewWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/FloatingToolDialog.h"

#include <Windowsx.h>
#include <algorithm>
#include <cstdio>
#include <cwctype>
#include <stdexcept>
#include <utility>

namespace
{
namespace Id = PracticeReviewControl;
constexpr int Width = 980, Height = 860;
std::wstring Text(HWND control)
{
    const int size = GetWindowTextLengthW(control);
    std::wstring text(static_cast<std::size_t>(size) + 1, L'\0');
    if (GetWindowTextW(control, text.data(), size + 1) != size) throw std::runtime_error("Review text read failed");
    text.resize(static_cast<std::size_t>(size)); return text;
}
bool Nonblank(std::wstring_view text)
{ return std::any_of(text.begin(), text.end(), [](wchar_t c) { return !std::iswspace(c); }); }
bool HasAnswer(const PracticeReviewDraft& draft)
{ return Nonblank(draft.text) || std::any_of(draft.answers.begin(), draft.answers.end(), [](const auto& text) { return Nonblank(text); }); }
std::wstring Preview(std::wstring_view text, std::size_t size = 32)
{
    std::wstring result(text.substr(0, size));
    for (auto& c : result) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
    if (text.size() > size) result += L"…"; return result;
}
std::wstring Wide(std::string_view text) { return std::wstring(text.begin(), text.end()); }
std::string Ascii(std::wstring_view text)
{
    std::string result;
    for (const auto c : text) { if (c > 127) throw std::runtime_error("Review date must be ASCII"); result.push_back(static_cast<char>(c)); }
    return result;
}
int Interval(std::wstring_view text)
{
    if (text.empty() || text.size() > 4) throw std::runtime_error("Invalid review interval");
    int days = 0;
    for (auto c : text) { if (c < L'0' || c > L'9') throw std::runtime_error("Invalid review interval"); days = days * 10 + c - L'0'; }
    if (days < 1 || days > 3650) throw std::runtime_error("Invalid review interval"); return days;
}
void Composition(HWND control, bool discard = false) noexcept
{
    if (!control || GetFocus() != control) return;
    if (const HIMC context = ImmGetContext(control))
    { ImmNotifyIME(context, NI_COMPOSITIONSTR, discard ? CPS_CANCEL : CPS_COMPLETE, 0); ImmReleaseContext(control, context); }
}
const wchar_t* State(PracticeReviewStatus state)
{
    switch (state)
    { case PracticeReviewStatus::Active: return L"待复习"; case PracticeReviewStatus::Paused: return L"已暂停";
      case PracticeReviewStatus::Mastered: return L"用户标记已掌握"; case PracticeReviewStatus::Skipped: return L"用户选择不想练"; }
    return L"状态未知";
}
std::wstring SourceDescription(const PracticeReviewSource& source, bool includeOriginal = false)
{
    std::wstring text = source.language == PracticeLanguage::English ? L"英语" : L"俄语";
    text += source.kind == PracticeReviewSourceKind::Translation ? L" · 翻译填空" : source.kind == PracticeReviewSourceKind::Reading ? L" · 词句核对" : L" · 已完成对话";
    text += L" · 保存依据时间 " + Wide(source.capturedAtUtc);
    text += source.kind == PracticeReviewSourceKind::Conversation ? L"\r\n原模型回复仅是当时的文字依据，未验证为权威评分。" : L"\r\n原反馈为本地文字规则；参考答案与解释来自原练习。";
    if (source.inputKind == PracticeReviewInputKind::SpeechRecognition)
        text += L"\r\n原输入是语音转写，可能有识别误差；不评估发音。";
    else text += L"\r\n原输入为文字，不评估发音。";
    if (!includeOriginal) text += L"\r\n原作答、反馈和解释在查看参考后展示，先试着主动回忆。";
    else
    {
        if (!source.originalAnswers.empty())
            for (std::size_t i = 0; i < source.originalAnswers.size(); ++i)
                text += L"\r\n原第 " + std::to_wstring(i + 1) + L" 空作答：" + (source.originalAnswers[i].empty() ? std::wstring(L"未作答") : source.originalAnswers[i]);
        if (!source.originalText.empty()) text += L"\r\n原输入词句：" + source.originalText;
        if (!source.originalFeedback.empty()) text += L"\r\n原反馈：" + source.originalFeedback;
        if (source.translation && !source.translation->explanation.empty()) text += L"\r\n原练习解释（原模型文字依据）：" + source.translation->explanation;
        if (source.reading && !source.reading->explanation.empty()) text += L"\r\n原练习解释（原模型文字依据）：" + source.reading->explanation;
    }
    return text;
}
PracticeReviewDraft VisualDraft(const PracticeReviewItem& item)
{
    auto draft = item.draft;
    if (item.original.source.kind == PracticeReviewSourceKind::Translation && item.original.source.translation)
        draft.answers.resize(item.original.selection.kind == PracticeReviewSelectionKind::TranslationBlank
            ? 1 : item.original.source.translation->blanks.size());
    return draft;
}
}

PracticeReviewWindow::PracticeReviewWindow(PracticeReviewStore& store) noexcept : store_(store) {}
PracticeReviewWindow::~PracticeReviewWindow() { Destroy(); }

std::string PracticeReviewWindow::Today() const
{
    if (onLocalDate) return onLocalDate();
    SYSTEMTIME time{}; GetLocalTime(&time); char buffer[16]{};
    std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02u", time.wYear, time.wMonth, time.wDay); return buffer;
}
std::string PracticeReviewWindow::NowUtc() const
{
    if (onUtcNow) return onUtcNow();
    SYSTEMTIME time{}; GetSystemTime(&time); char buffer[32]{};
    std::snprintf(buffer, sizeof(buffer), "%04u-%02u-%02uT%02u:%02u:%02uZ", time.wYear, time.wMonth, time.wDay,
        time.wHour, time.wMinute, time.wSecond); return buffer;
}
void PracticeReviewWindow::EnsureWindow(HWND owner)
{
    if (window_) return;
    WNDCLASSW type{}; type.hInstance = GetModuleHandleW(nullptr); type.lpfnWndProc = Procedure;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW); type.lpszClassName = L"AIFriends.PracticeReview.F1";
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) throw std::runtime_error("Review window registration failed");
    if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, type.lpszClassName, L"文字复习 · 小棉",
        WS_POPUP | WS_CLIPCHILDREN | WS_VSCROLL, 0, 0, Width, Height, owner, nullptr, type.hInstance, this))
        throw std::runtime_error("Review window creation failed");
    try { CreateControls(); } catch (...) { Destroy(); throw; }
    FloatingToolStyle::Decorate(window_);
}
bool PracticeReviewWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost, PracticeLanguage language)
{
    if (IsBusy()) return false;
    if (window_ && language_ != language && !ProtectDraft()) return false;
    const bool created=window_==nullptr;EnsureWindow(owner);if(created)LoadPath({});
    if (language_ != language) { language_ = language; LoadItem({});LoadPath({});binding_.reset();boundAnswer_.reset();boundRating_.reset();selectedCapture_.reset(); RefreshCapture(); }
    RefreshItems();
    if (!original_ && !itemIds_.empty()) LoadItem(itemIds_.front());
    RefreshPaths();if(learningView_&&!originalPath_&&!pathIds_.empty())LoadPath(pathIds_.front());
    dpi_ = std::max(96U, dpi); FloatingToolStyle::Place(window_, anchor, work, dpi_, Width, Height, topmost); Layout();
    if(abilityView_)RefreshAbilityReference();
    RefreshActions();
    if (!store_.CanWrite()) SetStatus(L"复习存档不可写，显示上次接受的记录；输入保留，请核对后重新加载。" + store_.Error(), true);
    else SetStatus(L"文字复习不需要启动会话、模型或声音。先主动作答，再核对规则或参考依据；自评与规则结果分别保存。");
    ShowWindow(window_, SW_SHOW); shadow_.Update(window_, dpi_, false);
    if (!SetTimer(window_, Id::RefreshTimer, 1500, nullptr)) SetStatus(L"日期与列表自动刷新暂不可用，可点重新加载。", true);
    SetForegroundWindow(window_); SetFocus(GetDlgItem(window_, original_ ? Id::Answer : Id::Items)); return true;
}
bool PracticeReviewWindow::ShowCapture(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
    const std::vector<PracticeReviewSource>& sources)
{
    if (IsBusy() || sources.empty()) return false;
    const auto captured = sources;
    if (window_ && !ProtectDraft()) return false;
    EnsureWindow(owner);
    // A new capture request always removes the old row, kind and text range.
    captures_ = captured; selectedCapture_.reset(); captureKinds_.clear(); captureMode_ = true;
    if(language_!=captures_.front().language){language_=captures_.front().language;LoadPath({});}
    learningView_=false;abilityView_=false;binding_.reset();boundAnswer_.reset();boundRating_.reset();LoadItem({});RefreshCapture();RefreshItems();
    if (!Show(owner, anchor, work, dpi, topmost, language_)) return false;
    SetStatus(L"明确选择真实来源和复习范围，再点“保存来源”。保存包含原题或完成轮次的完整文字场景与反馈，不仅是所选片段；不会自动保存。" );
    SetFocus(GetDlgItem(window_, Id::CaptureSources)); return true;
}
void PracticeReviewWindow::CreateControls()
{
    bodyControlIds_.reserve(128);
    paperBrush_ = CreateSolidBrush(FloatingToolStyle::Paper); inputBrush_ = CreateSolidBrush(FloatingToolStyle::Surface);
    if (!paperBrush_ || !inputBrush_) throw std::runtime_error("Review brush unavailable");
    const auto add = [&](const wchar_t* type, const wchar_t* title, DWORD style, int id)
    {
        const HWND value = CreateWindowExW(0, type, title, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!value) throw std::runtime_error("Review control unavailable");
        if (std::wstring_view(type) == L"BUTTON") {
            SetWindowLongPtrW(value,GWL_STYLE,GetWindowLongPtrW(value,GWL_STYLE)|BS_NOTIFY);
            FloatingToolVisuals::StyleButton(value);
        }
        else if (std::wstring_view(type) == L"EDIT") RuntimeUiTheme::StyleEdit(value);
        else if (std::wstring_view(type) == L"COMBOBOX") RuntimeUiTheme::StyleComboBox(value);
        return value;
    };
    for (const auto [id, text] : {std::pair{Id::Close,L"关闭"}, {Id::ReturnPractice,L"返回练习"}, {Id::English,L"英语"}, {Id::Russian,L"俄语"},
        {Id::SaveSource,L"保存来源"}, {Id::SaveDraft,L"保存草稿"}, {Id::Check,L"核对文字"}, {Id::Reveal,L"查看参考"}, {Id::Finish,L"完成本次复习"},
        {Id::Pause,L"暂停此项"}, {Id::Resume,L"重新练习"}, {Id::Mastered,L"已掌握"}, {Id::Skip,L"不想练"},
        {Id::Delete,L"删除条目"}, {Id::Reload,L"重新加载"}, {Id::CancelDraft,L"放弃修改"},
        {Id::ReviewView,L"词句复习"}, {Id::LearningView,L"学习安排"}, {Id::AbilityView,L"能力参考"}, {Id::OpenAbilityItem,L"打开原题继续练习"}, {Id::NewPath,L"新建安排"},
        {Id::SavePath,L"保存安排"}, {Id::DiscardPath,L"放弃安排修改"}, {Id::DeletePath,L"删除安排"},
        {Id::NewStage,L"新建阶段"}, {Id::SaveStage,L"保存阶段与安排"}, {Id::RemoveStage,L"移除此阶段"},
        {Id::SkipStage,L"明确跳过阶段"}, {Id::StartStage,L"去练所选条目"}, {Id::PausePath,L"暂停安排"},
        {Id::ResumePath,L"恢复安排"}, {Id::StopPath,L"停止安排"}, {Id::BoundFinish,L"保存作答并记录本阶段"},
        {Id::ClearBinding,L"退出阶段练习"}, {Id::OpenProgressItem,L"打开所选原复习条目"}})
        add(L"BUTTON", text, WS_TABSTOP | BS_OWNERDRAW, id);
    for (int id : {Id::Filter, Id::SelectionKind, Id::Rating, Id::CollectionKind, Id::StatsScope, Id::AbilityDimension, Id::AbilityFilter}) add(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, id);
    for(const auto [id,text]:{std::pair{Id::GoalSection,L"目标"},{Id::StageSection,L"阶段"},{Id::HistorySection,L"真实历史"},
        {Id::AnswerSection,L"本次复习"},{Id::DetailSection,L"来源与安排"}})
        add(L"BUTTON",text,WS_TABSTOP|BS_OWNERDRAW|BS_NOTIFY,id);
    for (int id : {Id::Items, Id::CaptureSources, Id::Paths, Id::Stages, Id::ProgressRecords, Id::AbilityRecords}) add(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, id);
    add(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_MULTIPLESEL, Id::StageItems);
    for (int id : {Id::CaptureText, Id::Source, Id::Prompt, Id::Feedback, Id::PathStats, Id::ProgressDetails, Id::BoundState, Id::AbilitySummary, Id::AbilityDetails})
        add(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY, id);
    for (int id : {Id::Note, Id::Answer, Id::PathGoal, Id::StageSkipReason}) add(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN, id);
    for (int id : {Id::Title, Id::Interval, Id::Due, Id::Blank1, Id::Blank2, Id::Blank3, Id::PathMinutes, Id::StageLabel, Id::StageDate, Id::StatsFrom, Id::StatsTo})
        add(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, id);
    add(L"STATIC", L"", SS_LEFT, Id::Status);
    for (const auto [id, text] : {std::pair{9100,L"文字复习"}, {9101,L"持久复习列表"}, {9102,L"本次明确选择的练习来源"},
        {9103,L"标题"}, {9104,L"自己的备注"}, {9105,L"来源与原反馈类型"}, {9106,L"先主动回忆 / 作答"},
        {9107,L"你的答案"}, {9108,L"核对依据与本次反馈"}, {9109,L"安排：间隔天数 / 本地到期日 YYYY-MM-DD"}, {9110,L"你的自评（与规则正误分开）"}})
        add(L"STATIC", text, SS_LEFT, id);
    for (auto text : {L"到期",L"全部",L"已暂停",L"已掌握",L"不想练"}) SendMessageW(GetDlgItem(window_,Id::Filter),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
    for (auto text : {L"再练一次",L"仍不确定",L"已记住"}) SendMessageW(GetDlgItem(window_,Id::Rating),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
    SendMessageW(GetDlgItem(window_,Id::Filter),CB_SETCURSEL,0,0); SendMessageW(GetDlgItem(window_,Id::Rating),CB_SETCURSEL,static_cast<WPARAM>(-1),0);
    SendMessageW(GetDlgItem(window_,Id::Title),EM_SETLIMITTEXT,161,0); SendMessageW(GetDlgItem(window_,Id::Note),EM_SETLIMITTEXT,4097,0);
    SendMessageW(GetDlgItem(window_,Id::Answer),EM_SETLIMITTEXT,4097,0);
    for (int id : {Id::Blank1,Id::Blank2,Id::Blank3}) SendMessageW(GetDlgItem(window_,id),EM_SETLIMITTEXT,65,0);
    SendMessageW(GetDlgItem(window_,Id::Due),EM_SETLIMITTEXT,11,0); SendMessageW(GetDlgItem(window_,Id::Interval),EM_SETLIMITTEXT,5,0);
    for (const auto [id, text] : {std::pair{9120,L"学习安排（手写目标，实际作答留痕）"},
        {9121,L"目标场景"}, {9122,L"每次计划分钟（安排参考，不是已练时长）"}, {9123,L"阶段 / 原计划日期 / 实际进展"},
        {9124,L"阶段名称"}, {9125,L"计划本地日期 YYYY-MM-DD（逾期仍保留原日期）"},
        {9126,L"明确选择本阶段条目（可多选，不默认关联）"}, {9127,L"真实记录；正误、自评和辅助状态分开"},
        {9128,L"跳过理由（跳过时必须明确填写）"}, {9129,L"统计日期范围 YYYY-MM-DD 至 YYYY-MM-DD"}})
        add(L"STATIC", text, SS_LEFT, id);
    SendMessageW(GetDlgItem(window_,Id::PathGoal),EM_SETLIMITTEXT,241,0);
    SendMessageW(GetDlgItem(window_,Id::PathMinutes),EM_SETLIMITTEXT,4,0);
    SendMessageW(GetDlgItem(window_,Id::StageLabel),EM_SETLIMITTEXT,161,0);
    SendMessageW(GetDlgItem(window_,Id::StageDate),EM_SETLIMITTEXT,11,0);
    SendMessageW(GetDlgItem(window_,Id::StageSkipReason),EM_SETLIMITTEXT,1001,0);
    for (int id : {Id::StatsFrom, Id::StatsTo}) SendMessageW(GetDlgItem(window_,id),EM_SETLIMITTEXT,11,0);
    for (auto text : {L"未分类（用户选择）",L"错题",L"词句"}) SendMessageW(GetDlgItem(window_,Id::CollectionKind),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
    for (auto text : {L"当前安排的真实回执",L"本语言全部复习记录"}) SendMessageW(GetDlgItem(window_,Id::StatsScope),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
    add(L"STATIC",L"题目维度（用户标注，可更改；不代表能力评测）",SS_LEFT,Id::AbilityLabel);
    for(int i=0;i<=5;++i){const auto text=PracticeAbilityDimensionLabel(static_cast<PracticeAbilityDimension>(i));
        SendMessageW(GetDlgItem(window_,Id::AbilityDimension),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));
        if(i)SendMessageW(GetDlgItem(window_,Id::AbilityFilter),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));}
    SendMessageW(GetDlgItem(window_,Id::AbilityFilter),CB_SETCURSEL,0,0);
    SendMessageW(GetDlgItem(window_,Id::StatsScope),CB_SETCURSEL,0,0);
    SetWindowTextW(GetDlgItem(window_,Id::StatsFrom),Wide(AdvancePracticeReviewDate(Today(),-29)).c_str());
    SetWindowTextW(GetDlgItem(window_,Id::StatsTo),Wide(Today()).c_str());
}
void PracticeReviewWindow::Hide() noexcept
{
    if (!window_ || IsBusy()) return;
    for (int id : {Id::Title,Id::Note,Id::Answer,Id::Blank1,Id::Blank2,Id::Blank3,Id::Due,Id::Interval,Id::PathGoal,Id::PathMinutes,Id::StageLabel,Id::StageDate,Id::StageSkipReason}) Composition(GetDlgItem(window_,id));
    KillTimer(window_,Id::RefreshTimer); ShowWindow(window_,SW_HIDE); shadow_.Update(window_,dpi_,false);
}
void PracticeReviewWindow::Destroy() noexcept
{
    shadow_.Destroy(); if (window_) DestroyWindow(window_); window_=nullptr;
    if (font_) DeleteObject(font_); if (smallFont_) DeleteObject(smallFont_);
    if (headingFont_) DeleteObject(headingFont_);
    if (paperBrush_) DeleteObject(paperBrush_); if (inputBrush_) DeleteObject(inputBrush_);
    font_=smallFont_=headingFont_=nullptr; paperBrush_=inputBrush_=nullptr; original_.reset(); check_.reset(); checkedAnswer_.reset();
    itemIds_.clear(); captures_.clear(); captureIndices_.clear(); captureKinds_.clear(); selectedCapture_.reset();
    captureMode_=conflict_=false;
    originalPath_.reset();originalStage_.reset();binding_.reset();boundAnswer_.reset();boundRating_.reset();
    pathIds_.clear();stageIds_.clear();stageChoices_.clear();progressRecords_.clear();progressRecordText_.clear();
    learningView_=abilityView_=creatingPath_=creatingStage_=pathConflict_=false;abilityRecords_.clear();
}
void PracticeReviewWindow::DiscardForReset() noexcept
{ store_.DiscardPendingDraft(); original_.reset(); check_.reset(); checkedAnswer_.reset(); Hide(); Destroy(); }
bool PracticeReviewWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void PracticeReviewWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void PracticeReviewWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_,topmost?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    shadow_.Update(window_,dpi_,false);
}
void PracticeReviewWindow::Layout() noexcept
{
    if(!window_||!GetDlgItem(window_,Id::Title)||layingOut_)return;
    layingOut_=true;struct Guard{bool& value;~Guard(){value=false;}} guard{layingOut_};
    RuntimeUiTheme::SetLayoutDpi(window_,dpi_);
    const auto s=[this](int n){return RuntimeUiTheme::Scale(n,dpi_);};
    RECT client{};GetClientRect(window_,&client);
    const bool shortFrame=MulDiv(client.bottom,96,dpi_)<430;
    const int header=shortFrame?96:120,footer=shortFrame?112:104;
    frameHeader_=header;frameFooter_=footer;
    const bool narrow=MulDiv(client.right,96,dpi_)<780;
    const int mainY=narrow?(learningView_?282:captureMode_?858:318):0;
    const int mainHeight=learningView_?(learningSection_==0?480:learningSection_==1?806:940)
        :reviewDetails_?(binding_?950:850):(binding_?950:748);
    const int content=abilityView_?850:std::max(mainY+mainHeight,!learningView_&&captureMode_?858:learningView_?270:306);
    const int page=std::max(1,static_cast<int>(client.bottom)-s(header+footer));
    scrollMaximum_=std::max(0,s(content)-page);scrollOffset_=std::clamp(scrollOffset_,0,scrollMaximum_);
    SCROLLINFO sc{sizeof(SCROLLINFO)};sc.fMask=SIF_RANGE|SIF_PAGE|SIF_POS;
    sc.nMax=s(content)-1;sc.nPage=page;sc.nPos=scrollOffset_;SetScrollInfo(window_,SB_VERT,&sc,TRUE);
    GetClientRect(window_,&client);const int width=MulDiv(client.right,96,dpi_);
    const int sidebar=narrow?width-40:220,x=narrow?20:260,w=std::max(1,width-x-20);
    const int bodyBottom=std::max(s(header)+1,static_cast<int>(client.bottom)-s(footer));
    HFONT nextFont=FloatingToolStyle::Font(dpi_,14),detailFont=FloatingToolStyle::Font(dpi_,11),headingFont=FloatingToolStyle::Font(dpi_,20,FW_SEMIBOLD);
    if(nextFont&&detailFont&&headingFont){
        for(HWND c=GetWindow(window_,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){
            ShowWindow(c,SW_HIDE);SetWindowRgn(c,nullptr,FALSE);
            SendMessageW(c,WM_SETFONT,reinterpret_cast<WPARAM>(GetDlgCtrlID(c)==9100?headingFont:GetDlgCtrlID(c)==Id::Status?detailFont:nextFont),FALSE);
        }
        if(font_)DeleteObject(font_);if(smallFont_)DeleteObject(smallFont_);if(headingFont_)DeleteObject(headingFont_);
        font_=nextFont;smallFont_=detailFont;headingFont_=headingFont;
    }else{if(nextFont)DeleteObject(nextFont);if(detailFont)DeleteObject(detailFont);if(headingFont)DeleteObject(headingFont);
        for(HWND c=GetWindow(window_,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){ShowWindow(c,SW_HIDE);SetWindowRgn(c,nullptr,FALSE);}}
    bodyControlIds_.clear();
    const auto fixed=[&](int id,int px,int py,int pw,int ph){
        const auto child=GetDlgItem(window_,id);MoveWindow(child,s(px),py,s(std::max(1,pw)),s(ph),TRUE);ShowWindow(child,SW_SHOW);
    };
    const auto body=[&](int id,int px,int py,int pw,int ph){
        const auto child=GetDlgItem(window_,id);const int top=s(header+py)-scrollOffset_,cw=s(std::max(1,pw));
        MoveWindow(child,s(px),top,cw,s(ph),TRUE);bodyControlIds_.push_back(id);
        const bool combo=id==Id::Filter||id==Id::SelectionKind||id==Id::Rating||id==Id::CollectionKind||id==Id::StatsScope||id==Id::AbilityDimension||id==Id::AbilityFilter;
        const int closed=combo?s(38):s(ph),a=std::clamp(s(header)-top,0,closed);
        const int b=std::max(a,std::clamp(bodyBottom-top,0,closed));
        HRGN region=CreateRectRgn(0,a,cw,b);if(region&&!SetWindowRgn(child,region,FALSE))DeleteObject(region);
        ShowWindow(child,SW_SHOW);
    };
    const auto place=[&](int id,int px,int py,int pw,int ph){body(id,px,mainY+py,pw,ph);};
    for(HWND c=GetWindow(window_,GW_CHILD);c;c=GetWindow(c,GW_HWNDNEXT)){
        wchar_t type[16]{};GetClassNameW(c,type,16);
        if(std::wstring_view(type)==L"BUTTON")RuntimeUiTheme::SetButtonRole(c,RuntimeUiTheme::ButtonRole::Secondary);
    }
    for(int id:{Id::Close,Id::ReturnPractice,Id::Reload,Id::Reveal,Id::CancelDraft,Id::DiscardPath})
        RuntimeUiTheme::SetButtonRole(GetDlgItem(window_,id),RuntimeUiTheme::ButtonRole::Quiet);
    for(int id:{Id::Finish,Id::BoundFinish,Id::SaveSource,Id::SavePath,Id::SaveStage,Id::StartStage})
        RuntimeUiTheme::SetButtonRole(GetDlgItem(window_,id),RuntimeUiTheme::ButtonRole::Primary);
    for(int id:{Id::Delete,Id::RemoveStage,Id::StopPath})
        RuntimeUiTheme::SetButtonRole(GetDlgItem(window_,id),RuntimeUiTheme::ButtonRole::Danger);
    const auto segment=[&](int id,bool active){RuntimeUiTheme::SetButtonRole(GetDlgItem(window_,id),RuntimeUiTheme::ButtonRole::Segment,active);};
    segment(Id::English,language_==PracticeLanguage::English);segment(Id::Russian,language_==PracticeLanguage::Russian);
    segment(Id::ReviewView,!learningView_&&!abilityView_);segment(Id::LearningView,learningView_);segment(Id::AbilityView,abilityView_);
    SetWindowTextW(GetDlgItem(window_,9100),abilityView_?L"能力参考":learningView_?L"学习安排":L"词句复习");
    if(width<520){
        fixed(9100,20,s(16),width-202,34);
        fixed(Id::ReturnPractice,width-172,s(18),88,36);fixed(Id::Close,width-76,s(18),56,36);
    }else{
        fixed(9100,20,s(16),width-240,34);fixed(Id::ReturnPractice,width-210,s(18),112,36);fixed(Id::Close,width-90,s(18),70,36);
    }
    const int navWidth=(width-72)/5,navY=header-44;
    fixed(Id::English,20,s(navY),navWidth,34);fixed(Id::Russian,28+navWidth,s(navY),navWidth,34);
    fixed(Id::ReviewView,36+navWidth*2,s(navY),navWidth,34);fixed(Id::LearningView,44+navWidth*3,s(navY),navWidth,34);
    fixed(Id::AbilityView,52+navWidth*4,s(navY),navWidth,34);
    const int footerY=std::max(s(header),static_cast<int>(client.bottom)-s(footer));
    const int actionY=footerY+s(shortFrame?68:58),reloadWidth=width<520?64:100;
    const int secondX=28+reloadWidth,secondWidth=width<520?std::max(66,(width-64)/3):118;
    const int lastWidth=width<520?std::max(1,width-secondX-secondWidth-28):206,lastX=width-20-lastWidth;
    fixed(Id::Status,20,footerY+s(10),width-40,shortFrame?52:40);
    fixed(Id::Reload,20,actionY,reloadWidth,34);
    if(abilityView_){
        body(Id::AbilitySummary,20,12,width-40,210);body(Id::AbilityFilter,20,238,width-40,200);
        body(Id::AbilityRecords,20,292,width-40,176);body(Id::AbilityDetails,20,486,width-40,340);
        fixed(Id::OpenAbilityItem,lastX,actionY,lastWidth,34);
    }else if(learningView_){
        body(9120,20,12,sidebar,48);body(Id::Paths,20,72,sidebar,140);body(Id::NewPath,20,224,sidebar,36);
        const int tab=(w-16)/3;
        for(const auto [n,id]:{std::pair{0,Id::GoalSection},std::pair{1,Id::StageSection},std::pair{2,Id::HistorySection}}){
            place(id,x+n*(tab+8),8,n==2?w-2*(tab+8):tab,36);segment(id,learningSection_==n);
        }
        if(learningSection_==0){
            place(9121,x,68,w,24);place(Id::PathGoal,x,100,w,128);
            place(9122,x,248,w,44);place(Id::PathMinutes,x,300,108,38);
            const int bw=(w-16)/3;
            for(const auto [n,id]:{std::pair{0,Id::PausePath},std::pair{1,Id::ResumePath},std::pair{2,Id::StopPath}})
                place(id,x+n*(bw+8),366,n==2?w-2*(bw+8):bw,36);
            fixed(Id::DiscardPath,secondX,actionY,secondWidth,34);
            fixed(Id::SavePath,lastX,actionY,lastWidth,34);
        }else if(learningSection_==1){
            place(9123,x,68,w-116,24);place(Id::NewStage,x+w-108,62,108,36);
            place(Id::Stages,x,104,w,118);place(9124,x,242,w,22);place(Id::StageLabel,x,272,w,38);
            place(9125,x,326,w,22);place(Id::StageDate,x,356,w,38);
            place(9128,x,412,w,22);place(Id::StageSkipReason,x,442,w,62);
            place(9126,x,522,w,44);place(Id::StageItems,x,574,w,132);
            const int half=(w-8)/2;
            place(Id::SkipStage,x,724,half,36);place(Id::RemoveStage,x+half+8,724,half,36);
            fixed(Id::SaveStage,secondX,actionY,secondWidth,34);
            fixed(Id::StartStage,lastX,actionY,lastWidth,34);
        }else{
            place(9127,x,68,w,44);place(Id::StatsScope,x,120,w,180);
            place(9129,x,168,w,22);place(Id::StatsFrom,x,200,(w-8)/2,38);place(Id::StatsTo,x+(w+8)/2,200,(w-8)/2,38);
            place(Id::PathStats,x,258,w,142);place(Id::ProgressRecords,x,418,w,168);
            place(Id::ProgressDetails,x,604,w,246);
            fixed(Id::OpenProgressItem,width-20-std::min(204,width-reloadWidth-48),actionY,std::min(204,width-reloadWidth-48),34);
        }
    }else{
        body(9101,20,12,sidebar,22);body(Id::Filter,20,42,sidebar,180);body(Id::Items,20,90,sidebar,194);
        if(captureMode_){
            body(9102,20,310,sidebar,48);body(Id::CaptureSources,20,366,sidebar,120);
            body(Id::SelectionKind,20,500,sidebar,180);body(Id::CaptureText,20,548,sidebar,232);
            body(Id::SaveSource,20,796,sidebar,38);
        }
        place(Id::AnswerSection,x,8,(w-8)/2,36);place(Id::DetailSection,x+(w+8)/2,8,(w-8)/2,36);
        segment(Id::AnswerSection,!reviewDetails_);segment(Id::DetailSection,reviewDetails_);
        place(9103,x,66,w,22);place(Id::Title,x,96,std::max(1,w-160),38);place(Id::CollectionKind,x+w-152,96,152,180);
        if(reviewDetails_){
            place(9104,x,154,w,22);place(Id::Note,x,184,w,100);
            place(9105,x,306,w,44);place(Id::Source,x,358,w,176);
            place(9109,x,556,w,44);place(Id::Interval,x,610,94,38);place(Id::Due,x+106,610,w-106,38);
            const int bw=(w-24)/4;
            for(const auto [n,id]:{std::pair{0,Id::Pause},std::pair{1,Id::Resume},std::pair{2,Id::Mastered},std::pair{3,Id::Skip}})
                place(id,x+n*(bw+8),670,n==3?w-3*(bw+8):bw,34);
            place(Id::Delete,x,718,(w-8)/2,34);place(Id::CancelDraft,x+(w+8)/2,718,(w-8)/2,34);
            place(Id::AbilityLabel,x,770,w,24);place(Id::AbilityDimension,x,802,w,200);
        }else{
            place(9106,x,154,w,24);place(Id::Prompt,x,186,w,100);
            place(9107,x,306,w,24);
            const bool translation=original_&&original_->original.source.kind==PracticeReviewSourceKind::Translation;
            if(!translation)place(Id::Answer,x,338,w,72);
            else{const int blanks=static_cast<int>(baselineAnswer_.answers.size());
                for(int i=0;i<blanks&&i<3;++i)place(Id::Blank1+i,x+i*(w/std::max(1,blanks)),338,w/std::max(1,blanks)-8,38);}
            place(Id::Check,x,426,(w-8)/2,38);place(Id::Reveal,x+(w+8)/2,426,(w-8)/2,38);
            place(9108,x,484,w,24);place(Id::Feedback,x,516,w,116);
            place(9110,x,652,w,44);place(Id::Rating,x,704,w,180);
            if(binding_){
                RuntimeUiTheme::SetButtonRole(GetDlgItem(window_,Id::Finish),RuntimeUiTheme::ButtonRole::Secondary);
                place(Id::Finish,x,748,w,34);
            }
        }
        if(binding_){place(Id::BoundState,x,784,w,92);place(Id::ClearBinding,x,888,w,34);}
        fixed(Id::SaveDraft,secondX,actionY,secondWidth,34);
        if(binding_&&!reviewDetails_)fixed(Id::BoundFinish,lastX,actionY,lastWidth,34);
        else if(!reviewDetails_)fixed(Id::Finish,lastX,actionY,lastWidth,34);
    }
    FloatingToolVisuals::ShapeWindow(window_,dpi_,false);InvalidateRect(window_,nullptr,TRUE);
}
void PracticeReviewWindow::Paint(HDC dc) noexcept
{
    RECT bounds{};GetClientRect(window_,&bounds);
    const auto s=[this](int n){return RuntimeUiTheme::Scale(n,dpi_);};
    RuntimeUiTheme::DrawPageSurface(dc,bounds,dpi_);
    RECT header{0,0,bounds.right,s(frameHeader_)},footer{0,std::max(s(frameHeader_),static_cast<int>(bounds.bottom)-s(frameFooter_)),bounds.right,bounds.bottom};
    RuntimeUiTheme::DrawHeaderSurface(dc,header,dpi_);RuntimeUiTheme::DrawFooterSurface(dc,footer,dpi_);
    const int saved=SaveDC(dc);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,RuntimeUiTheme::MutedText);
    if(smallFont_)SelectObject(dc,smallFont_);
    RECT description{s(20),s(50),bounds.right-s(20),s(68)};
    const wchar_t* text=abilityView_?L"实际作答 · 本题规则 · 记忆自评；证据不足时保留空缺。":learningView_?L"先定目标与阶段，再用真实作答留下进度。":L"作答 → 核对反馈 → 明确自评；每次复习按自己的节奏。";
    if(frameHeader_>=120)DrawTextW(dc,text,-1,&description,DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    if(saved)RestoreDC(dc,saved);
}
void PracticeReviewWindow::RefreshItems()
{
    const bool previous=updating_;updating_=true;const HWND list=GetDlgItem(window_,Id::Items);
    SendMessageW(list,LB_RESETCONTENT,0,0);itemIds_.clear();int selection=-1;
    const auto filter=SendMessageW(GetDlgItem(window_,Id::Filter),CB_GETCURSEL,0,0);const auto today=Today();
    for(const auto& item:store_.Items())
    {
        if(item.original.source.language!=language_)continue;
        if(filter==0&&(item.status!=PracticeReviewStatus::Active||item.dueDate>today))continue;
        if(filter>=2&&static_cast<int>(item.status)!=filter-1)continue;
        auto label=std::wstring(State(item.status))+L" · "+Preview(item.title,24)+L" · "+Wide(item.dueDate);
        const auto row=SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));if(row<0)throw std::runtime_error("Review item list failed");
        if(original_&&original_->id==item.id)selection=static_cast<int>(row);itemIds_.push_back(item.id);
    }
    SendMessageW(list,LB_SETCURSEL,selection,0);updating_=previous;
}
void PracticeReviewWindow::RefreshCapture()
{
    const bool previous=updating_;updating_=true;captureIndices_.clear();captureKinds_.clear();selectedCapture_.reset();
    SendMessageW(GetDlgItem(window_,Id::CaptureSources),LB_RESETCONTENT,0,0);SendMessageW(GetDlgItem(window_,Id::SelectionKind),CB_RESETCONTENT,0,0);
    SetWindowTextW(GetDlgItem(window_,Id::CaptureText),L"");
    for(std::size_t i=0;i<captures_.size();++i)
    {
        const auto& source=captures_[i];if(source.language!=language_)continue;
        std::wstring label=source.kind==PracticeReviewSourceKind::Translation?L"填空 · ":source.kind==PracticeReviewSourceKind::Reading?L"词句 · ":L"对话 · ";
        label+=source.translation?Preview(source.translation->source):source.reading?Preview(source.reading->sentence):Preview(source.modelReply);
        if(SendMessageW(GetDlgItem(window_,Id::CaptureSources),LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0)throw std::runtime_error("Capture list failed");
        captureIndices_.push_back(i);
    }
    SendMessageW(GetDlgItem(window_,Id::CaptureSources),LB_SETCURSEL,static_cast<WPARAM>(-1),0);updating_=previous;RefreshActions();
}
void PracticeReviewWindow::SelectCapture()
{
    const auto row=SendMessageW(GetDlgItem(window_,Id::CaptureSources),LB_GETCURSEL,0,0);
    selectedCapture_.reset();captureKinds_.clear();SendMessageW(GetDlgItem(window_,Id::SelectionKind),CB_RESETCONTENT,0,0);
    SetWindowTextW(GetDlgItem(window_,Id::CaptureText),L"");
    if(row<0||static_cast<std::size_t>(row)>=captureIndices_.size())return;
    const auto index=captureIndices_[static_cast<std::size_t>(row)];if(index>=captures_.size())return;
    selectedCapture_=index;const auto& source=captures_[index];
    const auto kind=[&](const wchar_t* text,PracticeReviewSelection selection){SendMessageW(GetDlgItem(window_,Id::SelectionKind),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(text));captureKinds_.push_back(selection);};
    if(source.kind==PracticeReviewSourceKind::Conversation)
    {if(!source.originalText.empty())kind(L"高亮原用户词句",{PracticeReviewSelectionKind::UserText});if(!source.modelReply.empty())kind(L"高亮实际模型回复",{PracticeReviewSelectionKind::ModelReply});}
    else
    {
        kind(L"整个练习句子",{});
        if(source.translation)for(std::size_t i=0;i<source.translation->blanks.size();++i)
        {const auto title=L"第 "+std::to_wstring(i+1)+L" 空（词或短语）";kind(title.c_str(),{PracticeReviewSelectionKind::TranslationBlank,i});}
    }
    // The source row was explicit; the user must also choose its scope.
    SendMessageW(GetDlgItem(window_,Id::SelectionKind),CB_SETCURSEL,static_cast<WPARAM>(-1),0);RefreshActions();
}
void PracticeReviewWindow::ChangeCaptureKind()
{
    SetWindowTextW(GetDlgItem(window_,Id::CaptureText),L"");
    if(!selectedCapture_||*selectedCapture_>=captures_.size())return;
    const auto selected=SendMessageW(GetDlgItem(window_,Id::SelectionKind),CB_GETCURSEL,0,0);
    if(selected<0||static_cast<std::size_t>(selected)>=captureKinds_.size())return;
    const auto& source=captures_[*selectedCapture_];const auto selection=captureKinds_[static_cast<std::size_t>(selected)];
    const auto text=selection.kind==PracticeReviewSelectionKind::UserText?source.originalText:selection.kind==PracticeReviewSelectionKind::ModelReply?source.modelReply
        :source.translation?source.translation->source+L"\r\n"+source.translation->Question():source.reading?source.reading->sentence:L"";
    SetWindowTextW(GetDlgItem(window_,Id::CaptureText),text.c_str());SendMessageW(GetDlgItem(window_,Id::CaptureText),EM_SETSEL,0,0);RefreshActions();
}
std::optional<PracticeReviewCandidate> PracticeReviewWindow::CaptureCandidate() const
{
    if(!captureMode_||!selectedCapture_||*selectedCapture_>=captures_.size())return std::nullopt;
    const auto row=SendMessageW(GetDlgItem(window_,Id::CaptureSources),LB_GETCURSEL,0,0);
    if(row<0||static_cast<std::size_t>(row)>=captureIndices_.size()||captureIndices_[static_cast<std::size_t>(row)]!=*selectedCapture_)return std::nullopt;
    const auto kind=SendMessageW(GetDlgItem(window_,Id::SelectionKind),CB_GETCURSEL,0,0);
    if(kind<0||static_cast<std::size_t>(kind)>=captureKinds_.size())return std::nullopt;
    PracticeReviewCandidate result{captures_[*selectedCapture_],captureKinds_[static_cast<std::size_t>(kind)]};
    if(result.selection.kind==PracticeReviewSelectionKind::UserText||result.selection.kind==PracticeReviewSelectionKind::ModelReply)
    {
        DWORD begin=0,end=0;SendMessageW(GetDlgItem(window_,Id::CaptureText),EM_GETSEL,reinterpret_cast<WPARAM>(&begin),reinterpret_cast<LPARAM>(&end));
        const auto& expected=result.selection.kind==PracticeReviewSelectionKind::UserText?result.source.originalText:result.source.modelReply;
        if(Text(GetDlgItem(window_,Id::CaptureText))!=expected||end<=begin||end>expected.size())return std::nullopt;
        result.selection.offset=begin;result.selection.length=end-begin;
    }
    return IsValidPracticeReviewCandidate(result)?std::optional<PracticeReviewCandidate>(std::move(result)):std::nullopt;
}
PracticeReviewDraft PracticeReviewWindow::ReadAnswer() const
{
    PracticeReviewDraft answer;answer.hintShown=hintShown_;answer.revealed=revealed_;
    if(original_&&original_->original.source.kind==PracticeReviewSourceKind::Translation)
        for(std::size_t i=0;i<baselineAnswer_.answers.size();++i)answer.answers.push_back(Text(GetDlgItem(window_,Id::Blank1+static_cast<int>(i))));
    else answer.text=Text(GetDlgItem(window_,Id::Answer));return answer;
}
void PracticeReviewWindow::LoadItem(std::wstring_view id)
{
    const auto* found=id.empty()?nullptr:store_.Find(id);if(found&&found->original.source.language!=language_)throw std::runtime_error("Review language mismatch");
    original_=found?std::optional<PracticeReviewItem>(*found):std::nullopt;conflict_=false;check_.reset();checkedAnswer_.reset();
    baselineAnswer_=original_?VisualDraft(*original_):PracticeReviewDraft{};hintShown_=baselineAnswer_.hintShown;revealed_=baselineAnswer_.revealed;
    completed_=original_&&!original_->attempts.empty()&&!HasAnswer(baselineAnswer_);
    updating_=true;
    SetWindowTextW(GetDlgItem(window_,Id::Title),found?found->title.c_str():L"");SetWindowTextW(GetDlgItem(window_,Id::Note),found?found->note.c_str():L"");
    SetWindowTextW(GetDlgItem(window_,Id::Source),found?SourceDescription(found->original.source).c_str():L"选择已保存条目，或从真实练习明确选择来源后保存。没有录音或发音评分。");
    SetWindowTextW(GetDlgItem(window_,Id::Prompt),found?PracticeReviewPrompt(found->original).c_str():L"");
    SetWindowTextW(GetDlgItem(window_,Id::Answer),baselineAnswer_.text.c_str());
    for(int i=0;i<3;++i)SetWindowTextW(GetDlgItem(window_,Id::Blank1+i),static_cast<std::size_t>(i)<baselineAnswer_.answers.size()?baselineAnswer_.answers[static_cast<std::size_t>(i)].c_str():L"");
    SetWindowTextW(GetDlgItem(window_,Id::Due),found?Wide(found->dueDate).c_str():L"");SetWindowTextW(GetDlgItem(window_,Id::Interval),found?std::to_wstring(found->intervalDays).c_str():L"");
    SendMessageW(GetDlgItem(window_,Id::CollectionKind),CB_SETCURSEL,found?static_cast<WPARAM>(found->collectionKind):static_cast<WPARAM>(-1),0);
    SendMessageW(GetDlgItem(window_,Id::AbilityDimension),CB_SETCURSEL,found?static_cast<WPARAM>(found->abilityDimension):static_cast<WPARAM>(-1),0);
    SendMessageW(GetDlgItem(window_,Id::Rating),CB_SETCURSEL,static_cast<WPARAM>(-1),0);updating_=false;RestoreSelection();ShowFeedback();RefreshActions();Layout();
}
void PracticeReviewWindow::RestoreSelection() noexcept
{
    const auto it=original_?std::find(itemIds_.begin(),itemIds_.end(),original_->id):itemIds_.end();
    SendMessageW(GetDlgItem(window_,Id::Items),LB_SETCURSEL,it==itemIds_.end()?static_cast<WPARAM>(-1):static_cast<WPARAM>(it-itemIds_.begin()),0);
}
bool PracticeReviewWindow::ItemMatches() const noexcept
{const auto* current=original_?store_.Find(original_->id):nullptr;return current&&current->revision==original_->revision;}
bool PracticeReviewWindow::Dirty() const noexcept
{
    if(store_.IsDirty())return true;if(!original_||!window_)return false;
    try{return Text(GetDlgItem(window_,Id::Title))!=original_->title||Text(GetDlgItem(window_,Id::Note))!=original_->note
        ||Text(GetDlgItem(window_,Id::Due))!=Wide(original_->dueDate)||Text(GetDlgItem(window_,Id::Interval))!=std::to_wstring(original_->intervalDays)
        ||SendMessageW(GetDlgItem(window_,Id::CollectionKind),CB_GETCURSEL,0,0)!=static_cast<LRESULT>(original_->collectionKind)
        ||SendMessageW(GetDlgItem(window_,Id::AbilityDimension),CB_GETCURSEL,0,0)!=static_cast<LRESULT>(original_->abilityDimension)||ReadAnswer()!=baselineAnswer_;}
    catch(...){return true;}
}
bool PracticeReviewWindow::ProtectDraft() noexcept
{
    if(IsBusy())return false;
    for(int id:{Id::Title,Id::Note,Id::Answer,Id::Blank1,Id::Blank2,Id::Blank3,Id::Due,Id::Interval})Composition(GetDlgItem(window_,id));
    if(!Dirty())return ProtectPathDraft();prompting_=true;
    const int answer=FloatingToolDialog::Show(window_,L"文字复习还有未保存的编辑或答案草稿。\n是：保存草稿后继续。\n否：明确丢弃本次修改。\n取消：保留当前输入。",L"保留复习输入",MB_YESNOCANCEL|MB_ICONQUESTION|MB_DEFBUTTON3);
    prompting_=false;if(answer==IDYES)return SaveDraft()&&ProtectPathDraft();if(answer!=IDNO){RefreshActions();return false;}CancelDraft();return !Dirty()&&ProtectPathDraft();
}
bool PracticeReviewWindow::ConfirmExit() noexcept
{if(IsBusy())return false; if(window_&&(Dirty()||PathDirty())){ShowWindow(window_,SW_SHOW);ClampToWorkArea();SetForegroundWindow(window_);}return ProtectDraft();}
void PracticeReviewWindow::Refresh() noexcept
{
    if(!window_||!IsVisible()||IsBusy())return;
    try{RefreshItems();RefreshPaths();RefreshStages();RefreshBinding();if(learningView_)RefreshStatistics();if(abilityView_)RefreshAbilityReference();RefreshActions();}catch(...){SetStatus(L"复习列表暂时无法刷新，当前输入仍保留。",true);}
}
void PracticeReviewWindow::RefreshActions() noexcept
{
    if(!window_)return;
    try
    {
        if(original_&&!ItemMatches())conflict_=true;
        const bool idle=!IsBusy(), writable=idle&&store_.CanWrite()&&!conflict_, active=original_&&original_->status==PracticeReviewStatus::Active;
        for(int id:{Id::Title,Id::Note,Id::Interval,Id::Due,Id::Answer,Id::Blank1,Id::Blank2,Id::Blank3})EnableWindow(GetDlgItem(window_,id),original_.has_value()&&idle);
        EnableWindow(GetDlgItem(window_,Id::CollectionKind),original_.has_value()&&idle);
        EnableWindow(GetDlgItem(window_,Id::AbilityDimension),original_.has_value()&&idle);
        const auto candidate=CaptureCandidate();EnableWindow(GetDlgItem(window_,Id::SaveSource),writable&&candidate.has_value());
        EnableWindow(GetDlgItem(window_,Id::SaveDraft),idle&&original_.has_value()&&Dirty()&&(store_.CanWrite()||store_.IsDirty()));
        const auto answer=ReadAnswer();const bool hasAnswer=HasAnswer(answer);
        EnableWindow(GetDlgItem(window_,Id::Check),writable&&active&&hasAnswer&&!completed_);
        EnableWindow(GetDlgItem(window_,Id::Reveal),original_.has_value()&&idle);
        const auto rating=SendMessageW(GetDlgItem(window_,Id::Rating),CB_GETCURSEL,0,0);
        EnableWindow(GetDlgItem(window_,Id::Rating),writable&&active);
        SetWindowTextW(GetDlgItem(window_,Id::Finish),hasAnswer?L"完成本次复习":L"仅自评并安排下次");
        EnableWindow(GetDlgItem(window_,Id::Finish),writable&&active&&!completed_&&rating>=0&&rating<=2
            &&(!hasAnswer||(check_&&checkedAnswer_&&answer==*checkedAnswer_)));
        EnableWindow(GetDlgItem(window_,Id::Pause),writable&&active);EnableWindow(GetDlgItem(window_,Id::Resume),writable&&original_.has_value());
        SetWindowTextW(GetDlgItem(window_,Id::Resume),active?L"再次复习":L"重新练习");
        for(int id:{Id::Mastered,Id::Skip,Id::Delete})EnableWindow(GetDlgItem(window_,id),writable&&original_.has_value());
        EnableWindow(GetDlgItem(window_,Id::Reload),idle);EnableWindow(GetDlgItem(window_,Id::CancelDraft),idle&&Dirty());
        for(int id:{Id::Items,Id::English,Id::Russian,Id::Filter,Id::CaptureSources,Id::SelectionKind,Id::ReturnPractice,Id::Close})EnableWindow(GetDlgItem(window_,id),idle);
        for(int id:{Id::ReviewView,Id::LearningView,Id::Paths,Id::Stages,Id::StatsScope,Id::StatsFrom,Id::StatsTo})EnableWindow(GetDlgItem(window_,id),idle);
        bool bound=writable&&active&&!completed_&&!learningView_&&!PathDirty()&&binding_&&original_&&original_->id==binding_->itemId&&rating>=0&&rating<=2
            &&IsCompletePracticeLearningAnswer(original_->original,answer)&&check_&&checkedAnswer_&&answer==*checkedAnswer_;
        if(bound){const auto* path=store_.FindPath(binding_->expectedPath.id);bound=path&&*path==binding_->expectedPath&&path->status==PracticeLearningPathStatus::Active;}
        EnableWindow(GetDlgItem(window_,Id::BoundFinish),bound);EnableWindow(GetDlgItem(window_,Id::ClearBinding),idle&&binding_.has_value());RefreshPathActions();
        if(conflict_)SetStatus(L"条目版本已变化，当前输入仍保留；请明确放弃或保存到别处后重新加载。",true);
    }catch(...){SetStatus(L"复习输入无法核实，未执行保存。",true);}
}
bool PracticeReviewWindow::SaveDraft() noexcept
{
    if(IsBusy()||!original_||conflict_)return false;
    if(!store_.CanWrite()&&!store_.IsDirty())
    {SetStatus(L"复习存档当前不可写，未执行保存；输入仍保留。"+store_.Error(),true);RefreshActions();return false;}
    for(int id:{Id::Title,Id::Note,Id::Answer,Id::Blank1,Id::Blank2,Id::Blank3,Id::Due,Id::Interval})Composition(GetDlgItem(window_,id));
    saving_=true;bool durable=false;
    try
    {
        auto candidate=*original_;const auto answer=ReadAnswer();candidate.title=Text(GetDlgItem(window_,Id::Title));candidate.note=Text(GetDlgItem(window_,Id::Note));
        candidate.dueDate=Ascii(Text(GetDlgItem(window_,Id::Due)));candidate.intervalDays=Interval(Text(GetDlgItem(window_,Id::Interval)));
        const auto classification=SendMessageW(GetDlgItem(window_,Id::CollectionKind),CB_GETCURSEL,0,0);
        if(classification<0||classification>2)throw std::runtime_error("Invalid user classification");candidate.collectionKind=static_cast<PracticeReviewCollectionKind>(classification);
        const auto dimension=SendMessageW(GetDlgItem(window_,Id::AbilityDimension),CB_GETCURSEL,0,0);
        if(dimension<0||dimension>5)throw std::runtime_error("Invalid question dimension");candidate.abilityDimension=static_cast<PracticeAbilityDimension>(dimension);
        int day=0;if(!Nonblank(candidate.title)||candidate.title.size()>160||candidate.note.size()>4096||!TryParsePracticeReviewDate(candidate.dueDate,day))throw std::runtime_error("Invalid review metadata");
        const std::wstring id=candidate.id;
        if(store_.IsDirty())
        {
            if(!store_.PendingDraft()||store_.PendingDraft()->itemId!=id||!store_.SaveDraft(id,original_->revision,answer))
            {saving_=false;SetStatus(L"答案草稿仍未保存，当前输入与待保存副本保留。"+store_.Error(),true);RefreshActions();return false;}
            const auto* accepted=store_.Find(id);if(!accepted)throw std::runtime_error("Saved draft disappeared");
            original_=*accepted;baselineAnswer_=VisualDraft(*accepted);candidate.revision=accepted->revision;candidate.draft=accepted->draft;durable=true;
        }
        const bool metadata=candidate.title!=original_->title||candidate.note!=original_->note||candidate.dueDate!=original_->dueDate||candidate.intervalDays!=original_->intervalDays||candidate.collectionKind!=original_->collectionKind||candidate.abilityDimension!=original_->abilityDimension;
        if(metadata)
        {
            if(!store_.Commit(candidate,*original_)){saving_=false;SetStatus(L"编辑未保存，输入保留。"+store_.Error(),true);RefreshActions();return false;}
            original_=*store_.Find(id);baselineAnswer_=VisualDraft(*original_);durable=true;
        }
        if(answer!=baselineAnswer_)
        {
            if(!store_.SaveDraft(id,original_->revision,answer)){saving_=false;SetStatus(durable?L"条目编辑已保存，答案草稿仍待保存；输入保留。"+store_.Error():L"答案草稿未保存；当前输入和待保存副本保留。"+store_.Error(),true);RefreshActions();return false;}
            durable=true;original_=*store_.Find(id);baselineAnswer_=VisualDraft(*original_);
        }
        saving_=false;RefreshItems();RefreshActions();SetStatus(L"草稿与编辑已保存，可关闭后继续；没有新增复习次数或改成已掌握。");return true;
    }
    catch(...){saving_=false;SetStatus(durable?L"部分内容已保存，界面或后续保存未完成；剩余输入仍保留，请核对后重试。":L"草稿未保存：标题、日期、间隔或答案不合法；当前输入仍保留。",true);RefreshActions();return false;}
}
void PracticeReviewWindow::SaveSource() noexcept
{
    if(IsBusy()||!store_.CanWrite())return;
    try
    {
        auto candidate=CaptureCandidate();if(!candidate)return;
        const auto identity=candidate->source.sourceId,attempt=candidate->source.attemptId;const auto selection=candidate->selection;
        if(!ProtectDraft())return;
        const auto current=CaptureCandidate();if(!current||current->source.sourceId!=identity||current->source.attemptId!=attempt||current->selection!=selection)
        {SetStatus(L"保存前来源选择已变化，请明确重新选择；没有保存另一行来源。",true);return;}
        saving_=true;const auto result=store_.Add(*candidate,Today(),NowUtc());saving_=false;
        if(result.outcome==PracticeReviewAddOutcome::Failed){SetStatus(L"来源未保存，选择保留。"+store_.Error(),true);RefreshActions();return;}
        binding_.reset();boundAnswer_.reset();boundRating_.reset();RefreshItems();LoadItem(result.id);Layout();SetStatus(result.outcome==PracticeReviewAddOutcome::Existing
            ?L"此来源和选择已在复习中；已打开原条目，原作答、安排与复习次数没有重置。":L"所选真实来源已持久保存。请先回忆作答，再核对并明确自评。");
    }catch(...){saving_=false;SetStatus(L"来源保存或显示未完整完成；请核对列表，原选择仍保留，不会自动重做。",true);RefreshActions();}
}
void PracticeReviewWindow::CheckAnswer() noexcept
{
    if(IsBusy()||!original_||!ItemMatches()||original_->status!=PracticeReviewStatus::Active)return;
    try
    {
        for(int id:{Id::Answer,Id::Blank1,Id::Blank2,Id::Blank3}){const HWND control=GetDlgItem(window_,id);if(GetFocus()==control&&FloatingToolStyle::ImeActive(control))return;}
        const auto answer=ReadAnswer();if(!HasAnswer(answer)||completed_){SetStatus(L"请先输入答案，或明确选择自己的自评；未作答不会产生规则评分。");return;}
        check_=CheckPracticeReviewAnswer(original_->original,answer);checkedAnswer_=check_?std::optional<PracticeReviewDraft>(answer):std::nullopt;
        if(!check_){ShowFeedback();RefreshActions();SetStatus(L"当前答案不能按已存来源核对，请检查输入；没有产生规则评分。",true);return;}
        ShowFeedback();RefreshActions();SetStatus(L"已核对当前文字；规则结果和你的自评是两件事。点“完成本次复习”才保存本次记录并安排下次。");
    }catch(...){check_.reset();checkedAnswer_.reset();SetStatus(L"当前答案无法核对，输入仍保留。",true);RefreshActions();}
}
void PracticeReviewWindow::Reveal() noexcept
{
    if(IsBusy()||!original_)return;revealed_=true;ShowFeedback();RefreshActions();
    SetStatus(L"参考答案已显示；查看参考不会自动记为答对或掌握。可明确保存草稿，或作答后选择自己的自评。");
}
void PracticeReviewWindow::ShowFeedback() noexcept
{
    try
    {
        std::wstring text;
        if(original_)
        {
            if(check_&&checkedAnswer_)
            {
                text=check_->kind==PracticeReviewFeedbackKind::LocalRule?L"本地文字规则核对\r\n":L"没有自动评分，请参考原文字依据并自评\r\n";
                if(ReadAnswer()!=*checkedAnswer_)text+=L"当前输入或辅助状态已变化，下方是上次核对；请重新核对。\r\n";
                text+=check_->feedback;
            }
            else text=completed_?L"本次复习已记录。开始新的作答或点“再次复习”后才可记录下一次；快捷连点不会重复增加次数。"
                :HasAnswer(ReadAnswer())?L"先主动作答，再核对当前文字。对话摘录由你自评，不评估发音。"
                :L"尚未作答。可先回忆输入，也可明确选择自评后保存“未作答，仅自评”；不产生规则正误或评分。";
            if(revealed_)text+=L"\r\n\r\n参考依据：\r\n"+PracticeReviewReference(original_->original)+L"\r\n已查看参考，不代表独立记住。";
            text+=L"\r\n已保存复习次数 "+std::to_wstring(original_->attempts.size())+L" · "+State(original_->status);
            if(!original_->attempts.empty())text+=L"\r\n上次自评："+std::wstring(original_->attempts.back().rating==PracticeReviewRating::Again?L"再练一次":original_->attempts.back().rating==PracticeReviewRating::Uncertain?L"仍不确定":L"已记住");
            if (completed_ && !original_->attempts.empty())
            {
                const auto& attempt = original_->attempts.back();
                text += L"\r\n上次保存的实际作答：" + (HasAnswer(attempt.answer) ? attempt.answer.text : std::wstring(L"未作答，仅自评"));
                for (const auto& value : attempt.answer.answers) text += L"\r\n" + (value.empty() ? std::wstring(L"未填") : value);
                text += L"\r\n上次核对依据：" + attempt.check.feedback;
            }
            SetWindowTextW(GetDlgItem(window_, Id::Source), SourceDescription(original_->original.source, revealed_ || completed_).c_str());
        }
        SetWindowTextW(GetDlgItem(window_,Id::Feedback),text.c_str());
    }catch(...){SetStatus(L"核对反馈暂不可显示，输入仍保留。",true);}
}
void PracticeReviewWindow::Finish() noexcept
{
    if(IsBusy()||!original_||!ItemMatches()||original_->status!=PracticeReviewStatus::Active||completed_)return;
    try
    {
        const auto selected=SendMessageW(GetDlgItem(window_,Id::Rating),CB_GETCURSEL,0,0);
        const auto answer=ReadAnswer();if(selected<0||selected>2||(HasAnswer(answer)&&(!check_||!checkedAnswer_||answer!=*checkedAnswer_)))return;
        const auto id=original_->id;const auto rating=static_cast<PracticeReviewRating>(selected);
        if(!SaveDraft())return;
        if(!original_||original_->id!=id||ReadAnswer()!=answer||SendMessageW(GetDlgItem(window_,Id::Rating),CB_GETCURSEL,0,0)!=selected)return;
        saving_=true;const bool ok=store_.CompleteReview(id,original_->revision,answer,rating,Today(),NowUtc());saving_=false;
        if(!ok){SetStatus(L"本次复习未保存，作答草稿与自评仍保留。"+store_.Error(),true);RefreshActions();return;}
        completed_=true;RefreshItems();LoadItem(id);completed_=true;RefreshActions();
        SetStatus(HasAnswer(answer)?L"本次真实作答、核对依据和你的自评已分别保存；下次到期已更新。再次复习前不会重复计次。"
            :L"已保存“未作答，仅用户自评”，没有规则评分；下次到期已更新。本次记录不会因连点而重复。");
    }catch(...){saving_=false;SetStatus(L"本次复习保存或界面刷新未完整完成，请核对已保存次数；输入不会被自动重做。",true);RefreshActions();}
}
void PracticeReviewWindow::ChangeStatus(PracticeReviewStatus status) noexcept
{
    if(IsBusy()||!original_||!ProtectDraft())return;
    try{auto candidate=*original_;candidate.status=status;if(status==PracticeReviewStatus::Active)candidate.dueDate=Today();
        saving_=true;const bool ok=store_.Commit(candidate,*original_);saving_=false;if(!ok){SetStatus(store_.Error(),true);RefreshActions();return;}
        RefreshItems();LoadItem(candidate.id);if(status==PracticeReviewStatus::Active){completed_=false;ShowFeedback();RefreshActions();}
        SetStatus(std::wstring(State(status))+L"；这是你的明确选择，原依据与已保存复习记录保持原样。");}
    catch(...){saving_=false;SetStatus(L"条目状态变更未完成，输入仍保留。",true);RefreshActions();}
}
void PracticeReviewWindow::Delete() noexcept
{
    if(IsBusy()||!original_||!ProtectDraft())return;
    try
    {
        const auto expected=*original_;prompting_=true;
        const int choice=FloatingToolDialog::Show(window_,L"删除这条持久复习及其中保存的来源副本、草稿和复习记录吗？\n原练习会话不会被修改。",L"删除复习条目",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2);prompting_=false;
        if(choice!=IDYES)return;if(!original_||original_->id!=expected.id||original_->revision!=expected.revision||Dirty()||!ItemMatches())return;
        saving_=true;const bool ok=store_.Remove(expected.id,expected);saving_=false;if(!ok){SetStatus(store_.Error(),true);RefreshActions();return;}
        LoadItem({});RefreshItems();SetStatus(L"复习条目已删除；原练习未改动，不会从历史选择自动恢复。");
    }catch(...){prompting_=saving_=false;SetStatus(L"删除未完整完成，请核对列表。",true);RefreshActions();}
}
void PracticeReviewWindow::Reload() noexcept
{
    if(IsBusy()||!ProtectDraft())return;
    try{const auto id=original_?original_->id:L"",path=originalPath_?originalPath_->id:L"",stage=originalStage_?originalStage_->id:L"";if(!store_.Reload()){SetStatus(L"重新加载失败，输入与上次接受的内容保留。"+store_.Error(),true);RefreshActions();return;}
        binding_.reset();boundAnswer_.reset();boundRating_.reset();RefreshItems();LoadItem(id);LoadPath(path,stage);if(abilityView_)RefreshAbilityReference();Layout();SetStatus(L"已重新加载复习与安排，没有自动绑定、作答或推进。");}
    catch(...){SetStatus(L"重新加载未完整完成，输入仍保留。",true);}
}
void PracticeReviewWindow::CancelDraft() noexcept
{
    if(IsBusy())return;store_.DiscardPendingDraft();
    try{const auto id=original_?original_->id:L"";LoadItem(id);SetStatus(L"已明确放弃未保存修改，恢复本地已接受的草稿与安排。");}
    catch(...){SetStatus(L"恢复草稿未完成，输入仍保留。",true);}
}
void PracticeReviewWindow::SwitchLanguage(PracticeLanguage language) noexcept
{
    if(IsBusy()||language_==language||!ProtectDraft())return;
    try{language_=language;binding_.reset();boundAnswer_.reset();boundRating_.reset();LoadItem({});LoadPath({});RefreshCapture();RefreshItems();RefreshPaths();if(!itemIds_.empty())LoadItem(itemIds_.front());if(learningView_&&!pathIds_.empty())LoadPath(pathIds_.front());if(abilityView_){abilityRecords_.clear();RefreshAbilityReference();}Layout();SetStatus(L"已切换独立语言复习与安排，原会话仍暂停，不启动任何请求。");}
    catch(...){SetStatus(L"语言复习列表未完整切换。",true);}
}
void PracticeReviewWindow::SetStatus(std::wstring_view text,bool error) noexcept
{statusError_=error;try{const std::wstring own(text);SetWindowTextW(GetDlgItem(window_,Id::Status),own.c_str());}catch(...){} }
std::vector<PracticeLearningItemReference> PracticeReviewWindow::SelectedStageItems() const
{
    std::vector<PracticeLearningItemReference> result;const HWND list=GetDlgItem(window_,Id::StageItems);
    if(SendMessageW(list,LB_GETCOUNT,0,0)!=static_cast<LRESULT>(stageChoices_.size()))throw std::runtime_error("Stage choices changed");
    for(std::size_t i=0;i<stageChoices_.size();++i){const auto selected=SendMessageW(list,LB_GETSEL,i,0);if(selected==LB_ERR)throw std::runtime_error("Stage selection unavailable");if(selected>0)result.push_back(stageChoices_[i]);}
    return result;
}
bool PracticeReviewWindow::StageDirty() const noexcept
{
    if(creatingStage_)return true;if(!originalStage_)return false;
    try{const auto refs=SelectedStageItems();const bool same=refs.size()==originalStage_->items.size()&&std::all_of(refs.begin(),refs.end(),[&](const auto& ref){return std::find(originalStage_->items.begin(),originalStage_->items.end(),ref)!=originalStage_->items.end();});
        return !same||Text(GetDlgItem(window_,Id::StageLabel))!=originalStage_->title||Text(GetDlgItem(window_,Id::StageDate))!=Wide(originalStage_->localDate)||Text(GetDlgItem(window_,Id::StageSkipReason))!=originalStage_->skipReason;}
    catch(...){return true;}
}
bool PracticeReviewWindow::PathDirty() const noexcept
{
    if(creatingPath_||StageDirty())return true;if(!originalPath_)return false;
    try{return Text(GetDlgItem(window_,Id::PathGoal))!=originalPath_->goalScenario||Text(GetDlgItem(window_,Id::PathMinutes))!=std::to_wstring(originalPath_->minutesPerSession);}catch(...){return true;}
}
void PracticeReviewWindow::RefreshPaths()
{
    const HWND list=GetDlgItem(window_,Id::Paths);SendMessageW(list,LB_RESETCONTENT,0,0);pathIds_.clear();int selected=-1;
    for(const auto& path:store_.Paths()){if(path.language!=language_)continue;const auto state=path.status==PracticeLearningPathStatus::Active?L"进行中":path.status==PracticeLearningPathStatus::Paused?L"已暂停":L"已停止";
        const auto label=std::wstring(state)+L" · "+Preview(path.goalScenario,28);const auto row=SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));if(row<0)throw std::runtime_error("Path list failed");
        if(originalPath_&&originalPath_->id==path.id)selected=static_cast<int>(row);pathIds_.push_back(path.id);}
    SendMessageW(list,LB_SETCURSEL,static_cast<WPARAM>(selected),0);
}
void PracticeReviewWindow::RefreshStages()
{
    const HWND list=GetDlgItem(window_,Id::Stages);SendMessageW(list,LB_RESETCONTENT,0,0);stageIds_.clear();int selected=-1;
    if(originalPath_)for(const auto& stage:originalPath_->stages){const auto progress=GetPracticeLearningStageProgress(*originalPath_,stage,store_.Items());
        const auto state=progress.skipped?L"用户跳过":progress.IsComplete()?L"已做":stage.localDate<Today()?L"逾期待补练":L"待做";
        const auto label=std::wstring(state)+L" · "+Wide(stage.localDate)+L" · "+Preview(stage.title,24)+L" · "+std::to_wstring(progress.answered)+L"/"+std::to_wstring(progress.required)+(progress.evidenceMissing?L" · 依据不可用":L"");
        const auto row=SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));if(row<0)throw std::runtime_error("Stage list failed");
        if(originalStage_&&originalStage_->id==stage.id)selected=static_cast<int>(row);stageIds_.push_back(stage.id);}
    SendMessageW(list,LB_SETCURSEL,static_cast<WPARAM>(selected),0);
}
void PracticeReviewWindow::RefreshStageChoices()
{
    const HWND list=GetDlgItem(window_,Id::StageItems);SendMessageW(list,LB_RESETCONTENT,0,0);stageChoices_.clear();
    for(const auto& item:store_.Items()){if(item.original.source.language!=language_)continue;const auto ref=MakePracticeLearningItemReference(item);if(!ref)continue;
        const auto label=std::wstring(State(item.status))+L" · "+Preview(item.title,36);const auto row=SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()));if(row<0)throw std::runtime_error("Stage item list failed");stageChoices_.push_back(*ref);
        if(originalStage_&&std::find(originalStage_->items.begin(),originalStage_->items.end(),*ref)!=originalStage_->items.end())SendMessageW(list,LB_SETSEL,TRUE,row);}
    if(originalStage_)for(const auto& ref:originalStage_->items){if(std::find(stageChoices_.begin(),stageChoices_.end(),ref)!=stageChoices_.end())continue;
        const auto row=SendMessageW(list,LB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"关联条目已移除或来源身份变化（仅历史标识）"));if(row<0)throw std::runtime_error("Missing stage item failed");stageChoices_.push_back(ref);SendMessageW(list,LB_SETSEL,TRUE,row);}
}
void PracticeReviewWindow::LoadStage(std::wstring_view id)
{
    originalStage_.reset();creatingStage_=false;newStageId_.clear();if(originalPath_)for(const auto& stage:originalPath_->stages)if(stage.id==id){originalStage_=stage;break;}
    updating_=true;SetWindowTextW(GetDlgItem(window_,Id::StageLabel),originalStage_?originalStage_->title.c_str():L"");SetWindowTextW(GetDlgItem(window_,Id::StageDate),originalStage_?Wide(originalStage_->localDate).c_str():L"");
    SetWindowTextW(GetDlgItem(window_,Id::StageSkipReason),originalStage_?originalStage_->skipReason.c_str():L"");RefreshStageChoices();RefreshStages();updating_=false;RefreshPathActions();
}
void PracticeReviewWindow::LoadPath(std::wstring_view id,std::wstring_view stageId)
{
    const auto* path=id.empty()?nullptr:store_.FindPath(id);if(path&&path->language!=language_)throw std::runtime_error("Path language mismatch");
    originalPath_=path?std::optional<PracticeLearningPath>(*path):std::nullopt;creatingPath_=false;pathConflict_=false;
    updating_=true;SetWindowTextW(GetDlgItem(window_,Id::PathGoal),path?path->goalScenario.c_str():L"");SetWindowTextW(GetDlgItem(window_,Id::PathMinutes),path?std::to_wstring(path->minutesPerSession).c_str():L"15");updating_=false;
    std::wstring selected(stageId);if(selected.empty()&&path&&!path->stages.empty())selected=path->stages.front().id;LoadStage(selected);RefreshPaths();RefreshStatistics();RefreshPathActions();
}
bool PracticeReviewWindow::ProtectPathDraft() noexcept
{
    if(IsBusy())return false;for(int id:{Id::PathGoal,Id::PathMinutes,Id::StageLabel,Id::StageDate,Id::StageSkipReason})Composition(GetDlgItem(window_,id));if(!PathDirty())return true;
    prompting_=true;const int answer=FloatingToolDialog::Show(window_,L"学习安排或阶段还有未保存修改。\n是：保存目标、分钟与当前阶段修改。\n否：明确丢弃这些修改。\n取消：保留输入。",L"保留学习安排",MB_YESNOCANCEL|MB_ICONQUESTION|MB_DEFBUTTON3);prompting_=false;
    if(answer==IDYES)return SavePath();if(answer!=IDNO){RefreshPathActions();return false;}DiscardPath();return !PathDirty();
}
bool PracticeReviewWindow::SavePath(bool requireStage) noexcept
{
    if(IsBusy()||!store_.CanWrite()||pathConflict_||(!originalPath_&&!creatingPath_)||(originalPath_&&originalPath_->status==PracticeLearningPathStatus::Stopped))return false;
    for(int id:{Id::PathGoal,Id::PathMinutes,Id::StageLabel,Id::StageDate,Id::StageSkipReason})Composition(GetDlgItem(window_,id));bool durable=false;saving_=true;
    try{auto candidate=originalPath_.value_or(PracticeLearningPath{});candidate.language=language_;candidate.goalScenario=Text(GetDlgItem(window_,Id::PathGoal));candidate.minutesPerSession=Interval(Text(GetDlgItem(window_,Id::PathMinutes)));
        if(!Nonblank(candidate.goalScenario)||candidate.goalScenario.size()>240||candidate.minutesPerSession>180)throw std::runtime_error("Invalid path metadata");
        std::wstring stageId=originalStage_?originalStage_->id:newStageId_;
        if(requireStage||StageDirty()){if(stageId.empty())throw std::runtime_error("Create or choose stage");auto stage=originalStage_.value_or(PracticeLearningStage{});stage.id=stageId;stage.title=Text(GetDlgItem(window_,Id::StageLabel));stage.localDate=Ascii(Text(GetDlgItem(window_,Id::StageDate)));stage.skipReason=Text(GetDlgItem(window_,Id::StageSkipReason));stage.items=SelectedStageItems();int date=0;
            if(!Nonblank(stage.title)||stage.title.size()>160||!TryParsePracticeReviewDate(stage.localDate,date)||stage.items.empty()||stage.skipReason.size()>1000||(stage.status==PracticeLearningStageStatus::Skipped&&!Nonblank(stage.skipReason)))throw std::runtime_error("Invalid stage or empty explicit refs");
            if(originalStage_&&stage.items.size()==originalStage_->items.size()&&std::all_of(stage.items.begin(),stage.items.end(),[&](const auto& ref){return std::find(originalStage_->items.begin(),originalStage_->items.end(),ref)!=originalStage_->items.end();}))stage.items=originalStage_->items;
            const auto it=std::find_if(candidate.stages.begin(),candidate.stages.end(),[&](const auto& old){return old.id==stage.id;});if(it==candidate.stages.end())candidate.stages.push_back(std::move(stage));else *it=std::move(stage);}
        std::wstring id;if(originalPath_){id=originalPath_->id;if(!store_.CommitPath(candidate,*originalPath_)){saving_=false;SetStatus(L"安排未保存，输入仍保留。"+store_.Error(),true);RefreshPathActions();return false;}}
        else {const auto result=store_.CreatePath(candidate);if(!result.succeeded){saving_=false;SetStatus(L"安排未创建，输入仍保留。"+store_.Error(),true);RefreshPathActions();return false;}id=result.id;}
        durable=true;creatingPath_=creatingStage_=false;const auto* accepted=store_.FindPath(id);if(!accepted)throw std::runtime_error("Saved path unavailable");originalPath_=*accepted;saving_=false;LoadPath(id,stageId);RefreshBinding();SetStatus(L"安排已保存。配置编辑生成新版，当前版与历史已做分列，可查看原目标记录；分钟是计划预算，不是已练时长。");return true;
    }catch(...){saving_=false;SetStatus(durable?L"安排已保存，界面刷新未完成；请核对列表，不要重复创建。":L"安排未保存：请核对目标、1–180分钟、阶段日期及明确所选条目；输入仍保留。",true);RefreshPathActions();return durable;}
}
void PracticeReviewWindow::DiscardPath() noexcept
{
    if(IsBusy())return;try{const auto id=originalPath_?originalPath_->id:L"",stage=originalStage_?originalStage_->id:L"";LoadPath(id,stage);SetStatus(L"已明确丢弃安排和阶段未保存修改，恢复已接受版本。");}catch(...){updating_=false;SetStatus(L"安排恢复未完成，输入仍保留。",true);}
}
void PracticeReviewWindow::NewPath()
{
    if(!store_.CanWrite()||!ProtectDraft())return;LoadPath({});creatingPath_=true;binding_.reset();boundAnswer_.reset();boundRating_.reset();learningView_=true;learningSection_=0;scrollOffset_=0;Layout();RefreshPathActions();SetFocus(GetDlgItem(window_,Id::PathGoal));SetStatus(L"手写目标与每次计划分钟，保存后新建阶段并明确选择条目；没有自动生成或默认关联。");
}
void PracticeReviewWindow::NewStage()
{
    if(!store_.CanWrite()||!originalPath_||!ProtectDraft())return;LoadStage({});creatingStage_=true;newStageId_=NewPracticeReviewId();updating_=true;SetWindowTextW(GetDlgItem(window_,Id::StageDate),Wide(Today()).c_str());updating_=false;learningSection_=1;scrollOffset_=0;Layout();RefreshPathActions();SetFocus(GetDlgItem(window_,Id::StageLabel));SetStatus(L"填写阶段名称与本地日期，并明确多选条目；没有默认关联。");
}
void PracticeReviewWindow::RemoveStage() noexcept
{
    if(IsBusy()||!originalPath_||!originalStage_)return;const auto id=originalStage_->id;
    if(!ProtectDraft()||!originalPath_||!originalStage_||originalStage_->id!=id)return;
    try{const auto expected=*originalPath_;prompting_=true;const auto choice=FloatingToolDialog::Show(window_,L"移除此阶段？旧版本与真实作答回执仍保留，原复习条目不会删除。",L"移除学习阶段",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2);prompting_=false;
        const auto* current=store_.FindPath(expected.id);if(choice!=IDYES||PathDirty()||!current||*current!=expected)return;
        auto candidate=expected;std::erase_if(candidate.stages,[&](const auto& stage){return stage.id==id;});saving_=true;const bool ok=store_.CommitPath(candidate,expected);saving_=false;
        if(!ok){SetStatus(store_.Error(),true);RefreshPathActions();return;}LoadPath(expected.id);RefreshBinding();SetStatus(L"阶段已从当前安排移除，旧版和真实回执仍保留。");
    }catch(...){prompting_=saving_=false;SetStatus(L"移除未完整完成，请核对安排。",true);}
}
void PracticeReviewWindow::ToggleStageSkip() noexcept
{
    if(IsBusy()||!originalPath_||!originalStage_)return;
    try{const auto id=originalStage_->id;
        if(originalStage_->status==PracticeLearningStageStatus::Scheduled&&!Nonblank(Text(GetDlgItem(window_,Id::StageSkipReason)))){SetStatus(L"先填写明确的跳过理由；跳过不会标成已做。",true);return;}
        if(!SavePath(true)||!originalPath_||!originalStage_||originalStage_->id!=id)return;
        auto candidate=*originalPath_;auto it=std::find_if(candidate.stages.begin(),candidate.stages.end(),[&](const auto& stage){return stage.id==id;});if(it==candidate.stages.end())return;
        if(it->status==PracticeLearningStageStatus::Scheduled)it->status=PracticeLearningStageStatus::Skipped;
        else {it->status=PracticeLearningStageStatus::Scheduled;it->skipReason.clear();}
        saving_=true;const bool ok=store_.CommitPath(candidate,*originalPath_);saving_=false;if(!ok){SetStatus(store_.Error(),true);return;}
        LoadPath(candidate.id,id);RefreshBinding();SetStatus(L"阶段按明确选择跳过或恢复；原日期不移动，跳过与已做分开。");
    }catch(...){saving_=false;SetStatus(L"阶段状态未完整保存，输入仍保留。",true);}
}
void PracticeReviewWindow::ChangePathStatus(PracticeLearningPathStatus status) noexcept
{
    if(IsBusy()||!originalPath_||!ProtectDraft()||!originalPath_)return;
    try{const auto expected=*originalPath_;
        if(status==PracticeLearningPathStatus::Stopped){prompting_=true;const auto choice=FloatingToolDialog::Show(window_,L"停止安排后只能查看，不能恢复或编辑。原日期、旧版本和真实记录仍保留。确认停止？",L"停止学习安排",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2);prompting_=false;
            const auto* current=store_.FindPath(expected.id);if(choice!=IDYES||PathDirty()||!current||*current!=expected)return;}
        auto candidate=expected;candidate.status=status;saving_=true;const bool ok=status==PracticeLearningPathStatus::Stopped?store_.StopPath(expected.id,expected):store_.CommitPath(candidate,expected);saving_=false;
        if(!ok){SetStatus(store_.Error(),true);RefreshPathActions();return;}const auto stage=originalStage_?originalStage_->id:L"";LoadPath(expected.id,stage);RefreshBinding();
        SetStatus(status==PracticeLearningPathStatus::Paused?L"安排已暂停，日期与进展不移动；恢复后需重新明确选择阶段去练。":status==PracticeLearningPathStatus::Stopped?L"安排已停止并保留记录，不会自动重开。":L"安排已恢复，逾期阶段可明确补练，原日期仍保留。");
    }catch(...){prompting_=saving_=false;SetStatus(L"安排状态未完整保存，输入仍保留。",true);}
}
void PracticeReviewWindow::StartStage() noexcept
{
    if(IsBusy()||!originalPath_||!originalStage_)return;
    try{const auto expected=*originalPath_;const auto stageId=originalStage_->id;const auto row=SendMessageW(GetDlgItem(window_,Id::StageItems),LB_GETCARETINDEX,0,0);
        if(row<0||static_cast<std::size_t>(row)>=stageChoices_.size()||SendMessageW(GetDlgItem(window_,Id::StageItems),LB_GETSEL,static_cast<WPARAM>(row),0)<=0)return;
        const auto ref=stageChoices_[static_cast<std::size_t>(row)];if(!ProtectDraft())return;
        const auto* path=store_.FindPath(expected.id);const auto* item=store_.Find(ref.itemId);const auto live=item?MakePracticeLearningItemReference(*item):std::nullopt;
        if(!path||*path!=expected||path->status!=PracticeLearningPathStatus::Active||!live||*live!=ref||item->status!=PracticeReviewStatus::Active
            ||item->original.source.language!=language_||item->original.source.language!=path->language)
        {SetStatus(L"安排、条目或身份已变化/暂停，请重新核对选择；没有绑定旧版本。",true);return;}
        const auto stage=std::find_if(path->stages.begin(),path->stages.end(),[&](const auto& value){return value.id==stageId;});
        if(stage==path->stages.end()||stage->status!=PracticeLearningStageStatus::Scheduled||std::find(stage->items.begin(),stage->items.end(),ref)==stage->items.end())return;
        if(std::any_of(path->receipts.begin(),path->receipts.end(),[&](const auto& receipt){return receipt.goalRevision==path->goalRevision&&receipt.stageId==stageId&&receipt.item==ref;}))
        {SetStatus(L"当前版本该条目已有真实作答回执，不再重复推进；可从复习列表独立再练。");return;}
        const auto itemId=item->id;const bool translation=item->original.source.translation.has_value();
        binding_=PracticeLearningBoundReviewRequest{*path,stageId,NewPracticeReviewId(),itemId,item->revision};boundAnswer_.reset();boundRating_.reset();boundLocalDate_.clear();boundUtc_.clear();
        LoadItem(itemId);learningView_=false;abilityView_=false;reviewDetails_=false;scrollOffset_=0;RefreshBinding();Layout();RefreshActions();SetFocus(GetDlgItem(window_,translation?Id::Blank1:Id::Answer));
        SetStatus(L"已绑定所选安排与阶段。完整实际作答后核对并自评，再明确记录本阶段；普通完成只记录独立复习。");
    }catch(...){SetStatus(L"阶段条目不能安全打开，原输入仍保留。",true);}
}
void PracticeReviewWindow::RefreshBinding() noexcept
{
    try{std::wstring text;if(binding_){const auto* current=store_.FindPath(binding_->expectedPath.id);const auto stage=std::find_if(binding_->expectedPath.stages.begin(),binding_->expectedPath.stages.end(),[&](const auto& value){return value.id==binding_->stageId;});
            text=L"本阶段："+(stage==binding_->expectedPath.stages.end()?std::wstring(L"不可用"):stage->title)+L" · 原计划 "+(stage==binding_->expectedPath.stages.end()?std::wstring{}:Wide(stage->localDate))+L"\r\n目标："+Preview(binding_->expectedPath.goalScenario,80)+L"\r\n已做仅表示真实完整作答；正误、自评和参考使用分别记录。";
            if(!current||*current!=binding_->expectedPath||current->status!=PracticeLearningPathStatus::Active)text+=L"\r\n版本或状态已变化，请回安排重新选择；旧绑定不能推进。";}
        SetWindowTextW(GetDlgItem(window_,Id::BoundState),text.c_str());}
    catch(...){SetStatus(L"阶段绑定无法核实，当前输入保留。",true);}
}
void PracticeReviewWindow::FinishBound() noexcept
{
    if(IsBusy()||!binding_||!original_||completed_||learningView_||PathDirty()||!ItemMatches())return;
    try{const auto expected=*binding_;const auto answer=ReadAnswer();const auto selected=SendMessageW(GetDlgItem(window_,Id::Rating),CB_GETCURSEL,0,0);
        if(original_->id!=expected.itemId||selected<0||selected>2||!IsCompletePracticeLearningAnswer(original_->original,answer)||!check_||!checkedAnswer_||answer!=*checkedAnswer_)
        {SetStatus(L"阶段需完整实际作答、核对和明确自评；空答、部分草稿或只揭示不会记成已做。",true);return;}
        const auto rating=static_cast<PracticeReviewRating>(selected);
        if(!boundAnswer_||*boundAnswer_!=answer||!boundRating_||*boundRating_!=rating){binding_->operationId=NewPracticeReviewId();boundAnswer_=answer;boundRating_=rating;boundLocalDate_=Today();boundUtc_=NowUtc();}
        const auto operation=binding_->operationId;
        if(!SaveDraft()||!binding_||!original_||binding_->expectedPath!=expected.expectedPath||binding_->stageId!=expected.stageId||binding_->itemId!=expected.itemId||binding_->operationId!=operation
            ||ReadAnswer()!=answer||SendMessageW(GetDlgItem(window_,Id::Rating),CB_GETCURSEL,0,0)!=selected)return;
        const auto* current=store_.FindPath(expected.expectedPath.id);if(!current||*current!=expected.expectedPath){SetStatus(L"安排已变化，输入保留；请回安排重新选择阶段。",true);RefreshBinding();RefreshActions();return;}
        // Refresh only the item revision after SaveDraft. Retry operation/date
        // and the captured complete path stay fixed for this actual attempt.
        binding_->expectedItemRevision=original_->revision;saving_=true;const auto result=store_.CompleteBoundReview(*binding_,answer,rating,boundLocalDate_,boundUtc_);saving_=false;
        if(!result.IsSuccess()){SetStatus(L"阶段与作答未完整保存，输入和重试标识保留。"+store_.Error(),true);RefreshActions();return;}
        const auto itemId=original_->id,pathId=binding_->expectedPath.id,stageId=binding_->stageId;
        completed_=true;binding_.reset();boundAnswer_.reset();boundRating_.reset();LoadItem(itemId);completed_=true;LoadPath(pathId,stageId);RefreshItems();RefreshBinding();Layout();RefreshActions();
        SetStatus(L"实际完整作答与阶段回执已同时保存。已做不等于掌握；原计划日期保留，实际完成日期另记。");
    }catch(...){saving_=false;SetStatus(L"保存或刷新未完整完成，请核对记录；已有重试标识和输入保留，不自动再次推进。",true);RefreshActions();}
}
void PracticeReviewWindow::ClearBinding() noexcept
{
    if(IsBusy()||!ProtectDraft())return;binding_.reset();boundAnswer_.reset();boundRating_.reset();boundLocalDate_.clear();boundUtc_.clear();RefreshBinding();Layout();RefreshActions();SetStatus(L"已退出阶段绑定，保存记录保留；普通复习不会自动推进任何安排。");
}
void PracticeReviewWindow::RefreshPathActions() noexcept
{
    if(!window_)return;
    try{if(originalPath_){const auto* current=store_.FindPath(originalPath_->id);if(!current||*current!=*originalPath_)pathConflict_=true;}
        const bool writable=!IsBusy()&&store_.CanWrite()&&!pathConflict_,editable=writable&&(creatingPath_||originalPath_)&&(!originalPath_||originalPath_->status!=PracticeLearningPathStatus::Stopped);
        for(int id:{Id::PathGoal,Id::PathMinutes})EnableWindow(GetDlgItem(window_,id),editable);
        for(int id:{Id::StageLabel,Id::StageDate,Id::StageSkipReason,Id::StageItems})EnableWindow(GetDlgItem(window_,id),editable&&(creatingStage_||originalStage_));
        EnableWindow(GetDlgItem(window_,Id::NewPath),writable);EnableWindow(GetDlgItem(window_,Id::SavePath),editable&&PathDirty());EnableWindow(GetDlgItem(window_,Id::DiscardPath),!IsBusy()&&PathDirty());EnableWindow(GetDlgItem(window_,Id::NewStage),editable&&originalPath_.has_value());EnableWindow(GetDlgItem(window_,Id::SaveStage),editable&&(creatingStage_||originalStage_));
        for(int id:{Id::RemoveStage,Id::SkipStage})EnableWindow(GetDlgItem(window_,id),editable&&originalStage_.has_value());SetWindowTextW(GetDlgItem(window_,Id::SkipStage),originalStage_&&originalStage_->status==PracticeLearningStageStatus::Skipped?L"明确恢复阶段":L"明确跳过阶段");
        EnableWindow(GetDlgItem(window_,Id::PausePath),editable&&originalPath_&&originalPath_->status==PracticeLearningPathStatus::Active);EnableWindow(GetDlgItem(window_,Id::ResumePath),editable&&originalPath_&&originalPath_->status==PracticeLearningPathStatus::Paused);EnableWindow(GetDlgItem(window_,Id::StopPath),editable&&originalPath_.has_value());
        const auto row=SendMessageW(GetDlgItem(window_,Id::StageItems),LB_GETCARETINDEX,0,0);
        bool start=editable&&originalPath_&&originalPath_->status==PracticeLearningPathStatus::Active&&originalStage_&&originalStage_->status==PracticeLearningStageStatus::Scheduled&&!PathDirty()&&row>=0&&static_cast<std::size_t>(row)<stageChoices_.size()&&SendMessageW(GetDlgItem(window_,Id::StageItems),LB_GETSEL,static_cast<WPARAM>(row),0)>0;
        if(start){const auto& ref=stageChoices_[static_cast<std::size_t>(row)];const auto* item=store_.Find(ref.itemId);const auto live=item?MakePracticeLearningItemReference(*item):std::nullopt;start=live&&*live==ref&&item->status==PracticeReviewStatus::Active&&item->original.source.language==language_&&item->original.source.language==originalPath_->language&&std::find(originalStage_->items.begin(),originalStage_->items.end(),ref)!=originalStage_->items.end()
            &&std::none_of(originalPath_->receipts.begin(),originalPath_->receipts.end(),[&](const auto& receipt){return receipt.goalRevision==originalPath_->goalRevision&&receipt.stageId==originalStage_->id&&receipt.item==ref;});}
        EnableWindow(GetDlgItem(window_,Id::StartStage),start);if(pathConflict_)SetStatus(L"安排版本已变化，输入保留；请明确放弃修改并重新加载，不能用旧绑定推进。",true);
    }catch(...){SetStatus(L"安排输入不能核实，未执行保存。",true);}
}
bool PracticeReviewWindow::ShowAbilityReference(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost)
{
    if(IsBusy()||(window_&&!ProtectDraft()))return false;
    if(!Show(owner,anchor,work,dpi,topmost,language_))return false;
    abilityView_=true;learningView_=false;scrollOffset_=0;RefreshAbilityReference();Layout();
    SetFocus(GetDlgItem(window_,Id::AbilityFilter));return true;
}
void PracticeReviewWindow::SwitchAbilityView()
{
    if(IsBusy()||abilityView_||!ProtectDraft())return;
    abilityView_=true;learningView_=false;scrollOffset_=0;RefreshAbilityReference();Layout();
    SetStatus(L"按用户标注题目查看已保存作答；本题规则与记忆自评分开，没有认证等级或音频评测。");
}
void PracticeReviewWindow::RefreshAbilityReference()
{
    const auto previousRow=SendMessageW(GetDlgItem(window_,Id::AbilityRecords),LB_GETCURSEL,0,0);
    std::optional<PracticeAbilityEvidence> selected;
    if(previousRow>=0&&static_cast<std::size_t>(previousRow)<abilityRecords_.size())selected=abilityRecords_[static_cast<std::size_t>(previousRow)];
    const auto reference=BuildPracticeAbilityReference(store_.Items(),language_);
    std::wstring summary=L"当前用户题目标签（来源与安排 → 题目维度 → 保存草稿）。标签适用于该题保留的历史作答，可更正。\r\n";
    if(!store_.CanWrite())summary=L"存档当前不可写；显示上次接受的数据，请核对后重新加载。\r\n"+summary;
    for(int i=1;i<=5;++i){const auto& d=reference.dimensions[static_cast<std::size_t>(i)];
        summary+=std::wstring(PracticeAbilityDimensionLabel(static_cast<PracticeAbilityDimension>(i)))+L"：实际作答 "+std::to_wstring(d.answers)
            +L"；仅自评 "+std::to_wstring(d.selfOnly)+L"；完整文字匹配 "+std::to_wstring(d.ruleMatched)+L" / 未匹配 "+std::to_wstring(d.ruleUnmatched)
            +L"；无辅助可比较 "+std::to_wstring(d.comparable)+L"；建议复练 "+std::to_wstring(d.suggested)+L"。"
            +(d.comparable==0?L"能力证据不足。":L"只参考本题规则，不推断整体熟练度。")+L"\r\n";}
    summary+=L"未标注题目 "+std::to_wstring(reference.unlabelledQuestions)+L"；无效或身份重复依据 "+std::to_wstring(reference.rejectedEvidence)
        +L"。提示、参考和未完整作答单列；记忆自评不是维度成绩。听力、开放表达与场景目标没有自动评分。";
    SetWindowTextW(GetDlgItem(window_,Id::AbilitySummary),summary.c_str());
    const auto filter=SendMessageW(GetDlgItem(window_,Id::AbilityFilter),CB_GETCURSEL,0,0);
    abilityRecords_.clear();SendMessageW(GetDlgItem(window_,Id::AbilityRecords),LB_RESETCONTENT,0,0);int next=-1;
    for(const auto& record:reference.evidence){if(static_cast<int>(record.dimension)!=filter+1)continue;
        const auto index=abilityRecords_.size();abilityRecords_.push_back(record);
        std::wstring text=record.needsPractice?L"建议复练 · ":L"依据 · ";text+=Preview(record.title,22)+L" · "+Wide(record.atUtc);
        text+=record.selfOnly?L" · 仅自评":record.textRuleMatched.has_value()?*record.textRuleMatched?L" · 本题匹配":L" · 本题未匹配":L" · 证据不足";
        if(record.assisted)text+=L" · 有辅助";if(record.firstComparable)text+=L" · 首次无辅助";if(record.latestComparable)text+=L" · 最近无辅助";
        SendMessageW(GetDlgItem(window_,Id::AbilityRecords),LB_ADDSTRING,0,reinterpret_cast<LPARAM>(text.c_str()));
        if(selected&&selected->item==record.item&&selected->attemptId==record.attemptId)next=static_cast<int>(index);}
    if(!selected&&!abilityRecords_.empty()){
        const auto it=std::find_if(abilityRecords_.begin(),abilityRecords_.end(),[](const auto& r){return r.needsPractice;});
        next=it==abilityRecords_.end()?static_cast<int>(abilityRecords_.size()-1):static_cast<int>(it-abilityRecords_.begin());}
    SendMessageW(GetDlgItem(window_,Id::AbilityRecords),LB_SETCURSEL,next,0);ShowAbilityEvidence();
}
void PracticeReviewWindow::ShowAbilityEvidence()
{
    const auto row=SendMessageW(GetDlgItem(window_,Id::AbilityRecords),LB_GETCURSEL,0,0);
    EnableWindow(GetDlgItem(window_,Id::OpenAbilityItem),FALSE);
    if(row<0||static_cast<std::size_t>(row)>=abilityRecords_.size()){
        SetWindowTextW(GetDlgItem(window_,Id::AbilityDetails),L"此维度尚无可定位的保存作答。先在词句复习中选择真实来源、标注题目维度，作答核对后明确保存本次复习。听力需要独立音频依据，本页不生成听力成绩。");return;}
    const auto& record=abilityRecords_[static_cast<std::size_t>(row)];const auto* item=ResolvePracticeAbilityEvidence(store_.Items(),record);
    if(!item){SetWindowTextW(GetDlgItem(window_,Id::AbilityDetails),L"原题或作答身份已变化，旧正文不再显示。请重新加载后选择有效依据。");return;}
    std::wstring text=std::wstring(PracticeAbilityDimensionLabel(record.dimension))+L" · 当前用户题目标签\r\n题目："+record.prompt+L"\r\n实际答案：";
    if(record.selfOnly)text+=L"未作答";else if(!record.answer.answers.empty()){
        for(std::size_t i=0;i<record.answer.answers.size();++i)text+=L" ["+std::to_wstring(i+1)+L"] "+record.answer.answers[i];}
    else text+=record.answer.text;
    text+=L"\r\n依据："+record.basis+L"\r\n规则版本："+(record.ruleVersion.empty()?L"无客观规则":Wide(record.ruleVersion))
        +L"\r\n记忆自评："+(record.selfRating==PracticeReviewRating::Again?std::wstring(L"再练一次"):record.selfRating==PracticeReviewRating::Uncertain?L"仍不确定":L"已记住")
        +L"；提示 "+(record.answer.hintShown?L"已用":L"未用")+L"；参考 "+(record.answer.revealed?L"已看":L"未看")
        +L"\r\n同一原题完整无辅助比较："+(record.firstComparable?std::wstring(L"首次 "):L"")+(record.latestComparable?L"最近":L"")
        +(!record.firstComparable&&!record.latestComparable?L"此条不是首次/最近依据":L"")
        +L"\r\n下一步："+(record.nextStep.empty()?L"打开原题继续练习，再保存一次实际作答。":record.nextStep)
        +L"\r\n来源 ID："+record.item.sourceId+L"\r\n题目 ID："+record.item.itemId+L"\r\n作答 ID："+record.attemptId
        +L"\r\n作答 UTC："+Wide(record.atUtc)+L"\r\n原题版本 SHA256："+Wide(record.item.sourceVersion);
    if(item->status!=PracticeReviewStatus::Active)text+=L"\r\n原题当前未激活；可先查看，再明确恢复练习。";
    SetWindowTextW(GetDlgItem(window_,Id::AbilityDetails),text.c_str());EnableWindow(GetDlgItem(window_,Id::OpenAbilityItem),!IsBusy());
}
void PracticeReviewWindow::OpenAbilityItem() noexcept
{
    if(IsBusy())return;try{
        const auto row=SendMessageW(GetDlgItem(window_,Id::AbilityRecords),LB_GETCURSEL,0,0);
        if(row<0||static_cast<std::size_t>(row)>=abilityRecords_.size())return;const auto record=abilityRecords_[static_cast<std::size_t>(row)];
        if(!ProtectDraft())return;const auto* item=ResolvePracticeAbilityEvidence(store_.Items(),record);
        if(!item){ShowAbilityEvidence();SetStatus(L"原题依据已变化，未打开其他条目或创建资料。",true);return;}
        const auto id=item->id;binding_.reset();boundAnswer_.reset();boundRating_.reset();abilityView_=learningView_=false;reviewDetails_=false;scrollOffset_=0;
        LoadItem(id);Layout();RefreshActions();SetStatus(L"已打开同一原题；作答 → 核对文字 → 明确自评 → 完成本次复习，再回能力参考查看新依据。");
    }catch(...){SetStatus(L"原题暂时无法安全定位；没有新增作答或请求模型。",true);}
}

void PracticeReviewWindow::SwitchView(bool learning)
{
    if(IsBusy()||(!abilityView_&&learningView_==learning)||!ProtectDraft())return;abilityView_=false;learningView_=learning;scrollOffset_=0;
    if(learning){RefreshPaths();if(!originalPath_&&!pathIds_.empty())LoadPath(pathIds_.front());RefreshStages();RefreshStatistics();RefreshPathActions();}else RefreshActions();Layout();
}
void PracticeReviewWindow::RefreshStatistics() noexcept
{
    try
    {
        const auto from=Ascii(Text(GetDlgItem(window_,Id::StatsFrom))),to=Ascii(Text(GetDlgItem(window_,Id::StatsTo)));int first=0,last=0;
        const auto scope=SendMessageW(GetDlgItem(window_,Id::StatsScope),CB_GETCURSEL,0,0);
        if(!TryParsePracticeReviewDate(from,first)||!TryParsePracticeReviewDate(to,last)||first>last||scope<0||scope>1)
        {SetWindowTextW(GetDlgItem(window_,Id::PathStats),L"请填写合法的统计起止日期，起日不得晚于止日；没有修改任何记录。");SendMessageW(GetDlgItem(window_,Id::ProgressRecords),LB_RESETCONTENT,0,0);progressRecords_.clear();progressRecordText_.clear();SetWindowTextW(GetDlgItem(window_,Id::ProgressDetails),L"");EnableWindow(GetDlgItem(window_,Id::OpenProgressItem),FALSE);return;}
        if(scope==0&&!originalPath_)
        {SetWindowTextW(GetDlgItem(window_,Id::PathStats),L"先选一份安排，或明确切换为本语言全部复习记录。没有把独立复习冒充路径进展。");SendMessageW(GetDlgItem(window_,Id::ProgressRecords),LB_RESETCONTENT,0,0);progressRecords_.clear();progressRecordText_.clear();SetWindowTextW(GetDlgItem(window_,Id::ProgressDetails),L"");EnableWindow(GetDlgItem(window_,Id::OpenProgressItem),FALSE);return;}
        const auto pathId=scope==0?originalPath_->id:std::wstring{};
        const auto statistics=BuildPracticeLearningStatistics(store_.Items(),store_.Paths(),language_,from,to,pathId);
        std::wstring summary=(scope==0?std::wstring(L"当前安排的真实回执（含历史版本）"):std::wstring(L"本语言全部已保存复习记录"))+L" · "+Wide(from)+L" 至 "+Wide(to)
            +L"\r\n保存尝试 "+std::to_wstring(statistics.attempts)+L" · 实作答 "+std::to_wstring(statistics.answered)+L" · 仅自评 "+std::to_wstring(statistics.selfOnly)+L" · 部分作答 "+std::to_wstring(statistics.partial)
            +L"\r\n完整文字规则 "+std::to_wstring(statistics.ruleChecked)+L" · 匹配 "+std::to_wstring(statistics.ruleCorrect)+L" · 未匹配 "+std::to_wstring(statistics.ruleIncorrect)
            +L"\r\n使用提示 "+std::to_wstring(statistics.withHint)+L" · 查看参考 "+std::to_wstring(statistics.revealed)+L" · 历史回执依据缺失 "+std::to_wstring(statistics.evidenceMissing)
            +L"\r\n用户自评：再练 "+std::to_wstring(statistics.ratings[0])+L" · 不确定 "+std::to_wstring(statistics.ratings[1])+L" · 已记住 "+std::to_wstring(statistics.ratings[2])
            +L"\r\n来源：翻译 "+std::to_wstring(statistics.sourceKinds[0])+L" · 朗读词句 "+std::to_wstring(statistics.sourceKinds[1])+L" · 对话 "+std::to_wstring(statistics.sourceKinds[2])
            +L"\r\n当前用户分类：未分类 "+std::to_wstring(statistics.collections[0])+L" · 错题 "+std::to_wstring(statistics.collections[1])+L" · 词句 "+std::to_wstring(statistics.collections[2]);
        if(originalPath_)
        {std::size_t done=0,skipped=0,pending=0,overdue=0;for(const auto& stage:originalPath_->stages){const auto progress=GetPracticeLearningStageProgress(*originalPath_,stage,store_.Items());if(progress.skipped)++skipped;else if(progress.IsComplete())++done;else{++pending;if(stage.localDate<Today())++overdue;}}
            summary+=L"\r\n当前版本阶段：已做 "+std::to_wstring(done)+L" · 待做 "+std::to_wstring(pending)+L" · 用户跳过 "+std::to_wstring(skipped)+L" · 逾期待补练 "+std::to_wstring(overdue)
                +L"\r\n每次计划 "+std::to_wstring(originalPath_->minutesPerSession)+L" 分钟（不是已练时长）；不推断能力等级或掌握。";}
        for(const auto& day:statistics.days)summary+=L"\r\n"+Wide(day.localDate)+L"：保存 "+std::to_wstring(day.attempts)+L" · 实作答 "+std::to_wstring(day.answered)+L" · 仅自评 "+std::to_wstring(day.selfOnly);
        SetWindowTextW(GetDlgItem(window_,Id::PathStats),summary.c_str());
        const auto oldRow=SendMessageW(GetDlgItem(window_,Id::ProgressRecords),LB_GETCURSEL,0,0);
        std::optional<ProgressRecordReference> previous;
        if(oldRow>=0&&static_cast<std::size_t>(oldRow)<progressRecords_.size())previous=progressRecords_[static_cast<std::size_t>(oldRow)];
        SendMessageW(GetDlgItem(window_,Id::ProgressRecords),LB_RESETCONTENT,0,0);progressRecords_.clear();progressRecordText_.clear();
        const auto append=[&](const PracticeLearningItemReference& ref,std::wstring_view attemptId,std::string_view date,std::wstring context,std::optional<ProgressReceiptTime> receiptTime)
        {
            const ProgressRecordReference record{ref,std::wstring(attemptId),std::move(receiptTime)};
            const auto* item=store_.Find(ref.itemId);
            const auto* attempt=ResolveProgressRecord(record);
            std::wstring label=Wide(date)+L" · "+(attempt?Preview(item->title,32):std::wstring(L"原记录依据缺失或身份已变化"));
            if(!context.empty())label+=L" · "+Preview(context,28);
            std::wstring detail=std::move(context)+(attempt?L"\r\n实际记录日期：":L"\r\n回执记载日期（依据未核实）：")+Wide(attempt?std::string_view(attempt->localDate):date);
            if(attempt)
            {
                detail+=L"\r\n原复习条目："+item->title+L"\r\n"+SourceDescription(item->original.source,false);
                detail+=L"\r\n实际作答："+(HasAnswer(attempt->answer)?attempt->answer.text:std::wstring(L"未作答，仅自评"));
                for(const auto& value:attempt->answer.answers)detail+=L"\r\n"+(value.empty()?std::wstring(L"未填"):value);
                detail+=L"\r\n核对依据："+attempt->check.feedback+L"\r\n用户自评："+std::wstring(attempt->rating==PracticeReviewRating::Again?L"再练":attempt->rating==PracticeReviewRating::Uncertain?L"仍不确定":L"已记住")
                    +L"\r\n辅助："+(attempt->answer.hintShown?std::wstring(L"使用提示"):std::wstring(L"未标记提示"))+L" / "+(attempt->answer.revealed?std::wstring(L"已查看参考"):std::wstring(L"未标记查看参考"));
            }
            else detail+=L"\r\n保存依据已缺失或身份不符；不恢复历史正文，不能打开另一条同名记录。";
            if(SendMessageW(GetDlgItem(window_,Id::ProgressRecords),LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str()))<0)throw std::runtime_error("Progress record list failed");
            progressRecords_.push_back(record);progressRecordText_.push_back(std::move(detail));
        };
        if(scope==0)
        {
            const auto* path=store_.FindPath(pathId);
            if(path)for(auto it=path->receipts.rbegin();it!=path->receipts.rend();++it)
            {
                if(it->localDate<from||it->localDate>to)continue;
                std::wstring goal=path->goalScenario;const std::vector<PracticeLearningStage>* stages=&path->stages;
                if(it->goalRevision!=path->goalRevision){goal=L"历史目标依据缺失";stages=nullptr;for(const auto& version:path->history)if(version.goalRevision==it->goalRevision){goal=version.goalScenario;stages=&version.stages;break;}}
                std::wstring context=L"目标版本 "+std::to_wstring(it->goalRevision)+L"："+goal;
                if(stages)for(const auto& stage:*stages)if(stage.id==it->stageId){context+=L"\r\n原阶段："+stage.title+L" · 原计划 "+Wide(stage.localDate);break;}
                append(it->item,it->attemptId,it->localDate,std::move(context),ProgressReceiptTime{it->localDate,it->atUtc});
            }
        }
        else for(const auto& item:store_.Items())
        {if(item.original.source.language!=language_)continue;const auto ref=MakePracticeLearningItemReference(item);if(!ref)continue;
            for(auto it=item.attempts.rbegin();it!=item.attempts.rend();++it)if(it->localDate>=from&&it->localDate<=to)append(*ref,it->id,it->localDate,L"本语言复习记录；只有明确绑定回执才计入安排阶段",std::nullopt);}
        int selected=-1;if(previous)for(std::size_t i=0;i<progressRecords_.size();++i)if(progressRecords_[i]==*previous){selected=static_cast<int>(i);break;}
        SendMessageW(GetDlgItem(window_,Id::ProgressRecords),LB_SETCURSEL,static_cast<WPARAM>(selected),0);ShowProgressRecord();
    }
    catch(...){SendMessageW(GetDlgItem(window_,Id::ProgressRecords),LB_RESETCONTENT,0,0);progressRecords_.clear();progressRecordText_.clear();SetWindowTextW(GetDlgItem(window_,Id::ProgressDetails),L"");SetWindowTextW(GetDlgItem(window_,Id::PathStats),L"当前记录不能完整核实，统计暂不可用；没有新增或恢复学习数据。");EnableWindow(GetDlgItem(window_,Id::OpenProgressItem),FALSE);}
}
const PracticeReviewAttempt* PracticeReviewWindow::ResolveProgressRecord(const ProgressRecordReference& record) const noexcept
{
    try
    {
        const auto* item=store_.Find(record.item.itemId);
        const auto ref=item?MakePracticeLearningItemReference(*item):std::nullopt;
        if(!ref||*ref!=record.item||item->original.source.language!=language_)return nullptr;
        for(const auto& attempt:item->attempts)if(attempt.id==record.attemptId)
        {
            if(record.receiptTime&&(attempt.localDate!=record.receiptTime->localDate
                ||attempt.atUtc!=record.receiptTime->atUtc||!IsCompletePracticeLearningAnswer(item->original,attempt.answer)))return nullptr;
            return &attempt;
        }
    }
    catch(...){}
    return nullptr;
}
void PracticeReviewWindow::ShowProgressRecord()
{
    const auto row=SendMessageW(GetDlgItem(window_,Id::ProgressRecords),LB_GETCURSEL,0,0);bool valid=row>=0&&static_cast<std::size_t>(row)<progressRecords_.size()&&static_cast<std::size_t>(row)<progressRecordText_.size();
    const bool canOpen=valid&&ResolveProgressRecord(progressRecords_[static_cast<std::size_t>(row)]);
    SetWindowTextW(GetDlgItem(window_,Id::ProgressDetails),canOpen?progressRecordText_[static_cast<std::size_t>(row)].c_str()
        :valid?L"保存依据已缺失，或身份、语言、作答日期与回执不一致；不显示旧作答正文，不打开另一语言或另一条记录。"
        :L"明确选择一条实际记录，查看原目标、实际作答、核对依据和自评。");
    EnableWindow(GetDlgItem(window_,Id::OpenProgressItem),canOpen&&!IsBusy());
}
void PracticeReviewWindow::OpenProgressItem() noexcept
{
    if(IsBusy())return;try{const auto row=SendMessageW(GetDlgItem(window_,Id::ProgressRecords),LB_GETCURSEL,0,0);if(row<0||static_cast<std::size_t>(row)>=progressRecords_.size())return;const auto record=progressRecords_[static_cast<std::size_t>(row)];
        if(!ProtectDraft())return;
        if(!ResolveProgressRecord(record))
        {SetWindowTextW(GetDlgItem(window_,Id::ProgressDetails),L"原记录依据已缺失或身份变化，不显示旧正文，也不打开另一条记录。");EnableWindow(GetDlgItem(window_,Id::OpenProgressItem),FALSE);SetStatus(L"原记录不能安全定位，未恢复或创建任何资料。",true);return;}
        const auto itemId=record.item.itemId;binding_.reset();boundAnswer_.reset();boundRating_.reset();LoadItem(itemId);learningView_=false;abilityView_=false;reviewDetails_=false;scrollOffset_=0;Layout();RefreshActions();SetStatus(L"已打开原复习条目；这是查看已保存资料，没有新增作答、安排完成或模型请求。");
    }catch(...){SetStatus(L"原记录不能安全定位，输入仍保留。",true);}
}
bool PracticeReviewWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if(!IsVisible()||(message.hwnd!=window_&&!IsChild(window_,message.hwnd)))return false;
    if(message.message==WM_KEYDOWN&&message.wParam==VK_ESCAPE){if(FloatingToolStyle::ImeActive(GetFocus()))return false;if(ProtectDraft())Hide();return true;}
    if(message.message==WM_KEYDOWN&&message.wParam==L'S'&&(GetKeyState(VK_CONTROL)&0x8000))
    {if(FloatingToolStyle::ImeActive(GetFocus()))return false;if(learningView_)static_cast<void>(SavePath());else if(!abilityView_)static_cast<void>(SaveDraft());return true;}
    for (int id : {Id::Answer,Id::Note,Id::Title,Id::Due,Id::Interval,Id::Blank1,Id::Blank2,Id::Blank3,Id::CaptureText,Id::PathGoal,Id::PathMinutes,Id::StageLabel,Id::StageDate,Id::StageSkipReason,Id::StatsFrom,Id::StatsTo})
        if (message.hwnd == GetDlgItem(window_, id) && (message.message != WM_KEYDOWN || message.wParam != VK_TAB))
            return false;
    return IsDialogMessageW(window_,const_cast<MSG*>(&message))!=FALSE;
}
LRESULT CALLBACK PracticeReviewWindow::Procedure(HWND window,UINT message,WPARAM wParam,LPARAM lParam)
{
    auto* self=reinterpret_cast<PracticeReviewWindow*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if(message==WM_NCCREATE){self=static_cast<PracticeReviewWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);self->window_=window;SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
    if(!self)return DefWindowProcW(window,message,wParam,lParam);
    try{return self->Handle(message,wParam,lParam);}catch(...){self->updating_=false;self->SetStatus(L"复习页面操作未完成，当前输入仍保留。",true);return 0;}
}
LRESULT PracticeReviewWindow::Handle(UINT message,WPARAM wParam,LPARAM lParam)
{
    switch(message)
    {
    case WM_CLOSE:if(ProtectDraft())Hide();return 0;
    case WM_SIZE:Layout();return 0;
    case WM_WINDOWPOSCHANGED:shadow_.Update(window_,dpi_,false);break;
    case WM_DISPLAYCHANGE:case WM_SETTINGCHANGE:ClampToWorkArea();return 0;
    case WM_DPICHANGED:{dpi_=std::max(96U,static_cast<UINT>(HIWORD(wParam)));const auto& r=*reinterpret_cast<RECT*>(lParam);
        SetWindowPos(window_,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE|SWP_NOZORDER);ClampToWorkArea();Layout();return 0;}
    case WM_NCHITTEST:{POINT p{GET_X_LPARAM(lParam),GET_Y_LPARAM(lParam)};ScreenToClient(window_,&p);return p.y>=0&&p.y<RuntimeUiTheme::Scale(12,dpi_)?HTCAPTION:HTCLIENT;}
    case WM_TIMER:if(wParam==Id::RefreshTimer&&!IsBusy())Refresh();return 0;
    case WM_VSCROLL:{SCROLLINFO sc{sizeof(SCROLLINFO)};sc.fMask=SIF_ALL;GetScrollInfo(window_,SB_VERT,&sc);const int step=RuntimeUiTheme::Scale(32,dpi_);
        switch(LOWORD(wParam)){case SB_LINEUP:scrollOffset_-=step;break;case SB_LINEDOWN:scrollOffset_+=step;break;case SB_PAGEUP:scrollOffset_-=sc.nPage;break;
        case SB_PAGEDOWN:scrollOffset_+=sc.nPage;break;case SB_THUMBTRACK:scrollOffset_=sc.nTrackPos;break;case SB_TOP:scrollOffset_=0;break;case SB_BOTTOM:scrollOffset_=scrollMaximum_;break;}Layout();return 0;}
    case WM_MOUSEWHEEL:if(scrollMaximum_){scrollOffset_-=GET_WHEEL_DELTA_WPARAM(wParam)*RuntimeUiTheme::Scale(48,dpi_)/WHEEL_DELTA;Layout();return 0;}break;
    case WM_ERASEBKGND:return 1;
    case WM_PRINTCLIENT:Paint(reinterpret_cast<HDC>(wParam));return 0;
    case WM_PAINT:{PAINTSTRUCT ps{};const auto dc=BeginPaint(window_,&ps);Paint(dc);EndPaint(window_,&ps);return 0;}
    case WM_DRAWITEM:if(reinterpret_cast<DRAWITEMSTRUCT*>(lParam)->CtlType==ODT_BUTTON){RuntimeUiTheme::DrawOutlineButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));return TRUE;}break;
    case WM_CTLCOLORSTATIC:{const auto dc=reinterpret_cast<HDC>(wParam);const auto child=reinterpret_cast<HWND>(lParam);const int id=GetDlgCtrlID(child);
        wchar_t type[16]{};GetClassNameW(child,type,16);const bool edit=std::wstring_view(type)==L"Edit";
        SetBkMode(dc,TRANSPARENT);SetBkColor(dc,edit?RuntimeUiTheme::Field:RuntimeUiTheme::Background);
        SetTextColor(dc,id==Id::Status&&statusError_?RuntimeUiTheme::Danger:edit||id==9100?RuntimeUiTheme::Text:RuntimeUiTheme::MutedText);
        return reinterpret_cast<LRESULT>(edit?inputBrush_:paperBrush_);}
    case WM_CTLCOLOREDIT:case WM_CTLCOLORLISTBOX:SetBkColor(reinterpret_cast<HDC>(wParam),FloatingToolStyle::Surface);SetTextColor(reinterpret_cast<HDC>(wParam),FloatingToolStyle::Ink);return reinterpret_cast<LRESULT>(inputBrush_);
    case WM_COMMAND:
    {
        if(updating_||IsBusy())return 0;const int id=LOWORD(wParam),notification=HIWORD(wParam);
        if(!layingOut_&&GetFocus()==GetDlgItem(window_,id)&&std::find(bodyControlIds_.begin(),bodyControlIds_.end(),id)!=bodyControlIds_.end()){
            RECT child{},client{};GetWindowRect(GetDlgItem(window_,id),&child);GetClientRect(window_,&client);
            MapWindowPoints(nullptr,window_,reinterpret_cast<POINT*>(&child),2);
            const int top=RuntimeUiTheme::Scale(frameHeader_,dpi_),bottom=client.bottom-RuntimeUiTheme::Scale(frameFooter_,dpi_);
            const bool combo=id==Id::Filter||id==Id::SelectionKind||id==Id::Rating||id==Id::CollectionKind||id==Id::StatsScope||id==Id::AbilityDimension||id==Id::AbilityFilter;
            const int height=combo?RuntimeUiTheme::Scale(38,dpi_):child.bottom-child.top;
            const int correction=child.top<top?child.top-top:child.top+height>bottom?std::min(child.top-top,child.top+height-bottom):0;
            if(correction){scrollOffset_+=correction;Layout();}
        }
        if(notification==EN_CHANGE){if(id==Id::Answer||(id>=Id::Blank1&&id<=Id::Blank3)){if(HasAnswer(ReadAnswer()))completed_=false;ShowFeedback();}
            if(id==Id::StatsFrom||id==Id::StatsTo)RefreshStatistics();RefreshActions();return 0;}
        if(id==Id::Items&&notification==LBN_SELCHANGE)
        {const auto row=SendMessageW(GetDlgItem(window_,Id::Items),LB_GETCURSEL,0,0);if(row<0||static_cast<std::size_t>(row)>=itemIds_.size())return 0;
            const auto next=itemIds_[static_cast<std::size_t>(row)];if(original_&&original_->id==next)return 0;if(!ProtectDraft()){RestoreSelection();return 0;}binding_.reset();boundAnswer_.reset();boundRating_.reset();LoadItem(next);Layout();return 0;}
        if(id==Id::Paths&&notification==LBN_SELCHANGE)
        {const auto row=SendMessageW(GetDlgItem(window_,Id::Paths),LB_GETCURSEL,0,0);if(row<0||static_cast<std::size_t>(row)>=pathIds_.size())return 0;const auto next=pathIds_[static_cast<std::size_t>(row)];
            if(originalPath_&&originalPath_->id==next)return 0;if(!ProtectDraft()){RefreshPaths();return 0;}LoadPath(next);return 0;}
        if(id==Id::Stages&&notification==LBN_SELCHANGE)
        {const auto row=SendMessageW(GetDlgItem(window_,Id::Stages),LB_GETCURSEL,0,0);if(row<0||static_cast<std::size_t>(row)>=stageIds_.size())return 0;const auto next=stageIds_[static_cast<std::size_t>(row)];
            if(originalStage_&&originalStage_->id==next)return 0;if(!ProtectDraft()){RefreshStages();return 0;}LoadStage(next);return 0;}
        if(id==Id::StageItems&&notification==LBN_SELCHANGE){RefreshPathActions();return 0;}
        if(id==Id::AbilityRecords&&notification==LBN_SELCHANGE){ShowAbilityEvidence();return 0;}
        if(id==Id::AbilityFilter&&notification==CBN_SELCHANGE){abilityRecords_.clear();RefreshAbilityReference();return 0;}
        if(id==Id::ProgressRecords&&notification==LBN_SELCHANGE){ShowProgressRecord();return 0;}
        if(id==Id::StatsScope&&notification==CBN_SELCHANGE){RefreshStatistics();return 0;}
        if((id==Id::CollectionKind||id==Id::AbilityDimension)&&notification==CBN_SELCHANGE){RefreshActions();return 0;}
        if(id==Id::CaptureSources&&notification==LBN_SELCHANGE){SelectCapture();return 0;}
        if(id==Id::SelectionKind&&notification==CBN_SELCHANGE){ChangeCaptureKind();return 0;}
        if(id==Id::Filter&&notification==CBN_SELCHANGE){RefreshItems();return 0;}
        if(id==Id::Rating&&notification==CBN_SELCHANGE){RefreshActions();return 0;}
        if(notification!=BN_CLICKED)return 0;
        if(id==Id::GoalSection||id==Id::StageSection||id==Id::HistorySection){
            Composition(GetFocus());learningSection_=id==Id::GoalSection?0:id==Id::StageSection?1:2;scrollOffset_=0;
            if(learningSection_==2)RefreshStatistics();Layout();RefreshActions();return 0;
        }
        if(id==Id::AnswerSection||id==Id::DetailSection){
            Composition(GetFocus());reviewDetails_=id==Id::DetailSection;scrollOffset_=0;Layout();RefreshActions();return 0;
        }
        switch(id){case Id::Close:if(ProtectDraft())Hide();break;case Id::ReturnPractice:if(ProtectDraft()){Hide();if(onReturnPractice)onReturnPractice();}break;
        case Id::English:SwitchLanguage(PracticeLanguage::English);break;case Id::Russian:SwitchLanguage(PracticeLanguage::Russian);break;
        case Id::SaveSource:SaveSource();break;case Id::SaveDraft:static_cast<void>(SaveDraft());break;case Id::Check:CheckAnswer();break;case Id::Reveal:Reveal();break;case Id::Finish:Finish();break;
        case Id::Pause:ChangeStatus(PracticeReviewStatus::Paused);break;case Id::Resume:ChangeStatus(PracticeReviewStatus::Active);break;
        case Id::Mastered:ChangeStatus(PracticeReviewStatus::Mastered);break;case Id::Skip:ChangeStatus(PracticeReviewStatus::Skipped);break;
        case Id::Delete:Delete();break;case Id::Reload:Reload();break;case Id::CancelDraft:CancelDraft();break;
        case Id::AbilityView:SwitchAbilityView();break;case Id::OpenAbilityItem:OpenAbilityItem();break;
        case Id::ReviewView:SwitchView(false);break;case Id::LearningView:SwitchView(true);break;case Id::NewPath:NewPath();break;case Id::NewStage:NewStage();break;
        case Id::SavePath:static_cast<void>(SavePath());break;case Id::SaveStage:static_cast<void>(SavePath(true));break;case Id::DiscardPath:DiscardPath();break;
        case Id::RemoveStage:RemoveStage();break;case Id::SkipStage:ToggleStageSkip();break;case Id::StartStage:StartStage();break;
        case Id::PausePath:ChangePathStatus(PracticeLearningPathStatus::Paused);break;case Id::ResumePath:ChangePathStatus(PracticeLearningPathStatus::Active);break;case Id::StopPath:ChangePathStatus(PracticeLearningPathStatus::Stopped);break;
        case Id::BoundFinish:FinishBound();break;case Id::ClearBinding:ClearBinding();break;case Id::OpenProgressItem:OpenProgressItem();break;}return 0;
    }
    case WM_NCDESTROY:{const auto previous=window_;window_=nullptr;return DefWindowProcW(previous,message,wParam,lParam);}
    }
    return DefWindowProcW(window_,message,wParam,lParam);
}
