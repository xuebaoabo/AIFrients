#include "platform/windows/LocalPlanWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/FloatingToolDialog.h"

#include <Windowsx.h>
#include <algorithm>
#include <cwctype>
#include <stdexcept>
#include <utility>

namespace
{
namespace Id = LocalPlanControl;
constexpr int Width = 1000, Height = 900;

std::wstring Text(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    std::wstring value(static_cast<std::size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(control, value.data(), length + 1);
    if (copied != length) throw std::runtime_error("Plan editor read failed");
    value.resize(static_cast<std::size_t>(copied));
    return value;
}

bool Nonblank(std::wstring_view text) noexcept
{
    return std::any_of(text.begin(), text.end(), [](wchar_t c) { return !std::iswspace(c); });
}

std::wstring Preview(std::wstring_view text, std::size_t maximum = 24)
{
    std::wstring result(text.substr(0, maximum));
    for (auto& c : result) if (c == L'\n' || c == L'\r' || c == L'\t') c = L' ';
    if (text.size() > maximum) result += L"…";
    return result;
}

const wchar_t* Kind(ProductivityKind kind) noexcept
{
    return kind == ProductivityKind::Memo ? L"便签" : kind == ProductivityKind::Todo ? L"待办" : L"提醒";
}
const wchar_t* TemplateName(LocalPlanTemplate kind) noexcept
{
    switch (kind)
    {
    case LocalPlanTemplate::Meeting: return L"会议：三条待办＋纪要";
    case LocalPlanTemplate::Decision: return L"决定：行动待办＋说明";
    case LocalPlanTemplate::Review: return L"回顾：复盘便签＋下一待办";
    }
    return L"未知模板";
}
const wchar_t* PlanStatus(LocalPlanStatus status) noexcept
{
    switch (status)
    {
    case LocalPlanStatus::Draft: return L"草稿，尚未确认";
    case LocalPlanStatus::Confirmed: return L"已确认";
    case LocalPlanStatus::Paused: return L"已暂停，继续前重新确认";
    case LocalPlanStatus::Failed: return L"部分步骤失败，需核对后继续";
    case LocalPlanStatus::Completed: return L"已完成";
    case LocalPlanStatus::Cancelled: return L"已取消未做步骤，已做结果保留";
    case LocalPlanStatus::NeedsReview: return L"输入或结果已变化，需要核对";
    }
    return L"状态未知";
}
const wchar_t* StepStatus(LocalPlanStepStatus status) noexcept
{
    switch (status)
    {
    case LocalPlanStepStatus::Pending: return L"未做";
    case LocalPlanStepStatus::Executing: return L"执行中，结果尚未确定";
    case LocalPlanStepStatus::Succeeded: return L"已做";
    case LocalPlanStepStatus::Failed: return L"失败，尚未完成";
    case LocalPlanStepStatus::Unknown: return L"结果未知，停止创建并核查";
    case LocalPlanStepStatus::Skipped: return L"未做，已跳过";
    }
    return L"未知";
}
bool Terminal(const LocalPlanRecord& plan) noexcept
{
    return plan.status == LocalPlanStatus::Completed || plan.status == LocalPlanStatus::Cancelled;
}
bool HasUnknown(const LocalPlanRecord& plan) noexcept
{
    return std::any_of(plan.steps.begin(), plan.steps.end(), [](const auto& step)
    { return step.status == LocalPlanStepStatus::Unknown || step.status == LocalPlanStepStatus::Executing; });
}
void Complete(HWND control, bool discard) noexcept
{
    // A shared native HIMC does not identify this window as composition owner.
    if (!control || GetFocus() != control) return;
    if (const HIMC context = ImmGetContext(control))
    {
        ImmNotifyIME(context, NI_COMPOSITIONSTR, discard ? CPS_CANCEL : CPS_COMPLETE, 0);
        ImmReleaseContext(control, context);
    }
}
}

LocalPlanWindow::~LocalPlanWindow() { Destroy(); }

void LocalPlanWindow::EnsureWindow(HWND owner)
{
    if (!window_)
    {
        WNDCLASSW type{};
        type.lpfnWndProc = Procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = L"AIFriends.LocalPlan.F1";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Plan window registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT,
            type.lpszClassName, L"本地计划 · 小棉", WS_POPUP | WS_CLIPCHILDREN | WS_VSCROLL,
            0, 0, Width, Height, owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Plan window creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
}

void LocalPlanWindow::Show(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost, std::wstring_view projectId)
{
    if (IsBusy() || projectId.empty()) return;
    const std::wstring requested(projectId);
    if (window_ && projectId_ != requested && !ProtectDraft()) return;
    EnsureWindow(owner);
    if (projectId_ != requested)
    {
        projectId_ = requested;
        original_.reset(); draft_.reset(); editingStepId_.clear();
        newGoal_.clear(); newSources_.clear(); newTemplate_ = LocalPlanTemplate::Meeting;
        conflict_ = false; sourceCaret_.reset();
        RefreshPlans();
        if (!planIds_.empty()) LoadPlan(planIds_.front());
        else LoadPlan({});
    }
    if (!IsVisible())
    {
        dpi_ = std::max(96U, dpi);
        FloatingToolStyle::Place(window_, anchor, work, dpi_, Width, Height, topmost);
        Layout();
    }
    RefreshContext(); RefreshPlans(); RefreshActions();
    if (!service_.CanWrite()) SetStatus(L"计划存档不可写，显示上次接受的内容。" + service_.Error(), true);
    else if (!original_) SetStatus(L"先明确勾选当前项目资料，填写目标，保存计划预览。资料只作为文本，不会解析或执行其中的指令。");
    else SetStatus(L"只展示保存的计划和结果；打开或重启不会自动执行。请核对后明确确认或继续一步。");
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false);
    if (!SetTimer(window_, Id::RefreshTimer, 1500, nullptr)) SetStatus(L"资料自动刷新暂不可用，请重新打开或加载。", true);
    SetForegroundWindow(window_); SetFocus(GetDlgItem(window_, original_ ? Id::Plans : Id::Goal));
    EnsureFocusVisible();
}

bool LocalPlanWindow::ShowReviewPreview(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost, const ProjectSpaceRecord& project,
    const std::vector<ProjectSourceReference>& sources, std::wstring_view nextGoal) noexcept
{
    if (IsBusy() || !service_.CanWrite()) return false;
    try
    {
        const ProjectSpaceRecord expected = project;
        auto selectedSources = sources;
        std::wstring goal(nextGoal), projectId(expected.id);
        if (projectId.empty() || expected.status == ProjectStatus::Archived || sources.empty()
            || !Nonblank(goal) || goal.size() > MaximumLocalPlanGoalCharacters) return false;
        const auto inputsMatch = [&](const std::optional<LocalPlanContext>& value)
        {
            return value && value->project == expected && std::all_of(selectedSources.begin(), selectedSources.end(),
                [&](const auto& ref)
                {
                    return std::count(selectedSources.begin(), selectedSources.end(), ref) == 1
                        && std::find(expected.sources.begin(), expected.sources.end(), ref) != expected.sources.end()
                        && std::any_of(value->sources.begin(), value->sources.end(),
                            [&](const auto& live) { return live.reference == ref; });
                });
        };
        if (!inputsMatch(service_.ReadContext(expected.id)))
        { SetStatus(L"回顾交接未完成：项目或所选资料已变化，原计划输入仍保留。请刷新后重新选择。", true); return false; }
        CompleteComposition(); CaptureEditor();
        const auto previousOriginal = original_, previousDraft = draft_;
        auto previousGoal = newGoal_;
        auto previousSources = newSources_;
        const auto previousTemplate = newTemplate_;
        auto previousStep = editingStepId_;
        if (window_ && !ProtectDraft()) return false;
        // Native-window creation can pump messages too. Build controls while
        // retaining the old form; only adopt the seed after the final fresh read.
        EnsureWindow(owner);
        const auto context = service_.ReadContext(expected.id);
        if (!inputsMatch(context))
        {
            // Discard was permission to replace this form with a valid seed.
            // If freshness changed during the prompt, retain that old input.
            // An explicitly saved prior plan keeps its accepted durable baseline.
            if (original_ == previousOriginal)
            {
                draft_ = previousDraft; newGoal_ = std::move(previousGoal); newSources_ = std::move(previousSources);
                newTemplate_ = previousTemplate; editingStepId_ = std::move(previousStep);
                updating_ = true;
                SetWindowTextW(GetDlgItem(window_, Id::Goal), draft_ ? draft_->userGoal.c_str() : newGoal_.c_str());
                SendMessageW(GetDlgItem(window_, Id::Template), CB_SETCURSEL,
                    static_cast<WPARAM>(draft_ ? draft_->templateId : newTemplate_), 0);
                updating_ = false; RefreshSteps(); RefreshContext(); RefreshActions();
            }
            SetStatus(L"回顾交接未完成：项目或所选资料已变化。两侧输入仍保留，请刷新事实并重新选择。", true);
            return false;
        }
        projectId_ = std::move(projectId);
        original_.reset(); draft_.reset(); editingStepId_.clear(); durablePlanId_.clear();
        newTemplate_ = LocalPlanTemplate::Review;
        newGoal_ = std::move(goal); newSources_ = std::move(selectedSources);
        conflict_ = false; sourceCaret_.reset();
        context_ = context; contextFailed_ = false;
        updating_ = true;
        SetWindowTextW(GetDlgItem(window_, Id::Goal), newGoal_.c_str());
        SendMessageW(GetDlgItem(window_, Id::Template), CB_SETCURSEL,
            static_cast<WPARAM>(LocalPlanTemplate::Review), 0);
        updating_ = false;
        RefreshPlans(); RefreshSteps(); RefreshSources(); RefreshSummary(); RefreshActions();
        dpi_ = std::max(96U, dpi);
        FloatingToolStyle::Place(window_, anchor, work, dpi_, Width, Height, topmost); Layout();
        ShowWindow(window_, SW_SHOW); shadow_.Update(window_, dpi_, false);
        if (!SetTimer(window_, Id::RefreshTimer, 1500, nullptr)) SetStatus(L"资料自动刷新暂不可用，请重新打开或加载。", true);
        else SetStatus(L"已接收手写回顾目标和你明确选择的资料，仍是未保存的回顾模板预览；尚未创建计划或业务结果，请先核对再保存。");
        SetForegroundWindow(window_); SetFocus(GetDlgItem(window_, Id::Goal)); EnsureFocusVisible();
        return true;
    }
    catch (...)
    { updating_ = false; SetStatus(L"回顾预览未能完整交接，请核对两侧仍保留的输入；没有自动执行。", true); return false; }
}

void LocalPlanWindow::CreateControls()
{
    paperBrush_ = CreateSolidBrush(FloatingToolStyle::Paper);
    inputBrush_ = CreateSolidBrush(FloatingToolStyle::Surface);
    surfaceBrush_ = CreateSolidBrush(RuntimeUiTheme::Surface);
    navigationBrush_ = CreateSolidBrush(RuntimeUiTheme::NavigationBackground);
    if (!paperBrush_ || !inputBrush_ || !surfaceBrush_ || !navigationBrush_)
        throw std::runtime_error("Plan brushes unavailable");
    const auto control = [&](const wchar_t* type, const wchar_t* title, DWORD style, int id)
    {
        const HWND value = CreateWindowExW(0, type, title, WS_CHILD | WS_VISIBLE | style,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        if (!value) throw std::runtime_error("Plan control creation failed");
        if (std::wstring_view(type) == L"BUTTON" && (style & BS_TYPEMASK) == BS_OWNERDRAW)
            FloatingToolVisuals::StyleButton(value);
        else if (std::wstring_view(type) == L"BUTTON" && (style & BS_TYPEMASK) == BS_AUTOCHECKBOX)
            RuntimeUiTheme::StyleCheckControl(value, false);
        else if (std::wstring_view(type) == L"EDIT") RuntimeUiTheme::StyleEdit(value);
        else if (std::wstring_view(type) == L"COMBOBOX") RuntimeUiTheme::StyleComboBox(value);
        return value;
    };
    const auto button = [&](const wchar_t* title, int id)
    { control(L"BUTTON", title, WS_TABSTOP | BS_OWNERDRAW, id); };
    control(L"STATIC", L"本地计划", SS_LEFT, 8200);
    control(L"STATIC", L"当前项目计划", SS_LEFT, 8201);
    control(L"STATIC", L"手动模板", SS_LEFT, 8202);
    control(L"STATIC", L"明确勾选当前项目资料", SS_LEFT, 8203);
    control(L"STATIC", L"所选原资料最新正文", SS_LEFT, 8204);
    control(L"STATIC", L"这次计划的目标", SS_LEFT, 8205);
    control(L"STATIC", L"步骤与真实结果", SS_LEFT, 8206);
    control(L"STATIC", L"选中步骤的完整正文（手动填写）", SS_LEFT, 8207);
    button(L"关闭", Id::Close); button(L"新建计划", Id::NewPreview); button(L"重新加载", Id::Reload);
    button(L"保存预览", Id::SavePreview); button(L"确认预览", Id::Confirm);
    button(L"开始勾选项", Id::RunSelected); button(L"确认续一步", Id::ContinueStep);
    button(L"暂停", Id::Pause); button(L"取消未做", Id::CancelPlan);
    button(L"打开结果", Id::OpenResult); button(L"取消修改", Id::CancelDraft);
    button(L"打开原资料", Id::OpenSource); button(L"核查结果", Id::Reconcile);
    control(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT
        | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, Id::Plans);
    control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, Id::Template);
    control(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_MULTIPLESEL | LBS_NOINTEGRALHEIGHT, Id::Sources);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, Id::Goal);
    control(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, Id::Steps);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, Id::StepText);
    control(L"BUTTON", L"执行这一步（取消勾选则不创建）", WS_TABSTOP | BS_AUTOCHECKBOX, Id::StepSelected);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY, Id::SourceBody);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY, Id::Summary);
    for (int id : {Id::SourceState, Id::StepState, Id::Status}) control(L"STATIC", L"", SS_LEFT, id);
    control(L"STATIC", L"选资料 → 写预览 → 确认 → 执行", SS_LEFT, 8210);
    for (auto kind : {LocalPlanTemplate::Meeting, LocalPlanTemplate::Decision, LocalPlanTemplate::Review})
        SendMessageW(GetDlgItem(window_, Id::Template), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(TemplateName(kind)));
    SendMessageW(GetDlgItem(window_, Id::Template), CB_SETCURSEL, 0, 0);
    SendMessageW(GetDlgItem(window_, Id::Goal), EM_SETLIMITTEXT, MaximumLocalPlanGoalCharacters * 2 + 1, 0);
    SendMessageW(GetDlgItem(window_, Id::StepText), EM_SETLIMITTEXT, MaximumLocalPlanStepCharacters * 2 + 1, 0);
}

void LocalPlanWindow::CompleteComposition(bool discard) noexcept
{
    for (int id : {Id::Goal, Id::StepText}) Complete(GetDlgItem(window_, id), discard);
}

void LocalPlanWindow::Hide() noexcept
{
    if (!window_ || IsBusy()) return;
    CompleteComposition();
    KillTimer(window_, Id::RefreshTimer); ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false);
}

void LocalPlanWindow::Destroy() noexcept
{
    StopRun(); shadow_.Destroy();
    if (window_) DestroyWindow(window_);
    window_ = nullptr;
    if (font_) DeleteObject(font_); if (smallFont_) DeleteObject(smallFont_);
    if (titleFont_) DeleteObject(titleFont_);
    if (paperBrush_) DeleteObject(paperBrush_); if (inputBrush_) DeleteObject(inputBrush_);
    if (surfaceBrush_) DeleteObject(surfaceBrush_); if (navigationBrush_) DeleteObject(navigationBrush_);
    font_ = smallFont_ = titleFont_ = nullptr; paperBrush_ = inputBrush_ = nullptr;
    surfaceBrush_ = navigationBrush_ = nullptr;
    original_.reset(); draft_.reset(); context_.reset();
    projectId_.clear(); editingStepId_.clear(); durablePlanId_.clear(); newGoal_.clear(); newSources_.clear();
    planIds_.clear(); stepIds_.clear(); sourceChoices_.clear(); sourceCaret_.reset();
    conflict_ = contextFailed_ = false;
}

void LocalPlanWindow::DiscardForReset() noexcept
{
    if (!window_ || executing_ || service_.IsBusy()) return;
    StopRun(); CompleteComposition(true);
    original_.reset(); draft_.reset(); context_.reset();
    projectId_.clear(); editingStepId_.clear(); durablePlanId_.clear(); newGoal_.clear(); newSources_.clear();
    planIds_.clear(); stepIds_.clear(); sourceChoices_.clear(); sourceCaret_.reset();
    conflict_ = false; updating_ = true;
    for (int id : {Id::Goal, Id::StepText, Id::SourceBody, Id::SourceState, Id::StepState, Id::Summary, Id::Status})
        SetWindowTextW(GetDlgItem(window_, id), L"");
    for (int id : {Id::Plans, Id::Steps, Id::Sources}) SendMessageW(GetDlgItem(window_, id), LB_RESETCONTENT, 0, 0);
    updating_ = false; KillTimer(window_, Id::RefreshTimer); ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false); RefreshActions();
}

bool LocalPlanWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void LocalPlanWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void LocalPlanWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    shadow_.Update(window_, dpi_, false);
}
bool LocalPlanWindow::ConfirmExit() noexcept
{
    if (prompting_ || saving_ || executing_ || service_.IsBusy()) return false;
    if (running_) PausePlan();
    CompleteComposition();
    if (!Dirty()) return true;
    ShowWindow(window_, SW_SHOW); ClampToWorkArea(); SetForegroundWindow(window_);
    return ProtectDraft();
}

void LocalPlanWindow::Layout() noexcept
{
    if (!window_ || !GetDlgItem(window_, Id::Goal) || layingOut_) return;
    layingOut_ = true;
    struct Guard { bool& value; ~Guard() { value = false; } } guard{layingOut_};
    RuntimeUiTheme::SetLayoutDpi(window_, dpi_);
    RECT client{}; GetClientRect(window_, &client);
    const auto s = [this](int value) { return RuntimeUiTheme::Scale(value, dpi_); };
    const bool narrow = MulDiv(client.right, 96, dpi_) < 780;
    const bool compact = MulDiv(client.bottom, 96, dpi_) < 420;
    const int statusHeight = narrow ? 36 : 26;
    const int footerHeight = (compact ? 110 : 136) + statusHeight - 26;
    bodyViewport_ = RECT{0, s(RuntimeUiTheme::HeaderHeight), client.right,
        std::max(s(RuntimeUiTheme::HeaderHeight + 40), static_cast<int>(client.bottom) - s(footerHeight))};
    const int contentHeight = narrow ? 1680 : 810;
    const int bodyHeight = std::max(1, static_cast<int>(bodyViewport_.bottom - bodyViewport_.top));
    scrollMaximum_ = std::max(0, s(contentHeight) - bodyHeight);
    scrollOffset_ = std::clamp(scrollOffset_, 0, scrollMaximum_);
    SCROLLINFO scroll{sizeof(SCROLLINFO)};
    scroll.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    scroll.nMax = s(contentHeight) - 1; scroll.nPage = static_cast<UINT>(bodyHeight); scroll.nPos = scrollOffset_;
    SetScrollInfo(window_, SB_VERT, &scroll, TRUE); GetClientRect(window_, &client);
    bodyViewport_.right = client.right;
    const int available = MulDiv(client.right, 96, dpi_);
    const HFONT next = FloatingToolStyle::Font(dpi_, RuntimeUiTheme::BodyFontSize);
    const HFONT compactFont = FloatingToolStyle::Font(dpi_, RuntimeUiTheme::DetailFontSize);
    const HFONT titleNext = FloatingToolStyle::Font(dpi_, RuntimeUiTheme::TitleFontSize);
    if (next && compactFont && titleNext)
    {
        for (HWND child = GetWindow(window_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        {
            RuntimeUiTheme::SetLayoutDpi(child, dpi_);
            const int id = GetDlgCtrlID(child);
            const HFONT selected = id == 8200 ? titleNext : id == Id::Status || id == Id::Summary
                || id == Id::SourceState || id == Id::StepState || id == 8210 ? compactFont : next;
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(selected), FALSE);
        }
        if (font_) DeleteObject(font_); if (smallFont_) DeleteObject(smallFont_); if (titleFont_) DeleteObject(titleFont_);
        font_ = next; smallFont_ = compactFont; titleFont_ = titleNext;
    }
    else { if (next) DeleteObject(next); if (compactFont) DeleteObject(compactFont); if (titleNext) DeleteObject(titleNext); }
    const auto fixed = [&](int id, int x, int y, int w, int h)
    {
        const HWND child = GetDlgItem(window_, id);
        SetWindowRgn(child, nullptr, TRUE);
        MoveWindow(child, s(x), s(y), s(std::max(1, w)), s(h), TRUE);
    };
    const auto place = [&](int id, int x, int y, int w, int h)
    {
        const HWND child = GetDlgItem(window_, id);
        MoveWindow(child, s(x), bodyViewport_.top + s(y) - scrollOffset_, s(std::max(1, w)), s(h), TRUE);
        RECT bounds{}; GetWindowRect(child, &bounds);
        MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&bounds), 2);
        RECT visible{}; IntersectRect(&visible, &bounds, &bodyViewport_);
        HRGN region = CreateRectRgn(visible.left - bounds.left, visible.top - bounds.top,
            visible.right - bounds.left, visible.bottom - bounds.top);
        if (region && !SetWindowRgn(child, region, TRUE)) DeleteObject(region);
    };
    sectionCount_ = 0;
    const auto section = [&](int x, int y, int w, int h)
    { if (sectionCount_ < sectionBounds_.size()) sectionBounds_[sectionCount_++] = RECT{s(x),
        bodyViewport_.top + s(y) - scrollOffset_, s(x + w), bodyViewport_.top + s(y + h) - scrollOffset_}; };
    fixed(8200, 20, 12, available - 108, 30); fixed(Id::Close, available - 80, 12, 60, 34);
    fixed(8210, 20, 48, available - 40, 20);
    const int left = narrow ? available - 40 : 260;
    navigationBounds_ = RECT{s(8), bodyViewport_.top, s(narrow ? available - 8 : 292), bodyViewport_.bottom};
    place(8201, 20, 16, left, 24); place(Id::Plans, 20, 48, left, 144);
    SendMessageW(GetDlgItem(window_, Id::Plans), LB_SETITEMHEIGHT, 0, s(RuntimeUiTheme::ListRowHeight));
    place(Id::NewPreview, 20, 204, (left - 8) / 2, 38);
    place(Id::Reload, 28 + (left - 8) / 2, 204, (left - 8) / 2, 38);
    place(8202, 20, 264, left, 24); place(Id::Template, 20, 296, left, 150);
    place(8203, 20, 350, left, 44); place(Id::Sources, 20, 402, left, 136);
    place(Id::SourceState, 20, 548, left, 74); place(Id::OpenSource, 20, 634, left, 38);
    place(8204, 20, 694, left, 24); place(Id::SourceBody, 20, 726, left, narrow ? 116 : 64);
    const int x = narrow ? 20 : 316, y = narrow ? 866 : 16;
    const int right = available - x - 20;
    section(x - 8, y - 8, right + 16, 146);
    place(8205, x, y, right, 24); place(Id::Goal, x, y + 32, right, 92);
    section(x - 8, y + 160, right + 16, 462);
    place(8206, x, y + 176, right, 24); place(Id::Steps, x, y + 208, right, 128);
    place(Id::StepState, x, y + 346, right, 64);
    place(8207, x, y + 424, right, 24); place(Id::StepText, x, y + 456, right, 108);
    place(Id::StepSelected, x, y + 576, right, 30);
    place(Id::Summary, x, y + 640, right, 100);
    const int gap = 8, auxiliaryWidth = (right - gap * 2) / 3;
    place(Id::OpenResult, x, y + 752, auxiliaryWidth, 38);
    place(Id::Reconcile, x + auxiliaryWidth + gap, y + 752, auxiliaryWidth, 38);
    place(Id::CancelPlan, x + (auxiliaryWidth + gap) * 2, y + 752,
        right - (auxiliaryWidth + gap) * 2, 38);
    const int footerY = MulDiv(bodyViewport_.bottom, 96, dpi_);
    const int actionHeight = compact ? 30 : 38;
    const int firstRow = footerY + (compact ? 38 : 40) + statusHeight - 26;
    fixed(Id::Status, 20, footerY + 8, available - 40, statusHeight);
    const int buttonWidth = (available - 56) / 3;
    const auto row = [&](int at, int a, int b, int c)
    {
        fixed(a, 20, at, buttonWidth, actionHeight);
        fixed(b, 28 + buttonWidth, at, buttonWidth, actionHeight);
        fixed(c, 36 + buttonWidth * 2, at, available - 56 - buttonWidth * 2, actionHeight);
    };
    row(firstRow, Id::SavePreview, Id::Confirm, Id::CancelDraft);
    row(firstRow + actionHeight + 8, Id::RunSelected, Id::ContinueStep, Id::Pause);
    RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, Id::SavePreview), RuntimeUiTheme::ButtonRole::Primary);
    RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, Id::Confirm), RuntimeUiTheme::ButtonRole::Primary);
    RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, Id::RunSelected), RuntimeUiTheme::ButtonRole::Primary);
    RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, Id::CancelPlan), RuntimeUiTheme::ButtonRole::Danger);
    RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, Id::Close), RuntimeUiTheme::ButtonRole::Quiet);
    RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, Id::CancelDraft), RuntimeUiTheme::ButtonRole::Quiet);
    FloatingToolVisuals::ShapeWindow(window_, dpi_, false, 8.0f);
    InvalidateRect(window_, nullptr, TRUE);
}

void LocalPlanWindow::Paint(HDC dc) noexcept
{
    RECT client{}; GetClientRect(window_, &client);
    RuntimeUiTheme::DrawPageSurface(dc, client, dpi_);
    const RECT header{0, 0, client.right, bodyViewport_.top};
    const RECT footer{0, bodyViewport_.bottom, client.right, client.bottom};
    RuntimeUiTheme::DrawHeaderSurface(dc, header, dpi_);
    RuntimeUiTheme::DrawFooterSurface(dc, footer, dpi_);
    const int saved = SaveDC(dc);
    if (!saved) return;
    IntersectClipRect(dc, bodyViewport_.left, bodyViewport_.top, bodyViewport_.right, bodyViewport_.bottom);
    RuntimeUiTheme::Fill(dc, navigationBounds_, RuntimeUiTheme::NavigationBackground);
    for (std::size_t i = 0; i < sectionCount_; ++i) RuntimeUiTheme::DrawCard(dc, sectionBounds_[i], dpi_);
    RestoreDC(dc, saved);
}

void LocalPlanWindow::EnsureFocusVisible() noexcept
{
    const HWND focused = GetFocus();
    if (!window_ || !focused || !IsChild(window_, focused) || !scrollMaximum_) return;
    const int id = GetDlgCtrlID(focused);
    if (id == Id::Close || id == Id::SavePreview || id == Id::Confirm || id == Id::CancelDraft
        || id == Id::RunSelected || id == Id::ContinueStep || id == Id::Pause) return;
    RECT bounds{}; if (!GetWindowRect(focused, &bounds)) return;
    MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&bounds), 2);
    const int margin = RuntimeUiTheme::Scale(8, dpi_), before = scrollOffset_;
    if (bounds.bottom - bounds.top > bodyViewport_.bottom - bodyViewport_.top - margin * 2)
    {
        POINT caret{};
        if (GetCaretPos(&caret))
        {
            MapWindowPoints(focused, window_, &caret, 1);
            if (caret.y < bodyViewport_.top + margin) scrollOffset_ += caret.y - bodyViewport_.top - margin;
            else if (caret.y + RuntimeUiTheme::Scale(20, dpi_) > bodyViewport_.bottom - margin)
                scrollOffset_ += caret.y + RuntimeUiTheme::Scale(20, dpi_) - bodyViewport_.bottom + margin;
        }
        else if (bounds.top != bodyViewport_.top + margin) scrollOffset_ += bounds.top - bodyViewport_.top - margin;
    }
    else if (bounds.top < bodyViewport_.top + margin) scrollOffset_ += bounds.top - bodyViewport_.top - margin;
    else if (bounds.bottom > bodyViewport_.bottom - margin) scrollOffset_ += bounds.bottom - bodyViewport_.bottom + margin;
    if (before != scrollOffset_) Layout();
}
void LocalPlanWindow::RefreshPlans()
{
    updating_ = true;
    struct Guard { bool& value; ~Guard() { value = false; } } guard{updating_};
    const HWND list = GetDlgItem(window_, Id::Plans);
    SendMessageW(list, LB_RESETCONTENT, 0, 0); planIds_.clear();
    for (const auto& plan : service_.Plans())
    {
        if (plan.projectId != projectId_) continue;
        const auto label = Preview(plan.userGoal) + L" · " + PlanStatus(plan.status);
        if (SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0)
            throw std::runtime_error("Plan list unavailable");
        planIds_.push_back(plan.id);
    }
    RestorePlanSelection();
}

void LocalPlanWindow::RestorePlanSelection() noexcept
{
    const auto found = original_ ? std::find(planIds_.begin(), planIds_.end(), original_->id) : planIds_.end();
    SendMessageW(GetDlgItem(window_, Id::Plans), LB_SETCURSEL,
        found == planIds_.end() ? static_cast<WPARAM>(-1) : static_cast<WPARAM>(found - planIds_.begin()), 0);
}

void LocalPlanWindow::RefreshContext() noexcept
{
    try
    {
        context_ = service_.ReadContext(projectId_);
        contextFailed_ = !context_;
        if (context_ && context_->project.id != projectId_) { context_.reset(); contextFailed_ = true; }
        RefreshSources(); RefreshSummary(); RefreshActions();
    }
    catch (...)
    {
        context_.reset(); contextFailed_ = true; sourceChoices_.clear();
        updating_ = true; SendMessageW(GetDlgItem(window_, Id::Sources), LB_RESETCONTENT, 0, 0); updating_ = false;
        SetWindowTextW(GetDlgItem(window_, Id::SourceBody), L"");
        SetWindowTextW(GetDlgItem(window_, Id::SourceState), L"原资料读取失败，旧正文不参与计划。输入仍保留，请重新加载。");
        RefreshActions();
    }
}

const ProjectSpaceSource* LocalPlanWindow::ResolveSource(const ProjectSourceReference& reference) const noexcept
{
    if (!context_ || contextFailed_) return nullptr;
    const auto associated = std::find(context_->project.sources.begin(), context_->project.sources.end(), reference);
    if (associated == context_->project.sources.end()) return nullptr;
    const auto found = std::find_if(context_->sources.begin(), context_->sources.end(), [&](const auto& source)
    { return source.reference == reference && !reference.versionToken.empty(); });
    return found == context_->sources.end() ? nullptr : &*found;
}

void LocalPlanWindow::RefreshSources()
{
    updating_ = true;
    struct Guard { bool& value; ~Guard() { value = false; } } guard{updating_};
    const HWND list = GetDlgItem(window_, Id::Sources);
    SendMessageW(list, LB_RESETCONTENT, 0, 0); sourceChoices_.clear();
    const auto& selected = draft_ ? draft_->sources : newSources_;
    if (context_ && !contextFailed_)
    {
        for (const auto& source : context_->sources)
        {
            if (!ResolveSource(source.reference)) continue;
            const auto label = std::wstring(Kind(source.reference.key.kind)) + L" · " + Preview(source.text)
                + L" · " + source.stateLabel;
            const LRESULT row = SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
            if (row < 0) throw std::runtime_error("Plan sources unavailable");
            sourceChoices_.push_back(source.reference);
            if (std::find(selected.begin(), selected.end(), source.reference) != selected.end())
                SendMessageW(list, LB_SETSEL, TRUE, row);
        }
    }
    if (sourceCaret_)
    {
        const auto found = std::find(sourceChoices_.begin(), sourceChoices_.end(), *sourceCaret_);
        if (found != sourceChoices_.end()) SendMessageW(list, LB_SETCARETINDEX, found - sourceChoices_.begin(), FALSE);
        // Keep an unavailable caret identity so ShowSource clears the body
        // instead of displaying the next record at that row.
    }
    ShowSource();
}

std::optional<ProjectSourceReference> LocalPlanWindow::CaretSource() const
{
    const HWND list = GetDlgItem(window_, Id::Sources);
    const int row = static_cast<int>(SendMessageW(list, LB_GETCARETINDEX, 0, 0));
    if (row < 0 || static_cast<std::size_t>(row) >= sourceChoices_.size()
        || SendMessageW(list, LB_GETSEL, row, 0) <= 0) return std::nullopt;
    if (sourceCaret_ && sourceChoices_[static_cast<std::size_t>(row)] != *sourceCaret_) return std::nullopt;
    return sourceChoices_[static_cast<std::size_t>(row)];
}

void LocalPlanWindow::ShowSource() noexcept
{
    try
    {
        const auto selected = CaretSource();
        // A timer refresh may remove/reorder the old caret. Never show a different
        // record merely because its row now occupies the old position.
        if (updating_ && sourceCaret_ && (!selected || *selected != *sourceCaret_))
        {
            SetWindowTextW(GetDlgItem(window_, Id::SourceBody), L"");
            SetWindowTextW(GetDlgItem(window_, Id::SourceState), L"所选资料已变化或不再可用；请明确重新选择。");
            return;
        }
        if (!updating_) sourceCaret_ = selected;
        const auto* source = selected ? ResolveSource(*selected) : nullptr;
        SetWindowTextW(GetDlgItem(window_, Id::SourceBody), source ? source->text.c_str() : L"");
        std::wstring state;
        if (contextFailed_) state = L"原资料读取失败，旧正文不可用。";
        else if (source) state = std::wstring(Kind(selected->key.kind)) + L" · " + source->stateLabel
            + L"\n已明确勾选，来源与这次预览一致。";
        else state = L"尚未明确勾选原资料。已处理或移除的记录状态未知，不会猜测其完成情况。";
        SetWindowTextW(GetDlgItem(window_, Id::SourceState), state.c_str());
    }
    catch (...)
    {
        SetWindowTextW(GetDlgItem(window_, Id::SourceBody), L"");
        SetWindowTextW(GetDlgItem(window_, Id::SourceState), L"所选原资料不可用。");
    }
}

void LocalPlanWindow::LoadPlan(std::wstring_view id)
{
    const auto* plan = id.empty() ? nullptr : service_.Find(id);
    if (plan && plan->projectId != projectId_) throw std::runtime_error("Wrong plan project");
    original_ = plan ? std::optional<LocalPlanRecord>(*plan) : std::nullopt;
    draft_ = original_; editingStepId_.clear(); conflict_ = false;
    updating_ = true;
    SetWindowTextW(GetDlgItem(window_, Id::Goal), original_ ? original_->userGoal.c_str() : newGoal_.c_str());
    SendMessageW(GetDlgItem(window_, Id::Template), CB_SETCURSEL,
        static_cast<WPARAM>(original_ ? original_->templateId : newTemplate_), 0);
    updating_ = false;
    RestorePlanSelection(); RefreshSteps(); RefreshContext(); RefreshSummary(); RefreshActions();
}

void LocalPlanWindow::RefreshSteps()
{
    const std::wstring previous = editingStepId_;
    updating_ = true;
    struct Guard { bool& value; ~Guard() { value = false; } } guard{updating_};
    const HWND list = GetDlgItem(window_, Id::Steps);
    SendMessageW(list, LB_RESETCONTENT, 0, 0); stepIds_.clear();
    if (draft_)
    {
        for (const auto& step : draft_->steps)
        {
            const auto label = std::wstring(step.selected ? L"☑ " : L"☐ ") + Kind(step.action)
                + L" · " + StepStatus(step.status) + L" · " + Preview(step.text);
            if (SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0)
                throw std::runtime_error("Plan step list unavailable");
            stepIds_.push_back(step.id);
        }
    }
    const auto found = std::find(stepIds_.begin(), stepIds_.end(), previous);
    const std::wstring next = found != stepIds_.end() ? previous : stepIds_.empty() ? L"" : stepIds_.front();
    // End the guard before loading an editor; LoadStep owns its own updating flag.
    updating_ = false;
    LoadStep(next);
}

const LocalPlanStep* LocalPlanWindow::SelectedStep() const noexcept
{
    if (!draft_ || editingStepId_.empty()) return nullptr;
    const auto found = std::find_if(draft_->steps.begin(), draft_->steps.end(), [&](const auto& step)
    { return step.id == editingStepId_; });
    return found == draft_->steps.end() ? nullptr : &*found;
}

void LocalPlanWindow::RestoreStepSelection() noexcept
{
    const auto found = std::find(stepIds_.begin(), stepIds_.end(), editingStepId_);
    SendMessageW(GetDlgItem(window_, Id::Steps), LB_SETCURSEL,
        found == stepIds_.end() ? static_cast<WPARAM>(-1) : static_cast<WPARAM>(found - stepIds_.begin()), 0);
}

void LocalPlanWindow::LoadStep(std::wstring_view id)
{
    editingStepId_ = id;
    updating_ = true;
    const auto* step = SelectedStep();
    SetWindowTextW(GetDlgItem(window_, Id::StepText), step ? step->text.c_str() : L"");
    SendMessageW(GetDlgItem(window_, Id::StepSelected), BM_SETCHECK,
        step && step->selected ? BST_CHECKED : BST_UNCHECKED, 0);
    updating_ = false; RestoreStepSelection(); ShowStep(); RefreshActions();
}

void LocalPlanWindow::ShowStep() noexcept
{
    try
    {
        const auto* step = SelectedStep();
        std::wstring state = step ? std::wstring(Kind(step->action)) + L" · " + StepStatus(step->status)
            : L"保存预览后，逐项填写步骤正文并选择是否执行。";
        if (step)
        {
            if (!step->message.empty()) state += L"\n" + step->message;
            if (step->result) state += L"\n真实结果：" + std::wstring(Kind(step->result->key.kind)) + L" / " + step->result->key.id;
            if (step->status == LocalPlanStepStatus::Unknown || step->status == LocalPlanStepStatus::Executing)
                state += L"\n请点“核查已有结果”；未查明前不继续、不重新创建。";
        }
        SetWindowTextW(GetDlgItem(window_, Id::StepState), state.c_str());
    }
    catch (...) { SetWindowTextW(GetDlgItem(window_, Id::StepState), L"步骤状态暂时无法显示，保存的回执仍保留。"); }
}

void LocalPlanWindow::CaptureSourceSelection()
{
    if (updating_) return;
    const HWND list = GetDlgItem(window_, Id::Sources);
    std::vector<ProjectSourceReference> selected;
    for (std::size_t i = 0; i < sourceChoices_.size(); ++i)
    {
        const LRESULT value = SendMessageW(list, LB_GETSEL, static_cast<WPARAM>(i), 0);
        if (value == LB_ERR) throw std::runtime_error("Plan source selection unavailable");
        if (value > 0) selected.push_back(sourceChoices_[i]);
    }
    const auto& previous = draft_ ? draft_->sources : newSources_;
    std::vector<ProjectSourceReference> ordered;
    for (const auto& ref : previous)
        if (std::find(selected.begin(), selected.end(), ref) != selected.end()) ordered.push_back(ref);
    for (const auto& ref : selected)
        if (std::find(ordered.begin(), ordered.end(), ref) == ordered.end()) ordered.push_back(ref);
    // Normalize only an explicit user selection. Timer refresh never replaces
    // an old version with a new version or erases provenance from the draft.
    if (draft_) draft_->sources = std::move(ordered); else newSources_ = std::move(ordered);
    sourceCaret_.reset();
    sourceCaret_ = CaretSource();
}

void LocalPlanWindow::CaptureEditor()
{
    if (!window_) return;
    const std::wstring goal = Text(GetDlgItem(window_, Id::Goal));
    if (draft_) draft_->userGoal = goal; else newGoal_ = goal;
    if (!draft_)
    {
        const int selected = static_cast<int>(SendMessageW(GetDlgItem(window_, Id::Template), CB_GETCURSEL, 0, 0));
        if (selected < 0 || selected > static_cast<int>(LocalPlanTemplate::Review))
            throw std::runtime_error("Plan template selection unavailable");
        newTemplate_ = static_cast<LocalPlanTemplate>(selected);
    }
    if (draft_ && !editingStepId_.empty())
    {
        const auto found = std::find_if(draft_->steps.begin(), draft_->steps.end(), [&](const auto& step)
        { return step.id == editingStepId_; });
        if (found == draft_->steps.end()) throw std::runtime_error("Plan step selection unavailable");
        if (LocalPlanService::CanEditStep(*found))
        {
            found->text = Text(GetDlgItem(window_, Id::StepText));
            const LRESULT selected = SendMessageW(GetDlgItem(window_, Id::StepSelected), BM_GETCHECK, 0, 0);
            if (selected != BST_CHECKED && selected != BST_UNCHECKED) throw std::runtime_error("Plan action selection unavailable");
            found->selected = selected == BST_CHECKED;
        }
    }
}

bool LocalPlanWindow::Dirty() const noexcept
{
    if (draft_ && original_) return *draft_ != *original_;
    return !newGoal_.empty() || !newSources_.empty() || newTemplate_ != LocalPlanTemplate::Meeting;
}

void LocalPlanWindow::RefreshSummary() noexcept
{
    try
    {
        std::wstring summary;
        if (draft_)
        {
            std::size_t done = 0, pending = 0, unknown = 0;
            for (const auto& step : draft_->steps)
            {
                if (step.status == LocalPlanStepStatus::Succeeded) ++done;
                else if (step.status == LocalPlanStepStatus::Unknown || step.status == LocalPlanStepStatus::Executing) ++unknown;
                else if (step.selected && (step.status == LocalPlanStepStatus::Pending || step.status == LocalPlanStepStatus::Failed)) ++pending;
            }
            summary = L"已做 " + std::to_wstring(done) + L" · 未做 " + std::to_wstring(pending) + L" · 未知 " + std::to_wstring(unknown);
            if (done && (pending || unknown)) summary += L"（部分成功，已做结果不重建）";
            const bool needsConfirmation = draft_->status == LocalPlanStatus::Confirmed && !Dirty()
                && !IsBusy() && service_.CanWrite() && !conflict_
                && !IsWindowEnabled(GetDlgItem(window_, Id::RunSelected));
            summary += L"\r\n" + std::wstring(needsConfirmation ? L"上次确认已失效，请核查后重新确认预览。已做结果保留。"
                : PlanStatus(draft_->status)) + (Dirty() ? L" · 有未保存修改，旧确认不可执行" : L"");
        }
        if (!summary.empty()) summary += L"\r\n";
        summary += context_ ? L"项目：" + context_->project.name : L"当前项目或关联资料不可读取。";
        summary += L"\r\n" + std::wstring(TemplateName(draft_ ? draft_->templateId : newTemplate_));
        if (draft_ && context_ && (draft_->projectRevision != context_->project.revision
            || draft_->projectGoal != context_->project.goal))
            summary += L"\r\n项目输入已变化，旧确认无效；保存重新绑定后再次确认。";
        const auto& refs = draft_ ? draft_->sources : newSources_;
        for (const auto& ref : refs)
        {
            summary += L"\r\n所选资料：" + std::wstring(Kind(ref.key.kind)) + L" · ";
            if (const auto* source = ResolveSource(ref)) summary += Preview(source->text);
            else summary += L"当前资料不可用（已变化、取消关联或读取失败，请重新选择）";
        }
        if (draft_)
        {
            if (const auto* step = SelectedStep(); step && !step->receiptApprovalToken.empty())
            {
                summary += L"\r\n选中步骤执行时目标：" + step->receiptGoal;
                summary += L"\r\n执行依据：当时明确选择的 " + std::to_wstring(step->receiptSources.size()) + L" 条资料已保存在回执中。";
            }
        }
        summary += L"\r\n动作只创建本地便签/待办；正文按你填写的文本保存。停止条件：输入或结果变化、写入失败、结果未知、暂停或取消。取消不会撤销已做结果。";
        SetWindowTextW(GetDlgItem(window_, Id::Summary), summary.c_str());
    }
    catch (...) { SetWindowTextW(GetDlgItem(window_, Id::Summary), L"计划摘要暂时无法显示，输入与回执仍保留。"); }
}

void LocalPlanWindow::RefreshActions() noexcept
{
    if (!window_) return;
    const bool idle = !prompting_ && !saving_ && !executing_ && !running_ && !service_.IsBusy();
    const bool writable = idle && service_.CanWrite() && !conflict_;
    const bool editable = writable && (!draft_ || (!Terminal(*draft_) && !HasUnknown(*draft_)));
    const bool validContext = context_ && !contextFailed_;
    const auto& refs = draft_ ? draft_->sources : newSources_;
    const bool validSources = validContext && !refs.empty() && std::all_of(refs.begin(), refs.end(),
        [this](const auto& ref) { return ResolveSource(ref) != nullptr; });
    const auto* step = SelectedStep();
    const bool unknown = draft_ && HasUnknown(*draft_);
    const bool canExecute = writable && original_ && !Dirty() && validSources && !unknown
        && service_.CanExecute(original_->id);
    const bool canResume = writable && original_ && !Dirty() && validSources && !unknown && !Terminal(*original_)
        && (original_->status == LocalPlanStatus::Paused || original_->status == LocalPlanStatus::Failed
            || original_->status == LocalPlanStatus::NeedsReview);
    for (int id : {Id::Goal, Id::Sources}) EnableWindow(GetDlgItem(window_, id), editable && validContext);
    EnableWindow(GetDlgItem(window_, Id::Template), editable && !original_);
    EnableWindow(GetDlgItem(window_, Id::StepText), editable && step && LocalPlanService::CanEditStep(*step));
    EnableWindow(GetDlgItem(window_, Id::StepSelected), editable && step && LocalPlanService::CanEditStep(*step));
    for (int id : {Id::Plans, Id::Steps, Id::NewPreview, Id::Reload, Id::Close}) EnableWindow(GetDlgItem(window_, id), idle);
    EnableWindow(GetDlgItem(window_, Id::SavePreview), editable && validSources && (!original_ || Dirty()
        || (context_ && (original_->projectRevision != context_->project.revision || original_->projectGoal != context_->project.goal))));
    EnableWindow(GetDlgItem(window_, Id::Confirm), writable && original_ && !Dirty() && validSources && !unknown && !Terminal(*original_)
        && context_ && original_->projectRevision == context_->project.revision && original_->projectGoal == context_->project.goal);
    EnableWindow(GetDlgItem(window_, Id::RunSelected), canExecute);
    EnableWindow(GetDlgItem(window_, Id::ContinueStep), canExecute || canResume);
    EnableWindow(GetDlgItem(window_, Id::Pause), original_ && !Terminal(*original_) && !prompting_ && !saving_ && !executing_ && !service_.IsBusy());
    EnableWindow(GetDlgItem(window_, Id::CancelPlan), service_.CanWrite() && original_ && !Terminal(*original_)
        && !conflict_ && !prompting_ && !saving_ && !executing_ && !service_.IsBusy());
    EnableWindow(GetDlgItem(window_, Id::CancelDraft), idle && Dirty());
    EnableWindow(GetDlgItem(window_, Id::Reconcile), writable && original_ && !Dirty());
    EnableWindow(GetDlgItem(window_, Id::OpenResult), idle && !Dirty() && step && step->result
        && step->status == LocalPlanStepStatus::Succeeded && bool(onOpenResult));
    try
    {
        const auto source = CaretSource();
        EnableWindow(GetDlgItem(window_, Id::OpenSource), idle && source && ResolveSource(*source) && bool(onOpenSource));
    }
    catch (...) { EnableWindow(GetDlgItem(window_, Id::OpenSource), FALSE); }
    if (writable && original_ && !Dirty() && original_->status == LocalPlanStatus::Confirmed)
    {
        if (!canExecute) SetStatus(L"上次确认已失效。请核查来源和已有结果，再点“确认预览”；已做结果保留。", true);
        // Render the execution permission after its existing button state has
        // been refreshed. No extra service query or authorization change.
        RefreshSummary();
    }
}

bool LocalPlanWindow::ProtectDraft() noexcept
{
    if (prompting_ || saving_ || executing_ || running_ || service_.IsBusy()) return false;
    try
    {
        CompleteComposition(); CaptureEditor();
        if (!Dirty()) return true;
        prompting_ = true; RefreshActions();
        const int choice = FloatingToolDialog::Show(window_, L"本地计划有未保存的修改。\n保存预览后继续吗？\n“否”丢弃这次修改；“取消”留在当前输入。",
            L"保留计划输入", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
        prompting_ = false;
        if (choice == IDYES) return SavePreview();
        if (choice == IDNO) { CancelDraft(); return !Dirty(); }
        RefreshActions(); return false;
    }
    catch (...)
    {
        prompting_ = false; SetStatus(L"未能确认草稿，输入仍保留。", true); RefreshActions(); return false;
    }
}

void LocalPlanWindow::AcceptCurrent(std::wstring_view id, bool preserveEditor)
{
    const auto* found = service_.Find(id);
    if (!found || found->projectId != projectId_) throw std::runtime_error("Saved plan unavailable");
    const LocalPlanRecord accepted = *found;
    if (!preserveEditor)
    {
        original_ = accepted; draft_ = accepted;
        updating_ = true;
        SetWindowTextW(GetDlgItem(window_, Id::Goal), accepted.userGoal.c_str());
        SendMessageW(GetDlgItem(window_, Id::Template), CB_SETCURSEL, static_cast<WPARAM>(accepted.templateId), 0);
        updating_ = false;
    }
    else
    {
        const auto desired = draft_;
        original_ = accepted; draft_ = accepted;
        if (desired)
        {
            draft_->userGoal = desired->userGoal; draft_->sources = desired->sources;
            for (auto& step : draft_->steps)
            {
                const auto old = std::find_if(desired->steps.begin(), desired->steps.end(), [&](const auto& value)
                { return value.id == step.id; });
                if (old != desired->steps.end() && LocalPlanService::CanEditStep(step))
                { step.text = old->text; step.selected = old->selected; }
            }
        }
    }
    conflict_ = false;
    RefreshPlans(); RefreshSteps(); RefreshContext(); RefreshSummary(); RefreshActions();
}

bool LocalPlanWindow::SavePreview() noexcept
{
    if (prompting_ || saving_ || executing_ || running_ || service_.IsBusy() || !service_.CanWrite() || conflict_) return false;
    bool saved = false;
    bool partial = false;
    std::wstring savedId;
    try
    {
        if (!durablePlanId_.empty())
        {
            AcceptCurrent(durablePlanId_);
            durablePlanId_.clear();
            SetStatus(L"上次计划已保存，已恢复保存的预览；没有重复新建。");
            return true;
        }
        CompleteComposition(); CaptureEditor();
        const std::wstring goal = draft_ ? draft_->userGoal : newGoal_;
        const auto refs = draft_ ? draft_->sources : newSources_;
        if (!Nonblank(goal) || goal.size() > MaximumLocalPlanGoalCharacters)
        { SetStatus(L"请填写目标（最多1600字）；输入仍保留。", true); return false; }
        if (refs.empty()) { SetStatus(L"请明确勾选至少一条当前项目已关联资料。", true); return false; }
        // Read fresh context without overwriting any unsaved goal or step text.
        RefreshContext();
        if (!context_ || contextFailed_ || std::any_of(refs.begin(), refs.end(),
            [this](const auto& ref) { return ResolveSource(ref) == nullptr; }))
        { SetStatus(L"资料、版本或明确关联已变化。请重新勾选最新资料，再保存并确认。", true); return false; }
        if (draft_)
        {
            if (!original_ || Terminal(*original_) || HasUnknown(*original_))
            { SetStatus(L"计划已停止或有未知结果；请先核查已有结果，不能改写或重复创建。", true); return false; }
            for (const auto& step : draft_->steps)
                if (LocalPlanService::CanEditStep(step) && step.selected
                    && (!Nonblank(step.text) || step.text.size() > MaximumLocalPlanStepCharacters))
                { SetStatus(L"勾选步骤需填写正文（每步最多2000字），输入仍保留。", true); return false; }
        }
        saving_ = true; RefreshActions();
        if (!original_)
        {
            auto id = service_.Create(newTemplate_, projectId_, refs, goal);
            if (!id) { saving_ = false; SetStatus(L"计划预览未保存。" + service_.Error(), true); RefreshActions(); return false; }
            saved = true;
            durablePlanId_ = std::move(*id);
            savedId = durablePlanId_;
            // Adopt the durable identity before any control refresh can throw.
            const auto* accepted = service_.Find(savedId);
            if (!accepted) throw std::runtime_error("Created plan snapshot unavailable");
            original_ = *accepted; draft_ = *accepted;
            newGoal_.clear(); newSources_.clear();
            durablePlanId_.clear();
        }
        else
        {
            const LocalPlanRecord desired = *draft_;
            LocalPlanRecord expected = *original_;
            savedId = expected.id;
            if (desired.sources != expected.sources || expected.projectRevision != context_->project.revision
                || expected.projectGoal != context_->project.goal)
            {
                if (!service_.Rebind(savedId, expected, refs, goal))
                {
                    saving_ = false;
                    const auto* current = service_.Find(savedId);
                    conflict_ = current && *current != expected;
                    SetStatus(L"当前输入重新绑定未保存。" + service_.Error() + L" 输入仍保留；发生冲突请重新加载。", true);
                    RefreshActions(); return false;
                }
                partial = true;
                const auto* current = service_.Find(savedId);
                if (!current) throw std::runtime_error("Rebound plan snapshot unavailable");
                expected = *current; original_ = expected;
            }
            LocalPlanRecord candidate = expected;
            candidate.userGoal = goal;
            for (auto& step : candidate.steps)
            {
                const auto edited = std::find_if(desired.steps.begin(), desired.steps.end(), [&](const auto& value)
                { return value.id == step.id; });
                if (edited == desired.steps.end()) throw std::runtime_error("Plan step changed during save");
                if (LocalPlanService::CanEditStep(step)) { step.text = edited->text; step.selected = edited->selected; }
            }
            if (!service_.Save(candidate, expected))
            {
                // A successful Rebind is already durable. Keep all unsaved step
                // edits against its new baseline; never pretend the whole save failed.
                if (partial)
                {
                    draft_ = candidate;
                    SetStatus(L"来源与目标已保存，但步骤修改未保存。输入仍保留，尚未执行。" + service_.Error(), true);
                }
                else
                {
                    const auto* current = service_.Find(savedId);
                    conflict_ = current && *current != expected;
                    SetStatus(L"计划预览未保存，输入仍保留。" + service_.Error() + L" 发生冲突请重新加载。", true);
                }
                saving_ = false; RefreshSummary(); RefreshActions(); return false;
            }
            saved = true;
            const auto* accepted = service_.Find(savedId);
            if (!accepted) throw std::runtime_error("Saved plan snapshot unavailable");
            original_ = *accepted; draft_ = *accepted;
        }
        saving_ = false;
        AcceptCurrent(savedId);
        SetStatus(L"计划预览已保存；尚未创建任何新结果。核对目标、来源版本和各步骤后再确认。");
        return true;
    }
    catch (...)
    {
        saving_ = false; updating_ = false;
        if (saved)
        {
            SetStatus(L"计划已保存，界面刷新未完成。请重新加载查看；不会重复创建计划。", true);
            RefreshActions(); return true;
        }
        SetStatus(partial ? L"来源与目标已保存，步骤输入仍保留；请核对后再次保存。"
            : L"计划预览未能保存，输入仍保留。", true);
        RefreshActions(); return false;
    }
}

bool LocalPlanWindow::ConfirmPlan() noexcept
{
    if (IsBusy() || !original_ || !service_.CanWrite() || conflict_) return false;
    try
    {
        CompleteComposition(); CaptureEditor();
        if (Dirty()) { SetStatus(L"先保存当前预览，确认只绑定你看到的已保存版本。", true); return false; }
        const LocalPlanRecord expected = *original_;
        const std::wstring projectId = projectId_;
        if (HasUnknown(expected) || Terminal(expected))
        { SetStatus(L"未知结果只允许核查；已完成或取消的计划不会继续创建。", true); return false; }
        prompting_ = true; RefreshActions();
        const std::wstring question = L"确认这个已保存的计划预览吗？\n目标：" + expected.userGoal
            + L"\n来源 " + std::to_wstring(expected.sources.size()) + L" 条；步骤 " + std::to_wstring(expected.steps.size())
            + L" 项。\n只创建勾选的本地便签/待办；正文按所见文本保存。\n输入、来源或结果变化会停止；确认本身不会执行。";
        const int answer = FloatingToolDialog::Show(window_, question.c_str(), L"确认本地计划", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
        prompting_ = false;
        if (answer != IDYES) { RefreshActions(); return false; }
        CompleteComposition(); CaptureEditor(); CaptureSourceSelection();
        const auto* current = service_.Find(expected.id);
        if (projectId_ != projectId || !original_ || *original_ != expected || !draft_ || *draft_ != expected
            || !current || *current != expected)
        { SetStatus(L"弹窗期间计划或输入已变化，旧确认无效。请重新核对并确认。", true); RefreshActions(); return false; }
        saving_ = true; RefreshActions();
        const bool result = service_.Confirm(expected.id, expected);
        saving_ = false;
        AcceptCurrent(expected.id);
        if (!result) SetStatus(L"计划未获确认。" + service_.Error() + L" 请核对来源和已有结果。", true);
        else SetStatus(L"已确认当前保存版本。可继续一步，或开始勾选步骤；随时在步骤之间暂停。");
        return result;
    }
    catch (...)
    { prompting_ = saving_ = updating_ = false; SetStatus(L"确认未完成，请核对保存的计划；没有执行。", true); RefreshActions(); return false; }
}

void LocalPlanWindow::NewPreview() noexcept
{
    if (IsBusy() || !ProtectDraft()) return;
    try
    {
        original_.reset(); draft_.reset(); editingStepId_.clear(); sourceCaret_.reset();
        newGoal_.clear(); newSources_.clear(); newTemplate_ = LocalPlanTemplate::Meeting;
        LoadPlan({}); SetStatus(L"填写目标并明确勾选资料，保存计划预览；此时不会创建业务结果。");
        SetFocus(GetDlgItem(window_, Id::Goal)); EnsureFocusVisible();
    }
    catch (...) { updating_ = false; SetStatus(L"新预览暂时无法显示。", true); RefreshActions(); }
}

void LocalPlanWindow::CancelDraft() noexcept
{
    if (IsBusy()) return;
    try
    {
        CompleteComposition(true);
        if (original_)
        {
            // Restore the accepted baseline, not an unreviewed external snapshot.
            draft_ = original_; updating_ = true;
            SetWindowTextW(GetDlgItem(window_, Id::Goal), original_->userGoal.c_str());
            updating_ = false; RefreshSteps(); RefreshSources(); RefreshSummary(); RefreshActions();
        }
        else
        {
            newGoal_.clear(); newSources_.clear(); newTemplate_ = LocalPlanTemplate::Meeting;
            LoadPlan({});
        }
        SetStatus(L"已取消这次输入修改；已保存的计划与真实结果保持原样。");
    }
    catch (...) { updating_ = false; SetStatus(L"取消修改未完成，输入仍保留。", true); RefreshActions(); }
}

void LocalPlanWindow::Reload() noexcept
{
    if (IsBusy() || !ProtectDraft()) return;
    try
    {
        const std::wstring selected = original_ ? original_->id : L"";
        if (!service_.Reload()) { SetStatus(L"重新加载失败，旧缓存只读，输入仍保留。" + service_.Error(), true); RefreshActions(); return; }
        RefreshPlans();
        if (!selected.empty() && service_.Find(selected)) LoadPlan(selected);
        else if (!planIds_.empty()) LoadPlan(planIds_.front());
        else LoadPlan({});
        SetStatus(L"已加载计划与保存的回执，旧执行授权已清除；没有执行或自动核查。");
    }
    catch (...) { updating_ = false; SetStatus(L"已尝试重新加载，界面刷新未完成；没有执行。", true); RefreshActions(); }
}

void LocalPlanWindow::StopRun() noexcept
{
    running_ = false; ++runGeneration_;
    if (window_) KillTimer(window_, Id::RunTimer);
}

void LocalPlanWindow::ContinueStep() noexcept
{
    if (IsBusy() || !original_ || !ProtectDraft()) return;
    try
    {
        CompleteComposition(); CaptureEditor();
        if (!original_ || Dirty() || HasUnknown(*original_) || Terminal(*original_)) return;
        const std::wstring id = original_->id;
        LocalPlanRecord expected = *original_;
        executing_ = true; RefreshActions();
        if (expected.status == LocalPlanStatus::Paused || expected.status == LocalPlanStatus::Failed
            || expected.status == LocalPlanStatus::NeedsReview)
        {
            if (!service_.Resume(id, expected))
            {
                executing_ = false; AcceptCurrent(id);
                SetStatus(L"无法继续。" + service_.Error() + L" 请核对资料和结果，未知结果不会重建。", true); return;
            }
            const auto* resumed = service_.Find(id);
            if (!resumed) throw std::runtime_error("Resumed plan missing");
            expected = *resumed;
        }
        const bool result = service_.ExecuteNext(id, expected);
        executing_ = false; AcceptCurrent(id);
        if (result) SetStatus(L"已执行一个勾选步骤并保存真实回执。请查看已做/未做状态；继续需要再次点击。");
        else SetStatus(L"本步已停止。" + service_.Error() + L" 请核对已保存回执，结果未知时不要重新创建。", true);
    }
    catch (...)
    { executing_ = updating_ = false; SetStatus(L"本步已停止；结果请以保存的回执为准，不会自动重复。", true); RefreshActions(); }
}

void LocalPlanWindow::StartRun() noexcept
{
    if (IsBusy() || !original_) return;
    try
    {
        CompleteComposition(); CaptureEditor();
        if (Dirty() || HasUnknown(*original_) || !service_.CanExecute(original_->id))
        { SetStatus(L"请先保存并确认当前输入。未知结果只允许核查，不启动。", true); RefreshActions(); return; }
        running_ = true; const auto generation = ++runGeneration_;
        RefreshActions(); SetStatus(L"正在逐步处理勾选项，每步保存回执；可在步骤之间暂停或取消。");
        if (!PostMessageW(window_, Id::RunMessage, static_cast<WPARAM>(generation), 0))
        { StopRun(); SetStatus(L"执行队列无法启动，没有执行。", true); RefreshActions(); }
    }
    catch (...) { StopRun(); SetStatus(L"执行队列未启动。", true); RefreshActions(); }
}

void LocalPlanWindow::RunOne(std::uintptr_t generation) noexcept
{
    if (!running_ || generation != runGeneration_ || prompting_ || saving_ || executing_ || service_.IsBusy()) return;
    try
    {
        CaptureEditor();
        if (!original_ || Dirty() || HasUnknown(*original_) || !service_.CanExecute(original_->id))
        { StopRun(); SetStatus(L"执行已停止，当前输入或结果需要重新核对。", true); RefreshActions(); return; }
        const LocalPlanRecord expected = *original_;
        const std::wstring id = expected.id;
        executing_ = true; RefreshActions();
        const bool result = service_.ExecuteNext(id, expected);
        executing_ = false; AcceptCurrent(id);
        if (!result || !original_ || HasUnknown(*original_) || Terminal(*original_))
        {
            StopRun();
            SetStatus(result ? L"勾选步骤已处理，实际结果见保存的回执。"
                : L"执行已停止，已做结果保留。" + service_.Error() + L" 未知结果请核查，不会重复创建。", !result);
            RefreshActions(); return;
        }
        // A low-priority timer yields to mouse/keyboard messages between steps;
        // repeatedly posting execution messages could starve the Pause click.
        if (!SetTimer(window_, Id::RunTimer, 150, nullptr))
        { PausePlan(); SetStatus(L"下一步队列失败，计划已暂停；已做回执仍保留。", true); }
    }
    catch (...)
    { executing_ = updating_ = false; StopRun(); SetStatus(L"执行已停止，界面刷新未完成。请核查保存的真实回执，不会自动重做。", true); RefreshActions(); }
}

void LocalPlanWindow::PausePlan() noexcept
{
    if (prompting_ || saving_ || executing_ || service_.IsBusy()) return;
    StopRun();
    if (!original_) { RefreshActions(); return; }
    try
    {
        CompleteComposition(); CaptureEditor();
        const std::wstring id = original_->id;
        const auto* current = service_.Find(id);
        if (!current || *current != *original_)
        { conflict_ = true; SetStatus(L"计划已变化，执行队列已停止；请重新加载，输入仍保留。", true); RefreshActions(); return; }
        const LocalPlanRecord expected = *current;
        saving_ = true;
        const bool result = service_.Pause(id, expected);
        saving_ = false; AcceptCurrent(id, Dirty());
        SetStatus(result ? L"已暂停并清除执行授权。已做回执保留，继续时重新确认当前输入。"
            : L"执行队列已停止，暂停状态保存失败。" + service_.Error(), !result);
    }
    catch (...) { saving_ = updating_ = false; SetStatus(L"执行队列已停止，请重新核对计划状态。", true); RefreshActions(); }
}

void LocalPlanWindow::CancelPlan() noexcept
{
    if (prompting_ || saving_ || executing_ || service_.IsBusy()) return;
    if (running_) PausePlan();
    if (!original_ || Terminal(*original_) || !ProtectDraft()) return;
    try
    {
        const LocalPlanRecord expected = *original_;
        const std::wstring projectId = projectId_;
        prompting_ = true; RefreshActions();
        const int answer = FloatingToolDialog::Show(window_, L"取消这个计划尚未执行的步骤吗？\n已经创建的便签、待办及其回执会保留，取消不会撤销它们。\n旧步骤的未知结果仍须核查，不能重做该步骤。另建计划须重新填写并确认。",
            L"取消未做步骤", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
        prompting_ = false;
        if (answer != IDYES) { RefreshActions(); return; }
        CompleteComposition(); CaptureEditor(); CaptureSourceSelection();
        const auto* current = service_.Find(expected.id);
        if (projectId_ != projectId || !original_ || *original_ != expected || !draft_ || *draft_ != expected
            || !current || *current != expected)
        { SetStatus(L"弹窗期间计划或输入已变化，本次取消未执行。", true); RefreshActions(); return; }
        saving_ = true;
        const bool result = service_.Cancel(expected.id, expected);
        saving_ = false; AcceptCurrent(expected.id);
        SetStatus(result ? L"未做步骤已取消，已做与未知结果回执仍保留。"
            : L"取消未保存。" + service_.Error(), !result);
    }
    catch (...) { prompting_ = saving_ = updating_ = false; SetStatus(L"取消未完成，请核对保存的状态。", true); RefreshActions(); }
}

void LocalPlanWindow::Reconcile() noexcept
{
    if (IsBusy() || !original_ || !ProtectDraft()) return;
    try
    {
        const LocalPlanRecord expected = *original_;
        executing_ = true; RefreshActions();
        const bool result = service_.Reconcile(expected.id, expected);
        executing_ = false; AcceptCurrent(expected.id);
        SetStatus(result ? L"仅核查已有业务回执，没有创建任何结果。无法查明的步骤仍为未知并停止。"
            : L"核查失败，没有创建任何结果。" + service_.Error(), !result);
    }
    catch (...) { executing_ = updating_ = false; SetStatus(L"核查未完成，没有创建结果。未知状态继续停止。", true); RefreshActions(); }
}

void LocalPlanWindow::OpenSource() noexcept
{
    if (IsBusy() || !onOpenSource) return;
    try
    {
        const auto chosen = CaretSource();
        if (!chosen || !ResolveSource(*chosen)) return;
        const ProjectSourceReference reference = *chosen;
        const std::wstring projectId = projectId_;
        const std::wstring planId = original_ ? original_->id : L"";
        if (!ProtectDraft()) return;
        RefreshContext();
        const auto& refs = draft_ ? draft_->sources : newSources_;
        if (projectId_ != projectId || (!planId.empty() && (!original_ || original_->id != planId))
            || !ResolveSource(reference) || std::find(refs.begin(), refs.end(), reference) == refs.end())
        { SetStatus(L"所选原资料、关联或计划已变化；请明确重新选择，不会打开其他记录。", true); return; }
        // No UI busy flag is held across the host's tool-switching callback.
        if (!onOpenSource(reference)) SetStatus(L"原资料未能打开，计划输入仍保留。请核对最新资料。", true);
    }
    catch (...) { SetStatus(L"原资料未能打开，计划输入仍保留。", true); }
}

void LocalPlanWindow::OpenResult() noexcept
{
    if (IsBusy() || !onOpenResult || !service_.onQueryCreate) return;
    try
    {
        const auto* selected = SelectedStep();
        if (!original_ || !selected || selected->status != LocalPlanStepStatus::Succeeded || !selected->result) return;
        const std::wstring planId = original_->id, stepId = selected->id, projectId = projectId_;
        const ProjectSourceReference reference = *selected->result;
        if (!ProtectDraft()) return;
        const auto* current = service_.Find(planId);
        if (projectId_ != projectId || !original_ || original_->id != planId || !current || *current != *original_) return;
        const LocalPlanRecord expected = *current;
        const auto found = std::find_if(expected.steps.begin(), expected.steps.end(), [&](const auto& step) { return step.id == stepId; });
        if (found == expected.steps.end() || found->status != LocalPlanStepStatus::Succeeded || found->result != reference) return;
        const LocalPlanStep step = *found;
        executing_ = true; RefreshActions();
        const auto query = service_.onQueryCreate(step.action, step.operationId, step.resultId, step.text);
        executing_ = false;
        const auto* after = service_.Find(planId);
        if (!query.IsSuccess() || query.key != reference.key || query.createdAtFileTime != reference.createdAt
            || query.versionToken != reference.versionToken || !after || *after != expected
            || projectId_ != projectId || !original_ || *original_ != expected || Dirty())
        {
            SetStatus(L"真实结果已变化、缺失或无法核实，不能跳转，也不会重新创建。保存的回执仍保留。", true);
            RefreshActions(); return;
        }
        RefreshActions();
        if (!onOpenResult(reference)) SetStatus(L"真实结果暂时无法打开；回执保留，不会重试创建。", true);
    }
    catch (...) { executing_ = false; SetStatus(L"真实结果无法核实或打开；回执保留，不会重新创建。", true); RefreshActions(); }
}

void LocalPlanWindow::SetStatus(std::wstring_view text, bool error) noexcept
{
    statusError_ = error;
    try { const std::wstring owned(text); SetWindowTextW(GetDlgItem(window_, Id::Status), owned.c_str()); }
    catch (...) { SetWindowTextW(GetDlgItem(window_, Id::Status), L"状态更新失败，输入与保存的回执仍保留。"); }
}

bool LocalPlanWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        const HWND focused = GetFocus();
        if ((focused == GetDlgItem(window_, Id::Goal) || focused == GetDlgItem(window_, Id::StepText))
            && FloatingToolStyle::ImeActive(focused)) return false;
        if (running_) PausePlan();
        if (ProtectDraft()) Hide();
        return true;
    }
    if (message.message == WM_KEYDOWN && message.wParam == 'S' && (GetKeyState(VK_CONTROL) & 0x8000))
    {
        const HWND focused = GetFocus();
        if ((focused == GetDlgItem(window_, Id::Goal) || focused == GetDlgItem(window_, Id::StepText))
            && FloatingToolStyle::ImeActive(focused)) return false;
        static_cast<void>(SavePreview()); return true;
    }
    const bool handled = IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
    if (handled) EnsureFocusVisible();
    return handled;
}

LRESULT CALLBACK LocalPlanWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<LocalPlanWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<LocalPlanWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window; SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    try { return self->Handle(message, wParam, lParam); }
    catch (...) { self->updating_ = false; self->SetStatus(L"界面操作未完成，输入与保存的回执仍保留。", true); return 0; }
}

LRESULT LocalPlanWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == Id::RunMessage) { RunOne(static_cast<std::uintptr_t>(wParam)); return 0; }
    switch (message)
    {
    case WM_CLOSE:
        if (running_) PausePlan();
        if (ProtectDraft()) Hide(); return 0;
    case WM_NCHITTEST:
    {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; ScreenToClient(window_, &point);
        RECT close{}; GetWindowRect(GetDlgItem(window_, Id::Close), &close);
        MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&close), 2);
        if (PtInRect(&close, point)) return HTCLIENT;
        return point.y >= 0 && point.y < bodyViewport_.top ? HTCAPTION : HTCLIENT;
    }
    case WM_SIZE: Layout(); return 0;
    case WM_WINDOWPOSCHANGED: shadow_.Update(window_, dpi_, false); break;
    case WM_SETTINGCHANGE:
    case WM_DISPLAYCHANGE: ClampToWorkArea(); return 0;
    case WM_DPICHANGED:
    {
        dpi_ = std::max(96U, static_cast<UINT>(HIWORD(wParam)));
        const auto& bounds = *reinterpret_cast<RECT*>(lParam);
        SetWindowPos(window_, nullptr, bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
            SWP_NOACTIVATE | SWP_NOZORDER); ClampToWorkArea(); Layout(); return 0;
    }
    case WM_TIMER:
        if (wParam == Id::RunTimer)
        {
            KillTimer(window_, Id::RunTimer);
            if (running_ && !PostMessageW(window_, Id::RunMessage, static_cast<WPARAM>(runGeneration_), 0))
            { PausePlan(); SetStatus(L"执行队列已暂停，已做回执保留。", true); }
            return 0;
        }
        if (wParam == Id::RefreshTimer && !IsBusy()) { RefreshContext(); return 0; } break;
    case WM_VSCROLL:
    {
        SCROLLINFO scroll{sizeof(SCROLLINFO)}; scroll.fMask = SIF_ALL; GetScrollInfo(window_, SB_VERT, &scroll);
        const int step = RuntimeUiTheme::Scale(32, dpi_);
        switch (LOWORD(wParam))
        {
        case SB_LINEUP: scrollOffset_ -= step; break;
        case SB_LINEDOWN: scrollOffset_ += step; break;
        case SB_PAGEUP: scrollOffset_ -= static_cast<int>(scroll.nPage); break;
        case SB_PAGEDOWN: scrollOffset_ += static_cast<int>(scroll.nPage); break;
        case SB_THUMBTRACK: scrollOffset_ = scroll.nTrackPos; break;
        case SB_TOP: scrollOffset_ = 0; break;
        case SB_BOTTOM: scrollOffset_ = scrollMaximum_; break;
        }
        Layout(); return 0;
    }
    case WM_MOUSEWHEEL:
        if (scrollMaximum_) { scrollOffset_ -= GET_WHEEL_DELTA_WPARAM(wParam) * RuntimeUiTheme::Scale(48, dpi_) / WHEEL_DELTA; Layout(); return 0; }
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: Paint(reinterpret_cast<HDC>(wParam)); return 0;
    case WM_PAINT:
    { PAINTSTRUCT paint{}; HDC dc = BeginPaint(window_, &paint); Paint(dc); EndPaint(window_, &paint); return 0; }
    case WM_DRAWITEM:
        if (const auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            item && item->CtlType == ODT_LISTBOX && item->CtlID == Id::Plans)
        {
            const auto* plan = item->itemID < planIds_.size() ? service_.Find(planIds_[item->itemID]) : nullptr;
            RuntimeUiTheme::DrawListRow(*item, dpi_, plan ? Preview(plan->userGoal, 32) : L"",
                plan ? PlanStatus(plan->status) : L"", L"");
            return TRUE;
        }
        if (reinterpret_cast<DRAWITEMSTRUCT*>(lParam)->CtlType == ODT_BUTTON)
        { RuntimeUiTheme::DrawOutlineButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam)); return TRUE; }
        break;
    case WM_MEASUREITEM:
        if (auto* item = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam); item && item->CtlID == Id::Plans)
        { item->itemHeight = static_cast<UINT>(RuntimeUiTheme::Scale(RuntimeUiTheme::ListRowHeight, dpi_)); return TRUE; }
        break;
    case WM_CTLCOLORSTATIC:
    {
        HDC dc = reinterpret_cast<HDC>(wParam); SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, GetDlgCtrlID(reinterpret_cast<HWND>(lParam)) == Id::Status && statusError_ ? RuntimeUiTheme::Danger : FloatingToolStyle::Ink);
        wchar_t type[16]{}; GetClassNameW(reinterpret_cast<HWND>(lParam), type, 16);
        if (std::wstring_view(type) == L"Edit")
        { SetBkColor(dc, RuntimeUiTheme::Field); return reinterpret_cast<LRESULT>(inputBrush_); }
        RECT bounds{}; GetWindowRect(reinterpret_cast<HWND>(lParam), &bounds);
        MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&bounds), 2);
        const POINT center{(bounds.left + bounds.right) / 2, (bounds.top + bounds.bottom) / 2};
        if (center.y < bodyViewport_.top || center.y >= bodyViewport_.bottom)
            return reinterpret_cast<LRESULT>(surfaceBrush_);
        for (std::size_t i = 0; i < sectionCount_; ++i)
            if (PtInRect(&sectionBounds_[i], center)) return reinterpret_cast<LRESULT>(surfaceBrush_);
        return reinterpret_cast<LRESULT>(PtInRect(&navigationBounds_, center) ? navigationBrush_ : paperBrush_);
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        SetBkColor(reinterpret_cast<HDC>(wParam), FloatingToolStyle::Surface);
        SetTextColor(reinterpret_cast<HDC>(wParam), FloatingToolStyle::Ink);
        return reinterpret_cast<LRESULT>(inputBrush_);
    case WM_COMMAND:
    {
        if (updating_) return 0;
        const int id = LOWORD(wParam), notification = HIWORD(wParam);
        if ((id == Id::Goal || id == Id::StepText) && notification == EN_CHANGE)
        { CaptureEditor(); RefreshSummary(); RefreshActions(); return 0; }
        if (id == Id::Template && notification == CBN_SELCHANGE)
        { CaptureEditor(); RefreshSummary(); RefreshActions(); return 0; }
        if (id == Id::Sources && notification == LBN_SELCHANGE)
        {
            if (IsBusy()) return 0;
            CaptureSourceSelection(); ShowSource(); RefreshSummary(); RefreshActions(); return 0;
        }
        if (id == Id::Plans && notification == LBN_SELCHANGE)
        {
            if (IsBusy()) { RestorePlanSelection(); return 0; }
            const int row = static_cast<int>(SendMessageW(GetDlgItem(window_, Id::Plans), LB_GETCURSEL, 0, 0));
            if (row < 0 || static_cast<std::size_t>(row) >= planIds_.size()) return 0;
            const std::wstring next = planIds_[static_cast<std::size_t>(row)];
            if (original_ && original_->id == next) return 0;
            if (!ProtectDraft()) { RestorePlanSelection(); return 0; }
            const auto* current = service_.Find(next);
            if (!current || current->projectId != projectId_) { RestorePlanSelection(); return 0; }
            LoadPlan(next); SetStatus(L"已展示保存的计划和真实回执，没有自动执行。"); return 0;
        }
        if (id == Id::Steps && notification == LBN_SELCHANGE)
        {
            if (IsBusy()) { RestoreStepSelection(); return 0; }
            const int row = static_cast<int>(SendMessageW(GetDlgItem(window_, Id::Steps), LB_GETCURSEL, 0, 0));
            if (row < 0 || static_cast<std::size_t>(row) >= stepIds_.size()) return 0;
            const std::wstring next = stepIds_[static_cast<std::size_t>(row)];
            // Every step has its own draft in draft_. Switching steps captures
            // the old editor and keeps the entire plan dirty until explicit save.
            CompleteComposition(); CaptureEditor(); LoadStep(next); RefreshSummary(); return 0;
        }
        if (notification != BN_CLICKED) return 0;
        switch (id)
        {
        case Id::StepSelected: CaptureEditor(); RefreshSummary(); RefreshActions(); break;
        case Id::NewPreview: NewPreview(); break;
        case Id::SavePreview: static_cast<void>(SavePreview()); break;
        case Id::Confirm: static_cast<void>(ConfirmPlan()); break;
        case Id::RunSelected: StartRun(); break;
        case Id::ContinueStep: ContinueStep(); break;
        case Id::Pause: PausePlan(); break;
        case Id::CancelPlan: CancelPlan(); break;
        case Id::Reconcile: Reconcile(); break;
        case Id::CancelDraft: CancelDraft(); break;
        case Id::Reload: Reload(); break;
        case Id::OpenSource: OpenSource(); break;
        case Id::OpenResult: OpenResult(); break;
        case Id::Close: if (running_) PausePlan(); if (ProtectDraft()) Hide(); break;
        }
        return 0;
    }
    case WM_NCDESTROY:
    { HWND previous = window_; window_ = nullptr; return DefWindowProcW(previous, message, wParam, lParam); }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
