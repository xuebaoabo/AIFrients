#include "platform/windows/ProjectSpaceWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/FloatingToolDialog.h"

#include <Windowsx.h>
#include <bcrypt.h>
#include <algorithm>
#include <array>
#include <cwctype>
#include <limits>
#include <stdexcept>
#include <utility>

namespace
{
namespace Id = ProjectSpaceControl;
constexpr UINT_PTR RefreshTimer = 7150;
constexpr int Width = 980, Height = 840;

std::wstring Text(HWND control)
{
    const int length = GetWindowTextLengthW(control);
    std::wstring value(static_cast<std::size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(control, value.data(), length + 1);
    if (copied != length) throw std::runtime_error("Project editor read failed");
    value.resize(static_cast<std::size_t>(copied));
    return value;
}

bool Nonblank(std::wstring_view text) noexcept
{
    return std::any_of(text.begin(), text.end(), [](wchar_t c) { return !std::iswspace(c); });
}

std::wstring Preview(std::wstring_view text, std::size_t maximum = 32)
{
    std::wstring value(text.substr(0, maximum));
    for (auto& c : value) if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
    if (text.size() > maximum) value += L"…";
    return value;
}

const wchar_t* KindName(ProductivityKind kind) noexcept
{
    switch (kind)
    {
    case ProductivityKind::Memo: return L"备忘";
    case ProductivityKind::Todo: return L"待办";
    case ProductivityKind::Reminder: return L"提醒";
    }
    return L"记录";
}

const wchar_t* FactStateName(ProjectFactSourceState state) noexcept
{
    switch (state)
    {
    case ProjectFactSourceState::Current: return L"当前来源与明确关联版本一致。";
    case ProjectFactSourceState::Changed: return L"来源已变化；这里是仍明确关联的当前原文。交接前请在编辑页更新关联版本。";
    case ProjectFactSourceState::Missing: return L"来源已处理或移除，状态未知；没有旧正文副本。";
    case ProjectFactSourceState::Replaced: return L"同名记录身份已变化，不能读取替换记录的正文。";
    case ProjectFactSourceState::Unreadable: return L"来源暂不可读取；不能用旧正文或旧完成数代替。";
    case ProjectFactSourceState::Unlinked: return L"历史出处已取消关联，仅保留出处状态；不能打开或用于计划。";
    case ProjectFactSourceState::Handwritten: return L"用户手写的项目决定，没有外部来源。";
    case ProjectFactSourceState::HistoricalVersion: return L"决定依据的是历史版本；出处仍明确关联，可定位当前原文，历史依据不会被改写。";
    }
    return L"来源状态未知。";
}

void CompleteEditorComposition(HWND control, bool discard = false) noexcept
{
    // Native editors can share a HIMC. Only the focused editor owns the current
    // composition; querying a hidden editor's shared context cannot prove it.
    if (!control || GetFocus() != control) return;
    const HIMC context = ImmGetContext(control);
    if (context)
    {
        ImmNotifyIME(context, NI_COMPOSITIONSTR, discard ? CPS_CANCEL : CPS_COMPLETE, 0);
        ImmReleaseContext(control, context);
    }
}
}

std::wstring ComputeProjectSpaceSourceVersion(std::wstring_view created,
    std::wstring_view updated, std::wstring_view text, bool completed, std::uint64_t due) noexcept
{
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    // The hash object must outlive catch-path BCryptDestroyHash as well.
    std::vector<unsigned char> object;
    try
    {
        if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
            return {};
        DWORD objectLength = 0, copied = 0;
        if (BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH,
            reinterpret_cast<PUCHAR>(&objectLength), sizeof(objectLength), &copied, 0) < 0)
            throw std::runtime_error("Project source hash length unavailable");
        object.resize(objectLength);
        if (BCryptCreateHash(algorithm, &hash, object.data(), objectLength, nullptr, 0, 0) < 0)
            throw std::runtime_error("Project source hash creation failed");
        const auto feed = [&](const void* data, std::size_t length)
        {
            if (length > std::numeric_limits<ULONG>::max()
                || BCryptHashData(hash, reinterpret_cast<PUCHAR>(const_cast<void*>(data)),
                    static_cast<ULONG>(length), 0) < 0)
                throw std::runtime_error("Project source hash input failed");
        };
        const auto field = [&](std::wstring_view value)
        {
            const auto length = static_cast<std::uint64_t>(value.size());
            feed(&length, sizeof(length));
            if (!value.empty()) feed(value.data(), value.size() * sizeof(wchar_t));
        };
        constexpr char domain[] = "xiaomian-project-source-v1";
        feed(domain, sizeof(domain));
        field(created); field(updated); field(text);
        const unsigned char completedByte = completed ? 1 : 0;
        feed(&completedByte, sizeof(completedByte)); feed(&due, sizeof(due));
        std::array<unsigned char, 32> digest{};
        if (BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) < 0)
            throw std::runtime_error("Project source hash completion failed");
        BCryptDestroyHash(hash); hash = nullptr;
        BCryptCloseAlgorithmProvider(algorithm, 0); algorithm = nullptr;
        constexpr wchar_t hexadecimal[] = L"0123456789abcdef";
        std::wstring result;
        result.reserve(digest.size() * 2);
        for (const auto byte : digest)
        {
            result += hexadecimal[byte >> 4]; result += hexadecimal[byte & 15];
        }
        return result;
    }
    catch (...)
    {
        if (hash) BCryptDestroyHash(hash);
        if (algorithm) BCryptCloseAlgorithmProvider(algorithm, 0);
        return {};
    }
}

ProjectSpaceWindow::~ProjectSpaceWindow() { Destroy(); }

void ProjectSpaceWindow::Show(HWND owner, const RECT& anchor, const RECT& work,
    UINT dpi, bool topmost)
{
    if (IsBusy()) return;
    if (!window_)
    {
        WNDCLASSW type{};
        type.lpfnWndProc = Procedure;
        type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.lpszClassName = L"AIFriends.ProjectSpace.F1";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Project window registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT,
            type.lpszClassName, L"项目空间 · 小棉", WS_POPUP | WS_CLIPCHILDREN | WS_VSCROLL,
            0, 0, Width, Height, owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Project window creation failed");
        try { CreateControls(); }
        catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
        RefreshProjectList();
        if (!store_.Projects().empty()) LoadProject(store_.Projects().front().id);
        else LoadProject({});
    }
    if (!IsVisible())
    {
        dpi_ = std::max(96U, dpi);
        FloatingToolStyle::Place(window_, anchor, work, dpi_, Width, Height, topmost);
        Layout();
    }
    ReadSources();
    RefreshActions();
    if (!store_.CanWrite()) SetStatus(store_.Projects().empty() ? store_.Error()
        : L"项目存档不可写；本页显示上次接受的内容。" + store_.Error(), true);
    else if (!original_ && !creating_)
        SetStatus(L"还没有项目。点“新建项目”，写下名字和目标，再保存。关联来源和决定只保存在本地项目空间。");
    ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false);
    if (!SetTimer(window_, RefreshTimer, 1500, nullptr))
        SetStatus(L"自动刷新暂不可用；重新打开页面可刷新来源。", true);
    SetForegroundWindow(window_);
    SetFocus(GetDlgItem(window_, creating_ ? Id::Name : Id::Projects));
    EnsureFocusVisible();
}

void ProjectSpaceWindow::CreateControls()
{
    paperBrush_ = CreateSolidBrush(FloatingToolStyle::Paper);
    inputBrush_ = CreateSolidBrush(FloatingToolStyle::Surface);
    surfaceBrush_ = CreateSolidBrush(RuntimeUiTheme::Surface);
    navigationBrush_ = CreateSolidBrush(RuntimeUiTheme::NavigationBackground);
    if (!paperBrush_ || !inputBrush_ || !surfaceBrush_ || !navigationBrush_)
        throw std::runtime_error("Project window brushes unavailable");
    const auto control = [&](const wchar_t* type, const wchar_t* text, DWORD style, int id)
    {
        HWND result = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        if (!result) throw std::runtime_error("Project control creation failed");
        if (std::wstring_view(type) == L"BUTTON") FloatingToolVisuals::StyleButton(result);
        else if (std::wstring_view(type) == L"EDIT") RuntimeUiTheme::StyleEdit(result);
        else if (std::wstring_view(type) == L"COMBOBOX") RuntimeUiTheme::StyleComboBox(result);
        return result;
    };
    const auto button = [&](const wchar_t* text, int id)
    { return control(L"BUTTON", text, WS_TABSTOP | BS_OWNERDRAW, id); };
    button(L"关闭", Id::Close); button(L"新建项目", Id::NewProject);
    button(L"保存项目", Id::SaveProject); button(L"删除项目", Id::DeleteProject);
    button(L"重新加载", Id::Reload); button(L"撤销上次", Id::Undo);
    button(L"取消修改", Id::CancelDraft);
    button(L"本地计划", Id::LocalPlan);
    button(L"事实回顾", Id::ReviewView); button(L"返回编辑", Id::EditingView);
    button(L"刷新事实", Id::ReviewRefresh); button(L"打开出处", Id::ReviewOpenSource);
    button(L"交接回顾预览", Id::ReviewHandoff);
    control(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, Id::ReviewFacts);
    control(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_MULTIPLESEL | LBS_NOINTEGRALHEIGHT, Id::ReviewSources);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY, Id::ReviewBody);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY, Id::ReviewSummary);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, Id::ReviewNextGoal);
    control(L"STATIC", L"", SS_LEFT, Id::ReviewState);
    control(L"STATIC", L"明确勾选用于下一步的当前资料", SS_LEFT, 7240);
    control(L"STATIC", L"下一目标（手写未保存）\n交接后请在计划页保存", SS_LEFT, 7241);
    control(L"STATIC", L"选中事实的当前正文", SS_LEFT, 7242);
    control(L"STATIC", L"当前项目事实与决定", SS_LEFT, 7243);
    control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, Id::Search);
    button(L"清除", Id::ClearSearch);
    control(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT
        | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS, Id::Projects);
    control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, Id::Name);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, Id::Goal);
    control(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, Id::ProjectStatus);
    control(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, Id::AvailableSources);
    button(L"关联", Id::LinkSource);
    control(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, Id::LinkedSources);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY, Id::SourceBody);
    control(L"STATIC", L"", SS_LEFT, Id::SourceState);
    button(L"取消关联", Id::UnlinkSource); button(L"打开原记录", Id::OpenSource);
    button(L"更新关联版本", Id::ReconfirmSource);
    control(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, Id::Decisions);
    control(L"EDIT", L"", WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL, Id::DecisionText);
    control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, Id::DecisionStatus);
    control(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, Id::DecisionSource);
    button(L"新决定", Id::NewDecision); button(L"保存决定", Id::SaveDecision);
    button(L"删除决定", Id::DeleteDecision);
    button(L"定位决定来源", Id::LocateDecisionSource);
    control(L"STATIC", L"", SS_LEFT, Id::DecisionState);
    control(L"STATIC", L"", SS_LEFT, Id::Status);
    constexpr const wchar_t* titles[]{L"项目空间", L"我的项目", L"项目名称", L"项目目标",
        L"项目状态", L"关联已有记录", L"原记录当前内容", L"项目决定", L"决定正文", L"决定状态与来源"};
    for (int i = 0; i < 10; ++i) labels_.push_back(control(L"STATIC", titles[i], SS_LEFT, 7200 + i));
    control(L"STATIC", L"集中查看项目资料、待办进度与决定。", SS_LEFT, 7270);
    control(L"STATIC", L"", SS_LEFT, Id::AssociationHint);
    control(L"STATIC", L"还没有项目\n先新建项目并保存\n再选择记录并关联", SS_CENTER, 7250);
    control(L"STATIC", L"暂无关联。请从上方选择现有记录。", SS_CENTER, 7251);
    control(L"STATIC", L"暂无决定。点“新决定”记录你的选择。", SS_CENTER, 7252);
    for (const auto* label : {L"进行中", L"已完成", L"已归档"})
        SendMessageW(GetDlgItem(window_, Id::ProjectStatus), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    for (const auto* label : {L"当前有效", L"已被替代"})
        SendMessageW(GetDlgItem(window_, Id::DecisionStatus), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    SendMessageW(GetDlgItem(window_, Id::DecisionSource), CB_ADDSTRING, 0,
        reinterpret_cast<LPARAM>(L"用户手写（无外部来源）"));
    for (int id : {Id::ProjectStatus, Id::DecisionStatus, Id::DecisionSource})
        SendMessageW(GetDlgItem(window_, id), CB_SETCURSEL, 0, 0);
    SendMessageW(GetDlgItem(window_, Id::Name), EM_SETLIMITTEXT, 161, 0);
    SendMessageW(GetDlgItem(window_, Id::Goal), EM_SETLIMITTEXT, 8193, 0);
    SendMessageW(GetDlgItem(window_, Id::DecisionText), EM_SETLIMITTEXT, 8193, 0);
    SendMessageW(GetDlgItem(window_, Id::Search), EM_SETLIMITTEXT, 256, 0);
    SendMessageW(GetDlgItem(window_, Id::ReviewNextGoal), EM_SETLIMITTEXT, 3201, 0);
    SendMessageW(GetDlgItem(window_, Id::Search), EM_SETCUEBANNER, TRUE,
        reinterpret_cast<LPARAM>(L"搜索本项目已关联资料与决定…"));
    SendMessageW(GetDlgItem(window_, Id::AvailableSources), CB_SETCUEBANNER, 0,
        reinterpret_cast<LPARAM>(L"明确选择要关联的现有备忘、待办或提醒"));
}

void ProjectSpaceWindow::Hide() noexcept
{
    if (!window_ || IsBusy()) return;
    // Tool switching retains this surface's live form without a save or discard.
    // Explicit close and process exit protect the form separately.
    for (int id : {Id::Name, Id::Goal, Id::DecisionText, Id::ReviewNextGoal}) CompleteEditorComposition(GetDlgItem(window_, id));
    KillTimer(window_, RefreshTimer);
    ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false);
}

void ProjectSpaceWindow::Destroy() noexcept
{
    shadow_.Destroy();
    if (window_) DestroyWindow(window_);
    window_ = nullptr;
    if (font_) DeleteObject(font_);
    if (smallFont_) DeleteObject(smallFont_);
    if (titleFont_) DeleteObject(titleFont_);
    if (paperBrush_) DeleteObject(paperBrush_);
    if (inputBrush_) DeleteObject(inputBrush_);
    if (surfaceBrush_) DeleteObject(surfaceBrush_); if (navigationBrush_) DeleteObject(navigationBrush_);
    font_ = smallFont_ = titleFont_ = nullptr;
    paperBrush_ = inputBrush_ = nullptr;
    surfaceBrush_ = navigationBrush_ = nullptr;
    labels_.clear(); original_.reset(); originalDecision_.reset();
    creating_ = conflict_ = false; selectedDecisionId_.clear();
    projectIds_.clear(); decisionIds_.clear(); decisionSourceChoices_.clear(); sources_.clear(); availableSourceChoices_.clear();
    linkedSourceChoices_.clear(); searchQuery_.clear();
    factReview_.reset(); reviewSourceChoices_.clear(); reviewSelectedSources_.clear(); selectedReviewFact_.reset();
    reviewView_ = reviewReadFailed_ = false;
}

void ProjectSpaceWindow::DiscardForReset() noexcept
{
    if (!window_) return;
    for (int id : {Id::Name, Id::Goal, Id::DecisionText, Id::ReviewNextGoal}) CompleteEditorComposition(GetDlgItem(window_, id), true);
    original_.reset(); originalDecision_.reset(); selectedDecisionId_.clear();
    creating_ = conflict_ = false;
    updating_ = true;
    for (int id : {Id::Name, Id::Goal, Id::DecisionText, Id::SourceBody, Id::Search}) SetWindowTextW(GetDlgItem(window_, id), L"");
    for (int id : {Id::Projects, Id::LinkedSources, Id::Decisions}) SendMessageW(GetDlgItem(window_, id), LB_RESETCONTENT, 0, 0);
    updating_ = false;
    searchQuery_.clear(); linkedSourceChoices_.clear();
    factReview_.reset(); reviewSourceChoices_.clear(); reviewSelectedSources_.clear(); selectedReviewFact_.reset();
    reviewView_ = reviewReadFailed_ = false;
    SetWindowTextW(GetDlgItem(window_, Id::ReviewNextGoal), L"");
    for (int id : {Id::ReviewFacts, Id::ReviewSources}) SendMessageW(GetDlgItem(window_, id), LB_RESETCONTENT, 0, 0);
    for (int id : {Id::ReviewBody, Id::ReviewSummary, Id::ReviewState}) SetWindowTextW(GetDlgItem(window_, id), L"");
    KillTimer(window_, RefreshTimer); ShowWindow(window_, SW_HIDE);
    shadow_.Update(window_, dpi_, false); RefreshActions();
}

bool ProjectSpaceWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void ProjectSpaceWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void ProjectSpaceWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    shadow_.Update(window_, dpi_, false);
}

bool ProjectSpaceWindow::ConfirmExit() noexcept
{
    if (IsBusy()) return false;
    for (int id : {Id::Name, Id::Goal, Id::DecisionText, Id::ReviewNextGoal}) CompleteEditorComposition(GetDlgItem(window_, id));
    if (!Dirty()) return true;
    ShowWindow(window_, SW_SHOW); ClampToWorkArea(); SetForegroundWindow(window_);
    return ProtectDraft();
}

void ProjectSpaceWindow::Layout() noexcept
{
    if (!window_ || !GetDlgItem(window_, Id::Name) || layingOut_) return;
    layingOut_ = true;
    struct LayoutGuard { bool& active; ~LayoutGuard() { active = false; } } guard{layingOut_};
    RuntimeUiTheme::SetLayoutDpi(window_, dpi_);
    RECT client{}; GetClientRect(window_, &client);
    const auto s = [this](int value) { return RuntimeUiTheme::Scale(value, dpi_); };
    const bool narrow = MulDiv(client.right, 96, dpi_) < 780;
    const int footerHeight = reviewView_ && narrow ? 142 : 100;
    bodyViewport_ = RECT{0, s(RuntimeUiTheme::HeaderHeight), client.right,
        std::max(s(RuntimeUiTheme::HeaderHeight + 40), static_cast<int>(client.bottom) - s(footerHeight))};
    const int contentHeight = reviewView_ ? (narrow ? 1312 : 768) : (narrow ? 1638 : 1050);
    const int bodyHeight = std::max(1, static_cast<int>(bodyViewport_.bottom - bodyViewport_.top));
    scrollMaximum_ = std::max(0, s(contentHeight) - bodyHeight);
    scrollOffset_ = std::clamp(scrollOffset_, 0, scrollMaximum_);
    SCROLLINFO scroll{sizeof(SCROLLINFO)};
    scroll.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    scroll.nMax = s(contentHeight) - 1; scroll.nPage = static_cast<UINT>(bodyHeight); scroll.nPos = scrollOffset_;
    SetScrollInfo(window_, SB_VERT, &scroll, TRUE);
    GetClientRect(window_, &client); bodyViewport_.right = client.right;
    const int available = MulDiv(client.right, 96, dpi_);
    const HFONT next = FloatingToolStyle::Font(dpi_, RuntimeUiTheme::BodyFontSize);
    const HFONT smallNext = FloatingToolStyle::Font(dpi_, RuntimeUiTheme::DetailFontSize);
    const HFONT titleNext = FloatingToolStyle::Font(dpi_, RuntimeUiTheme::TitleFontSize);
    if (next && smallNext && titleNext)
    {
        for (HWND child = GetWindow(window_, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        {
            RuntimeUiTheme::SetLayoutDpi(child, dpi_);
            const int id = GetDlgCtrlID(child);
            const HFONT selected = id == 7200 ? titleNext : id == Id::Status || id == Id::SourceState
                || id == Id::DecisionState || id == Id::ReviewState || id == Id::AssociationHint || id == 7270 ? smallNext : next;
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(selected), FALSE);
        }
        if (font_) DeleteObject(font_); if (smallFont_) DeleteObject(smallFont_); if (titleFont_) DeleteObject(titleFont_);
        font_ = next; smallFont_ = smallNext; titleFont_ = titleNext;
    }
    else { if (next) DeleteObject(next); if (smallNext) DeleteObject(smallNext); if (titleNext) DeleteObject(titleNext); }
    const auto fixed = [&](int id, int x, int y, int w, int h)
    {
        const HWND child = GetDlgItem(window_, id);
        SetWindowRgn(child, nullptr, TRUE);
        MoveWindow(child, s(x), s(y), s(std::max(1, w)), s(h), TRUE);
    };
    const auto place = [&](int id, int x, int y, int w, int h)
    {
        const HWND child = GetDlgItem(window_, id);
        const int top = bodyViewport_.top + s(y) - scrollOffset_;
        MoveWindow(child, s(x), top, s(std::max(1, w)), s(h), TRUE);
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
    for (int id : {Id::Name, Id::Goal, Id::ProjectStatus, Id::NewProject, Id::SaveProject, Id::DeleteProject,
        Id::AvailableSources, Id::LinkSource, Id::AssociationHint, Id::LinkedSources, Id::SourceBody, Id::SourceState, Id::UnlinkSource,
        Id::OpenSource, Id::ReconfirmSource, Id::Search, Id::ClearSearch, Id::Decisions, Id::DecisionText,
        Id::DecisionStatus, Id::DecisionSource, Id::NewDecision, Id::SaveDecision, Id::DeleteDecision,
        Id::DecisionState, Id::LocateDecisionSource, 7202, 7203, 7204, 7205, 7206, 7207, 7208, 7209})
        ShowWindow(GetDlgItem(window_, id), reviewView_ ? SW_HIDE : SW_SHOW);
    for (int id : {Id::ReviewFacts, Id::ReviewBody, Id::ReviewState, Id::ReviewSources, Id::ReviewNextGoal,
        Id::ReviewSummary, Id::ReviewRefresh, Id::ReviewOpenSource, Id::ReviewHandoff, Id::EditingView, 7240, 7241, 7242, 7243})
        ShowWindow(GetDlgItem(window_, id), reviewView_ ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(window_, Id::ReviewView), reviewView_ ? SW_HIDE : SW_SHOW);
    ShowWindow(GetDlgItem(window_, 7251), !reviewView_ && linkedSourceChoices_.empty() ? SW_SHOW : SW_HIDE);
    ShowWindow(GetDlgItem(window_, 7252), !reviewView_ && decisionIds_.empty() ? SW_SHOW : SW_HIDE);
    fixed(7200, 20, 10, available - 226, 30);
    fixed(Id::LocalPlan, available - 198, 12, 108, 34);
    fixed(Id::Close, available - 80, 12, 60, 34);
    fixed(reviewView_ ? Id::EditingView : Id::ReviewView, 20, 45, 120, 26);
    fixed(7270, 152, 48, available - 172, 20);
    const int leftWidth = narrow ? available - 40 : 244;
    navigationBounds_ = RECT{s(8), bodyViewport_.top, s(narrow ? available - 8 : 276), bodyViewport_.bottom};
    place(7201, 20, 16, leftWidth, 22);
    place(Id::Projects, 20, 46, leftWidth, narrow ? 126 : 280);
    SendMessageW(GetDlgItem(window_, Id::Projects), LB_SETITEMHEIGHT, 0, s(RuntimeUiTheme::ListRowHeight));
    place(7250, 28, 68, leftWidth - 16, 72);
    const int x = narrow ? 20 : 296, w = available - x - 20;
    const int bodyStart = narrow ? 192 : 16;
    if (reviewView_)
    {
        const int inputs = narrow ? 192 : 346;
        place(7240, 20, inputs, leftWidth, 44);
        place(Id::ReviewSources, 20, inputs + 52, leftWidth, 132);
        place(7241, 20, inputs + 200, leftWidth, 44);
        place(Id::ReviewNextGoal, 20, inputs + 252, leftWidth, 112);
        const int y = narrow ? inputs + 444 : 16;
        section(x - 8, y - 8, w + 16, 668);
        place(Id::ReviewSummary, x, y, w, 124);
        place(7243, x, y + 144, w, 24);
        place(Id::ReviewFacts, x, y + 178, w, 164);
        place(7242, x, y + 364, w, 24);
        place(Id::ReviewBody, x, y + 398, w, 172);
        place(Id::ReviewState, x, y + 580, w, 70);
        const int footerY = MulDiv(bodyViewport_.bottom, 96, dpi_);
        fixed(Id::Status, 20, footerY + 10, available - 40, 28);
        const int bw = (available - 40 - 24) / (narrow ? 2 : 4);
        const int rowY = footerY + 44;
        fixed(Id::ReviewHandoff, 20, rowY, bw, 38);
        fixed(Id::ReviewOpenSource, 28 + bw, rowY, bw, 38);
        fixed(Id::ReviewRefresh, narrow ? 20 : 36 + bw * 2, narrow ? rowY + 46 : rowY, bw, 38);
        fixed(Id::CancelDraft, narrow ? 28 + bw : 44 + bw * 3, narrow ? rowY + 46 : rowY,
            available - (narrow ? 48 + bw : 64 + bw * 3), 38);
        place(Id::Reload, 20, inputs + 386, (leftWidth - 8) / 2, 38);
        place(Id::Undo, 28 + (leftWidth - 8) / 2, inputs + 386, (leftWidth - 8) / 2, 38);
    }
    else
    {
        const int nav = narrow ? 182 : 338;
        const int navButton = (leftWidth - 8) / 2;
        place(Id::NewProject, 20, nav, navButton, 38); place(Id::Reload, 28 + navButton, nav, navButton, 38);
        place(Id::Undo, 20, nav + 46, navButton, 38); place(Id::DeleteProject, 28 + navButton, nav + 46, navButton, 38);
        const int y = narrow ? 294 : bodyStart;
        section(x - 8, y - 8, w + 16, 244);
        place(7202, x, y, w - 162, 24); place(7204, x + w - 150, y, 150, 24);
        place(Id::Name, x, y + 32, w - 162, 38); place(Id::ProjectStatus, x + w - 150, y + 32, 150, 150);
        place(7203, x, y + 88, w, 24); place(Id::Goal, x, y + 120, w, 102);
        const int source = y + 262;
        section(x - 8, source - 8, w + 16, narrow ? 558 : 438);
        place(7205, x, source, w, 24);
        place(Id::Search, x, source + 34, w - 78, 38); place(Id::ClearSearch, x + w - 70, source + 34, 70, 38);
        place(Id::AssociationHint, x, source + 86, w, 42);
        place(Id::AvailableSources, x, source + 136, w - 78, 260); place(Id::LinkSource, x + w - 70, source + 136, 70, 38);
        const int sourceList = narrow ? w : std::max(170, w / 3);
        place(Id::LinkedSources, x, source + 188, sourceList, 118);
        place(7251, x + 8, source + 214, sourceList - 16, 72);
        const int sourceX = narrow ? x : x + sourceList + 16;
        const int sourceY = narrow ? source + 320 : source + 188;
        const int sourceWidth = narrow ? w : w - sourceList - 16;
        place(7206, sourceX, sourceY, sourceWidth, 24);
        place(Id::SourceBody, sourceX, sourceY + 32, sourceWidth, 88);
        place(Id::SourceState, x, narrow ? source + 448 : source + 318, w, 52);
        const int actionsY = narrow ? source + 512 : source + 378;
        const int bw = (w - 16) / 3;
        place(Id::UnlinkSource, x, actionsY, bw, 38); place(Id::OpenSource, x + bw + 8, actionsY, bw, 38);
        place(Id::ReconfirmSource, x + (bw + 8) * 2, actionsY, w - (bw + 8) * 2, 38);
        const int decision = narrow ? source + 574 : source + 454;
        section(x - 8, decision - 8, w + 16, narrow ? 470 : 326);
        place(7207, x, decision, w - 152, 24); place(Id::LocateDecisionSource, x + w - 144, decision - 4, 144, 34);
        const int listWidth = narrow ? w : std::clamp(w / 3, 160, 216);
        place(Id::Decisions, x, decision + 40, listWidth, narrow ? 100 : 176);
        place(7252, x + 8, decision + 64, listWidth - 16, 72);
        const int editX = narrow ? x : x + listWidth + 16, editW = narrow ? w : w - listWidth - 16;
        const int editY = narrow ? decision + 156 : decision + 40;
        place(7208, editX, editY, editW, 24); place(Id::DecisionText, editX, editY + 32, editW, 86);
        place(7209, editX, editY + 132, editW, 24);
        const int statusWidth = std::max(96, editW / 3);
        place(Id::DecisionStatus, editX, editY + 164, statusWidth, 140);
        place(Id::DecisionSource, editX + statusWidth + 8, editY + 164, editW - statusWidth - 8, 260);
        place(Id::DecisionState, editX, editY + 212, editW, 50);
        const int decisionButtons = narrow ? decision + 438 : decision + 278;
        place(Id::NewDecision, x, decisionButtons, (w - 8) / 2, 38);
        place(Id::DeleteDecision, x + (w + 8) / 2, decisionButtons, (w - 8) / 2, 38);
        const int footerY = MulDiv(bodyViewport_.bottom, 96, dpi_);
        fixed(Id::Status, 20, footerY + 10, available - 40, 30);
        const int bwFooter = (available - 56) / 3;
        fixed(Id::SaveProject, 20, footerY + 48, bwFooter, 38);
        fixed(Id::SaveDecision, 28 + bwFooter, footerY + 48, bwFooter, 38);
        fixed(Id::CancelDraft, 36 + bwFooter * 2, footerY + 48, available - 56 - bwFooter * 2, 38);
    }
    for (int id : {Id::SaveProject, Id::ReviewHandoff}) RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, id), RuntimeUiTheme::ButtonRole::Primary);
    for (int id : {Id::DeleteProject, Id::DeleteDecision, Id::UnlinkSource}) RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, id), RuntimeUiTheme::ButtonRole::Danger);
    for (int id : {Id::Close, Id::CancelDraft, Id::ClearSearch}) RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, id), RuntimeUiTheme::ButtonRole::Quiet);
    RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, Id::ReviewView), RuntimeUiTheme::ButtonRole::Segment, false);
    RuntimeUiTheme::SetButtonRole(GetDlgItem(window_, Id::EditingView), RuntimeUiTheme::ButtonRole::Segment, true);
    FloatingToolVisuals::ShapeWindow(window_, dpi_, false);
    InvalidateRect(window_, nullptr, TRUE);
}

void ProjectSpaceWindow::Paint(HDC dc) noexcept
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

void ProjectSpaceWindow::EnsureFocusVisible() noexcept
{
    const HWND focused = GetFocus();
    if (!window_ || !focused || !IsChild(window_, focused) || !scrollMaximum_) return;
    const int id = GetDlgCtrlID(focused);
    if (id == Id::Close || id == Id::LocalPlan || id == Id::ReviewView || id == Id::EditingView
        || id == Id::SaveProject || id == Id::SaveDecision || id == Id::CancelDraft
        || id == Id::ReviewHandoff || id == Id::ReviewRefresh || id == Id::ReviewOpenSource) return;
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
void ProjectSpaceWindow::ReadSources() noexcept
{
    if (reviewView_) { RefreshFactReview(); return; }
    try
    {
        std::vector<ProjectSpaceSource> latest;
        if (onReadSources) latest = onReadSources();
        sources_.swap(latest); sourceReadFailed_ = !onReadSources;
    }
    catch (...) { sources_.clear(); sourceReadFailed_ = true; }
    try { RefreshSources(); }
    catch (...) { sourceReadFailed_ = true; SetStatus(L"来源列表暂时无法刷新，当前编辑仍保留。", true); }
    RefreshActions();
}

const ProjectSpaceSource* ProjectSpaceWindow::ResolveSource(const ProjectSourceReference& reference) const noexcept
{
    if (sourceReadFailed_) return nullptr;
    const auto found = std::find_if(sources_.begin(), sources_.end(), [&](const auto& source)
    { return source.reference.key == reference.key && source.reference.createdAt == reference.createdAt; });
    return found == sources_.end() ? nullptr : &*found;
}

bool ProjectSpaceWindow::SourceCurrent(const ProjectSourceReference& reference) const noexcept
{
    const auto* source = ResolveSource(reference);
    return source && reference.createdAt != 0 && !reference.versionToken.empty()
        && source->reference.versionToken == reference.versionToken;
}

const ProjectSourceReference* ProjectSpaceWindow::AssociatedSource(const ProjectSourceReference& reference) const noexcept
{
    if (!original_) return nullptr;
    const auto found = std::find_if(original_->sources.begin(), original_->sources.end(), [&](const auto& linked)
    { return linked.key == reference.key && linked.createdAt == reference.createdAt; });
    return found == original_->sources.end() ? nullptr : &*found;
}

bool ProjectSpaceWindow::AssociatedExactly(const ProjectSourceReference& reference) const noexcept
{
    const auto* associated = AssociatedSource(reference);
    return associated && *associated == reference;
}

std::optional<ProjectSourceReference> ProjectSpaceWindow::SelectedLinkedSource() const
{
    const auto row = static_cast<int>(SendMessageW(GetDlgItem(window_, Id::LinkedSources), LB_GETCURSEL, 0, 0));
    if (row < 0 || static_cast<std::size_t>(row) >= linkedSourceChoices_.size()) return std::nullopt;
    const auto& reference = linkedSourceChoices_[static_cast<std::size_t>(row)];
    return AssociatedExactly(reference) ? std::optional<ProjectSourceReference>(reference) : std::nullopt;
}

bool ProjectSpaceWindow::MatchesSearch(std::wstring_view text) const noexcept
{
    if (searchQuery_.empty()) return true;
    if (text.empty() || text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())
        || searchQuery_.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return false;
    return FindStringOrdinal(FIND_FROMSTART, text.data(), static_cast<int>(text.size()),
        searchQuery_.data(), static_cast<int>(searchQuery_.size()), TRUE) >= 0;
}

std::wstring ProjectSpaceWindow::SourceLabel(const ProjectSourceReference& reference) const
{
    if (!AssociatedSource(reference))
        return std::wstring(KindName(reference.key.kind)) + L" · 已取消关联 · " + Preview(reference.key.id, 16);
    if (sourceReadFailed_) return L"来源暂不可读取";
    const auto* source = ResolveSource(reference);
    if (source)
    {
        auto label = std::wstring(KindName(reference.key.kind)) + L" · " + Preview(source->text);
        label += SourceCurrent(reference) ? L" · 已确认" : L" · 源已变更";
        if (!source->stateLabel.empty()) label += L" · " + source->stateLabel;
        else if (source->completed) label += L" · 已完成";
        return label;
    }
    const bool replaced = std::any_of(sources_.begin(), sources_.end(), [&](const auto& current)
    { return current.reference.key == reference.key; });
    return std::wstring(KindName(reference.key.kind)) + L" · " + Preview(reference.key.id, 16)
        + (replaced ? L" · 身份已变化" : L" · 源已缺失（已处理或移除，状态未知）");
}

void ProjectSpaceWindow::RefreshProjectList()
{
    updating_ = true;
    HWND list = GetDlgItem(window_, Id::Projects);
    SendMessageW(list, LB_RESETCONTENT, 0, 0); projectIds_.clear();
    for (const auto& project : store_.Projects())
    {
        std::wstring text = project.name;
        if (project.status == ::ProjectStatus::Completed) text += L" · 已完成";
        if (project.status == ::ProjectStatus::Archived) text += L" · 已归档";
        if (SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str())) < 0)
            throw std::runtime_error("Project list population failed");
        projectIds_.push_back(project.id);
    }
    ShowWindow(GetDlgItem(window_, 7250), projectIds_.empty() ? SW_SHOW : SW_HIDE);
    updating_ = false; RestoreProjectSelection();
}

void ProjectSpaceWindow::RestoreProjectSelection() noexcept
{
    const auto found = original_ ? std::find(projectIds_.begin(), projectIds_.end(), original_->id) : projectIds_.end();
    SendMessageW(GetDlgItem(window_, Id::Projects), LB_SETCURSEL,
        found == projectIds_.end() ? static_cast<WPARAM>(-1) : static_cast<WPARAM>(found - projectIds_.begin()), 0);
}

void ProjectSpaceWindow::LoadProject(std::wstring_view id)
{
    const bool sameProject = original_ && original_->id == id;
    const auto* project = store_.Find(id);
    original_ = project ? std::optional<ProjectSpaceRecord>(*project) : std::nullopt;
    creating_ = false; conflict_ = false;
    if (!sameProject)
    {
        ClearReviewDraft(); factReview_.reset(); reviewSourceChoices_.clear(); selectedReviewFact_.reset();
        linkedSourceChoices_.clear();
        SendMessageW(GetDlgItem(window_, Id::LinkedSources), LB_SETCURSEL, static_cast<WPARAM>(-1), 0);
    }
    originalDecision_.reset(); selectedDecisionId_.clear();
    updating_ = true;
    SetWindowTextW(GetDlgItem(window_, Id::Name), project ? project->name.c_str() : L"");
    SetWindowTextW(GetDlgItem(window_, Id::Goal), project ? project->goal.c_str() : L"");
    SendMessageW(GetDlgItem(window_, Id::ProjectStatus), CB_SETCURSEL,
        project ? static_cast<WPARAM>(project->status) : 0, 0);
    SendMessageW(GetDlgItem(window_, Id::DecisionSource), CB_SETCURSEL, 0, 0);
    updating_ = false;
    RestoreProjectSelection(); RefreshSources(); RefreshDecisions();
    LoadDecision({}); RefreshActions();
    if (reviewView_) RefreshFactReview();
}

std::optional<ProjectSourceReference> ProjectSpaceWindow::SelectedDecisionSource() const
{
    const auto selected = static_cast<int>(SendMessageW(GetDlgItem(window_, Id::DecisionSource), CB_GETCURSEL, 0, 0));
    if (selected == 0) return std::nullopt;
    if (selected < 0 || static_cast<std::size_t>(selected - 1) >= decisionSourceChoices_.size())
        throw std::runtime_error("Invalid decision source selection");
    return decisionSourceChoices_[static_cast<std::size_t>(selected - 1)];
}

void ProjectSpaceWindow::RebuildDecisionSourceChoices(const std::optional<ProjectSourceReference>& selected)
{
    std::vector<ProjectSourceReference> choices;
    if (original_) choices = original_->sources;
    if (selected && std::find(choices.begin(), choices.end(), *selected) == choices.end())
    {
        // An existing decision may retain its historical provenance. It is
        // visible as unlinked metadata, never an implicit association for a
        // new decision or permission to read the removed source's body.
        if (!originalDecision_ || originalDecision_->source != selected)
            throw std::runtime_error("Decision source is no longer associated");
        choices.push_back(*selected);
    }
    HWND combo = GetDlgItem(window_, Id::DecisionSource);
    SendMessageW(combo, CB_RESETCONTENT, 0, 0);
    if (SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"用户手写（无外部来源）")) < 0)
        throw std::runtime_error("Decision source control population failed");
    decisionSourceChoices_.swap(choices);
    int selection = 0;
    for (std::size_t i = 0; i < decisionSourceChoices_.size(); ++i)
    {
        const auto label = SourceLabel(decisionSourceChoices_[i]);
        if (SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0)
            throw std::runtime_error("Decision source control population failed");
        if (selected && decisionSourceChoices_[i] == *selected) selection = static_cast<int>(i) + 1;
    }
    if (SendMessageW(combo, CB_SETCURSEL, selection, 0) == CB_ERR)
        throw std::runtime_error("Decision source control selection failed");
}

void ProjectSpaceWindow::RefreshSources()
{
    HWND available = GetDlgItem(window_, Id::AvailableSources), linked = GetDlgItem(window_, Id::LinkedSources);
    const int chosen = static_cast<int>(SendMessageW(available, CB_GETCURSEL, 0, 0));
    std::optional<ProjectSourceReference> keepAvailable;
    if (chosen >= 0 && static_cast<std::size_t>(chosen) < availableSourceChoices_.size())
        keepAvailable = availableSourceChoices_[static_cast<std::size_t>(chosen)];
    const int previousLinked = static_cast<int>(SendMessageW(linked, LB_GETCURSEL, 0, 0));
    std::optional<ProjectSourceReference> keepLinked;
    if (previousLinked >= 0 && static_cast<std::size_t>(previousLinked) < linkedSourceChoices_.size())
        keepLinked = linkedSourceChoices_[static_cast<std::size_t>(previousLinked)];
    const auto chosenDecision = SelectedDecisionSource();
    const bool previouslyUpdating = updating_;
    updating_ = true;
    struct UpdateGuard { bool& flag; bool before; ~UpdateGuard() { flag = before; } } guard{updating_, previouslyUpdating};
    SendMessageW(available, CB_RESETCONTENT, 0, 0);
    availableSourceChoices_.clear();
    int availableSelection = -1;
    for (std::size_t i = 0; i < sources_.size(); ++i)
    {
        auto label = std::wstring(KindName(sources_[i].reference.key.kind)) + L" · " + Preview(sources_[i].text);
        if (!sources_[i].stateLabel.empty()) label += L" · " + sources_[i].stateLabel;
        if (SendMessageW(available, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0)
            throw std::runtime_error("Available source population failed");
        availableSourceChoices_.push_back(sources_[i].reference);
        if (keepAvailable && sources_[i].reference.key == keepAvailable->key
            && sources_[i].reference.createdAt == keepAvailable->createdAt) availableSelection = static_cast<int>(i);
    }
    SendMessageW(available, CB_SETCURSEL, availableSelection, 0);
    SendMessageW(linked, LB_RESETCONTENT, 0, 0);
    linkedSourceChoices_.clear();
    SetWindowTextW(GetDlgItem(window_, Id::SourceBody), L"");
    int linkSelection = -1;
    if (original_)
        for (const auto& reference : original_->sources)
        {
            const auto label = SourceLabel(reference);
            const auto* live = ResolveSource(reference);
            if (!MatchesSearch(label) && (!live || !MatchesSearch(live->text))) continue;
            if (SendMessageW(linked, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0)
                throw std::runtime_error("Associated source population failed");
            if (keepLinked && reference.key == keepLinked->key && reference.createdAt == keepLinked->createdAt)
                linkSelection = static_cast<int>(linkedSourceChoices_.size());
            linkedSourceChoices_.push_back(reference);
        }
    if (!keepLinked && searchQuery_.empty() && !linkedSourceChoices_.empty()) linkSelection = 0;
    SendMessageW(linked, LB_SETCURSEL, linkSelection, 0);
    SetWindowTextW(GetDlgItem(window_, 7251), searchQuery_.empty()
        ? L"暂无关联。请从上方选择现有记录。" : L"没有匹配的关联资料。仅搜索本项目已关联内容。");
    ShowWindow(GetDlgItem(window_, 7251), linkedSourceChoices_.empty() ? SW_SHOW : SW_HIDE);
    RebuildDecisionSourceChoices(chosenDecision);
    updating_ = previouslyUpdating;
    ShowSelectedSource(); ShowDecisionSource();
}

void ProjectSpaceWindow::RefreshSearch() noexcept
{
    try
    {
        searchQuery_ = Text(GetDlgItem(window_, Id::Search));
        RefreshSources(); RefreshDecisions(); RefreshActions();
    }
    catch (...) { updating_ = false; SetStatus(L"搜索未能刷新，项目和当前输入仍保留。", true); }
}

void ProjectSpaceWindow::ShowSelectedSource() noexcept
{
    try
    {
        std::wstring body, state;
        const auto selected = SelectedLinkedSource();
        if (selected)
        {
            const auto& reference = *selected;
            const auto* source = ResolveSource(reference);
            if (source) body = source->text;
            state = SourceLabel(reference) + L"\n关联版本：" + Preview(reference.versionToken, 16);
            if (source && !SourceCurrent(reference)) state += L"；当前版本尚未重新确认。";
            if (!source) body = sourceReadFailed_ ? L"来源暂不可读取。" : L"原记录不可用；项目没有保存旧正文副本。";
        }
        else state = sourceReadFailed_ ? L"来源暂不可读取，请稍后重试。"
            : searchQuery_.empty() ? L"关联只保存身份与版本，取消关联不会删除原记录。"
            : L"请从匹配的关联资料中选择记录；搜索不会改变当前决定编辑。";
        SetWindowTextW(GetDlgItem(window_, Id::SourceBody), body.c_str());
        SetWindowTextW(GetDlgItem(window_, Id::SourceState), state.c_str());
        RefreshActions();
    }
    catch (...) { SetStatus(L"来源内容暂不可显示，当前编辑仍保留。", true); }
}

void ProjectSpaceWindow::RefreshDecisions()
{
    updating_ = true; decisionIds_.clear();
    HWND list = GetDlgItem(window_, Id::Decisions); SendMessageW(list, LB_RESETCONTENT, 0, 0);
    if (original_)
        for (const auto& decision : original_->decisions)
        {
            if (!MatchesSearch(decision.text)) continue;
            const auto label = std::wstring(decision.status == ProjectDecisionStatus::Current ? L"当前 · " : L"已替代 · ")
                + Preview(decision.text, 24);
            if (SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0)
                throw std::runtime_error("Decision list population failed");
            decisionIds_.push_back(decision.id);
        }
    SetWindowTextW(GetDlgItem(window_, 7252), searchQuery_.empty()
        ? L"暂无决定。点“新决定”记录你的选择。" : L"没有匹配的决定。当前编辑仍保留。");
    ShowWindow(GetDlgItem(window_, 7252), decisionIds_.empty() ? SW_SHOW : SW_HIDE);
    updating_ = false; RestoreDecisionSelection();
}

void ProjectSpaceWindow::RestoreDecisionSelection() noexcept
{
    const auto found = std::find(decisionIds_.begin(), decisionIds_.end(), selectedDecisionId_);
    SendMessageW(GetDlgItem(window_, Id::Decisions), LB_SETCURSEL,
        found == decisionIds_.end() ? static_cast<WPARAM>(-1) : static_cast<WPARAM>(found - decisionIds_.begin()), 0);
}

void ProjectSpaceWindow::LoadDecision(std::wstring_view id)
{
    originalDecision_.reset(); selectedDecisionId_.clear();
    if (original_)
    {
        const auto found = std::find_if(original_->decisions.begin(), original_->decisions.end(),
            [&](const auto& decision) { return decision.id == id; });
        if (found != original_->decisions.end()) { originalDecision_ = *found; selectedDecisionId_ = found->id; }
    }
    updating_ = true;
    SetWindowTextW(GetDlgItem(window_, Id::DecisionText), originalDecision_ ? originalDecision_->text.c_str() : L"");
    SendMessageW(GetDlgItem(window_, Id::DecisionStatus), CB_SETCURSEL,
        originalDecision_ ? static_cast<WPARAM>(originalDecision_->status) : 0, 0);
    RebuildDecisionSourceChoices(originalDecision_ ? originalDecision_->source : std::nullopt);
    updating_ = false;
    RestoreDecisionSelection(); ShowDecisionSource(); RefreshActions();
}

void ProjectSpaceWindow::ShowDecisionSource() noexcept
{
    try
    {
        const auto reference = SelectedDecisionSource();
        std::wstring summary;
        if (reference)
        {
            summary = SourceLabel(*reference);
            if (AssociatedSource(*reference))
                if (const auto* live = ResolveSource(*reference))
                {
                    summary = std::wstring(KindName(reference->key.kind))
                        + (SourceCurrent(*reference) ? L" · 已确认" : L" · 源已变更");
                    if (!live->stateLabel.empty()) summary += L" · " + live->stateLabel;
                    else if (live->completed) summary += L" · 已完成";
                }
        }
        const auto label = reference ? summary + L"\n决定依据版本：" + Preview(reference->versionToken, 16)
                + (!AssociatedSource(*reference) ? L"；需明确重新关联后才能查看。" : L"；定位显示当前原文。")
            : L"用户手写决定；不会自动写入个人长期记忆。";
        SetWindowTextW(GetDlgItem(window_, Id::DecisionState), label.c_str());
    }
    catch (...) { SetStatus(L"决定来源暂不可显示，当前编辑仍保留。", true); }
}

bool ProjectSpaceWindow::ProjectDraftDirty() const noexcept
{
    if (!window_) return false;
    try
    {
        if (Text(GetDlgItem(window_, Id::Name)) != (original_ ? original_->name : L"")
            || Text(GetDlgItem(window_, Id::Goal)) != (original_ ? original_->goal : L"")
            || SendMessageW(GetDlgItem(window_, Id::ProjectStatus), CB_GETCURSEL, 0, 0)
                != (original_ ? static_cast<LRESULT>(original_->status) : 0)) return true;
        if (Text(GetDlgItem(window_, Id::DecisionText)) != (originalDecision_ ? originalDecision_->text : L"")
            || SendMessageW(GetDlgItem(window_, Id::DecisionStatus), CB_GETCURSEL, 0, 0)
                != (originalDecision_ ? static_cast<LRESULT>(originalDecision_->status) : 0)) return true;
        return SelectedDecisionSource() != (originalDecision_ ? originalDecision_->source : std::nullopt);
    }
    catch (...) { return true; }
}

bool ProjectSpaceWindow::ReviewDraftDirty() const noexcept
{
    if (!window_) return false;
    try { return !Text(GetDlgItem(window_, Id::ReviewNextGoal)).empty() || !reviewSelectedSources_.empty(); }
    catch (...) { return true; }
}

bool ProjectSpaceWindow::Dirty() const noexcept { return ProjectDraftDirty() || ReviewDraftDirty(); }

void ProjectSpaceWindow::RefreshActions() noexcept
{
    if (!window_) return;
    try
    {
        if (original_)
        {
            const auto* current = store_.Find(original_->id);
            if (!current || *current != *original_) conflict_ = true;
        }
        const bool writable = store_.CanWrite() && !conflict_ && !IsBusy();
        const bool editing = original_.has_value() || creating_;
        for (int id : {Id::Name, Id::Goal, Id::ProjectStatus}) EnableWindow(GetDlgItem(window_, id), editing && !IsBusy());
        if (creating_) EnableWindow(GetDlgItem(window_, Id::ProjectStatus), FALSE);
        for (int id : {Id::DecisionText, Id::DecisionStatus, Id::DecisionSource})
            EnableWindow(GetDlgItem(window_, id), original_.has_value() && !IsBusy());
        EnableWindow(GetDlgItem(window_, Id::NewProject), store_.CanWrite() && !IsBusy());
        const auto name = Text(GetDlgItem(window_, Id::Name));
        const auto goal = Text(GetDlgItem(window_, Id::Goal));
        const bool validProject = Nonblank(name) && name.size() <= 160 && goal.size() <= 4096;
        EnableWindow(GetDlgItem(window_, Id::SaveProject), writable && editing && validProject && (creating_ || ProjectDraftDirty()));
        EnableWindow(GetDlgItem(window_, Id::DeleteProject), writable && original_.has_value());
        EnableWindow(GetDlgItem(window_, Id::CancelDraft), !IsBusy() && Dirty());
        EnableWindow(GetDlgItem(window_, Id::Reload), !IsBusy());
        EnableWindow(GetDlgItem(window_, Id::Undo), store_.CanUndo() && !IsBusy());
        EnableWindow(GetDlgItem(window_, Id::LocalPlan), original_.has_value() && store_.CanWrite()
            && !conflict_ && !IsBusy() && static_cast<bool>(onOpenLocalPlan));
        EnableWindow(GetDlgItem(window_, Id::Search), original_.has_value() && !IsBusy());
        EnableWindow(GetDlgItem(window_, Id::ClearSearch), !searchQuery_.empty() && !IsBusy());
        const int available = static_cast<int>(SendMessageW(GetDlgItem(window_, Id::AvailableSources), CB_GETCURSEL, 0, 0));
        const bool selectedValid = available >= 0 && static_cast<std::size_t>(available) < availableSourceChoices_.size()
            && availableSourceChoices_[static_cast<std::size_t>(available)].createdAt != 0
            && !availableSourceChoices_[static_cast<std::size_t>(available)].versionToken.empty();
        const bool alreadyLinked = selectedValid && AssociatedSource(availableSourceChoices_[static_cast<std::size_t>(available)]);
        EnableWindow(GetDlgItem(window_, Id::AvailableSources), original_.has_value() && !sources_.empty() && !sourceReadFailed_ && !IsBusy());
        EnableWindow(GetDlgItem(window_, Id::LinkSource), writable && original_.has_value() && selectedValid && !sourceReadFailed_ && !alreadyLinked);
        SetWindowTextW(GetDlgItem(window_, Id::LinkSource), alreadyLinked ? L"已关联" : L"关联");
        const wchar_t* associationHint = !store_.CanWrite() || conflict_
            ? L"项目存档暂不可写或已在别处变化。请先重新加载，当前草稿仍保留。"
            : !original_ ? L"先新建并保存项目，再选择已有备忘、待办或提醒并关联。"
            : IsBusy() ? L"正在处理当前修改，请稍候再关联。"
            : sourceReadFailed_ ? L"已有记录暂时无法读取。请稍后点“重新加载”，已保存的关联仍保留。"
            : sources_.empty() ? L"还没有可关联的记录。先保存一条备忘、待办或提醒，再点“重新加载”。"
            : !selectedValid ? L"从下拉框选择一条已有记录，再点“关联”。原记录仍保留在原处。"
            : alreadyLinked ? L"已关联这条记录。更新原文后，请在下方选中关联并点“更新版本”。"
            : L"点击“关联”把所选记录放进本项目；原记录不会被改写。";
        SetWindowTextW(GetDlgItem(window_, Id::AssociationHint), associationHint);
        const auto reference = SelectedLinkedSource();
        const auto* source = reference ? ResolveSource(*reference) : nullptr;
        EnableWindow(GetDlgItem(window_, Id::UnlinkSource), writable && reference.has_value());
        EnableWindow(GetDlgItem(window_, Id::OpenSource), source && onOpenSource && !IsBusy());
        EnableWindow(GetDlgItem(window_, Id::ReconfirmSource), writable && source && !source->reference.versionToken.empty()
            && reference && !SourceCurrent(*reference));
        EnableWindow(GetDlgItem(window_, Id::NewDecision), writable && original_.has_value());
        const auto decisionText = Text(GetDlgItem(window_, Id::DecisionText));
        const auto decisionSource = SelectedDecisionSource();
        const bool sourceOkay = !decisionSource || (originalDecision_ && originalDecision_->source == decisionSource)
            || (AssociatedSource(*decisionSource) && SourceCurrent(*decisionSource));
        EnableWindow(GetDlgItem(window_, Id::LocateDecisionSource), decisionSource && !IsBusy()
            && AssociatedSource(*decisionSource) && ResolveSource(*decisionSource));
        EnableWindow(GetDlgItem(window_, Id::SaveDecision), writable && original_.has_value() && validProject
            && Nonblank(decisionText) && decisionText.size() <= 4096 && sourceOkay && ProjectDraftDirty());
        EnableWindow(GetDlgItem(window_, Id::ReviewView), original_.has_value() && !IsBusy());
        EnableWindow(GetDlgItem(window_, Id::EditingView), !IsBusy());
        EnableWindow(GetDlgItem(window_, Id::ReviewRefresh), original_.has_value() && !IsBusy());
        const bool reviewInputs = factReview_ && !reviewReadFailed_ && !factReview_->sourceReadFailed && !IsBusy()
            && factReview_->project.status != ProjectStatus::Archived;
        EnableWindow(GetDlgItem(window_, Id::ReviewNextGoal), original_.has_value() && !IsBusy()
            && original_->status != ProjectStatus::Archived);
        EnableWindow(GetDlgItem(window_, Id::ReviewSources), reviewInputs);
        const auto* fact = SelectedReviewFact();
        EnableWindow(GetDlgItem(window_, Id::ReviewOpenSource), fact && fact->canOpenSource && fact->currentRef
            && !reviewReadFailed_ && !IsBusy() && static_cast<bool>(onOpenSource));
        const auto nextGoal = Text(GetDlgItem(window_, Id::ReviewNextGoal));
        const bool selectedReviewValid = factReview_ && !reviewSelectedSources_.empty()
            && std::all_of(reviewSelectedSources_.begin(), reviewSelectedSources_.end(), [&](const auto& ref)
                { return std::find(factReview_->planSources.begin(), factReview_->planSources.end(), ref) != factReview_->planSources.end(); });
        EnableWindow(GetDlgItem(window_, Id::ReviewHandoff), reviewInputs && writable && selectedReviewValid
            && Nonblank(nextGoal) && nextGoal.size() <= 1600 && static_cast<bool>(onOpenReviewPreview));
        EnableWindow(GetDlgItem(window_, Id::DeleteDecision), writable && originalDecision_.has_value());
        if (conflict_) SetStatus(L"项目已在别处修改。当前输入仍保留；请先取消修改或保存输入到别处，再点“重新加载”。", true);
    }
    catch (...) { SetStatus(L"无法读取编辑内容，当前输入仍保留。", true); }
}

bool ProjectSpaceWindow::ProtectProjectDraft() noexcept
{
    for (int id : {Id::Name, Id::Goal, Id::DecisionText}) CompleteEditorComposition(GetDlgItem(window_, id));
    if (!ProjectDraftDirty()) return true;
    if (IsBusy()) return false;
    prompting_ = true;
    const int choice = FloatingToolDialog::Show(window_, L"有尚未保存的项目或决定内容。\n\n是：保存后继续\n否：明确放弃本页修改\n取消：留在当前内容",
        L"保存项目修改？", MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    prompting_ = false;
    if (choice == IDYES) return SaveDraft();
    if (choice != IDNO) return false;
    CancelProjectDraft(); return true;
}

bool ProjectSpaceWindow::ProtectDraft() noexcept
{
    if (!ProtectProjectDraft()) return false;
    CompleteEditorComposition(GetDlgItem(window_, Id::ReviewNextGoal));
    if (!ReviewDraftDirty()) return true;
    if (IsBusy()) return false;
    prompting_ = true;
    const int choice = FloatingToolDialog::Show(window_, L"手写回顾目标和资料选择是本页未保存的草稿，不会在重启后恢复。\n可先交接到本地计划，并点“保存预览”持久保存。\n离开后丢弃本页这份输入吗？\n确定：明确丢弃后继续。取消：保留当前输入。",
        L"保留回顾草稿？", MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
    prompting_ = false;
    if (choice != IDOK) return false;
    ClearReviewDraft(); return true;
}

bool ProjectSpaceWindow::SaveDraft() noexcept
{
    if (IsBusy() || !store_.CanWrite() || conflict_ || (!original_ && !creating_)) return false;
    for (int id : {Id::Name, Id::Goal, Id::DecisionText}) CompleteEditorComposition(GetDlgItem(window_, id));
    saving_ = true;
    bool durableSaved = false;
    try
    {
        const auto name = Text(GetDlgItem(window_, Id::Name)), goal = Text(GetDlgItem(window_, Id::Goal));
        if (!Nonblank(name) || name.size() > 160 || goal.size() > 4096)
            throw std::runtime_error("Invalid project metadata");
        const auto selectedStatus = SendMessageW(GetDlgItem(window_, Id::ProjectStatus), CB_GETCURSEL, 0, 0);
        if (selectedStatus < 0 || selectedStatus > 2) throw std::runtime_error("Invalid project status");
        if (creating_)
        {
            if (selectedStatus != 0)
            {
                saving_ = false; SetStatus(L"新建项目先以“进行中”保存，再编辑状态；当前输入仍保留。", true);
                RefreshActions(); return false;
            }
            const auto id = store_.Create(name, goal);
            saving_ = false;
            if (!id) { SetStatus(store_.Error(), true); RefreshActions(); return false; }
            durableSaved = true;
            // The business save already succeeded. Even if subsequent UI
            // allocation fails, this editor must not create the project again.
            creating_ = false;
            if (const auto* saved = store_.Find(*id)) original_ = *saved;
            RefreshProjectList(); LoadProject(*id); SetStatus(L"项目已保存。现在可以明确关联原记录，或记录项目决定。");
            return true;
        }
        ProjectSpaceRecord candidate = *original_;
        candidate.name = name; candidate.goal = goal; candidate.status = static_cast<::ProjectStatus>(selectedStatus);
        const auto decisionText = Text(GetDlgItem(window_, Id::DecisionText));
        const auto decisionStatus = SendMessageW(GetDlgItem(window_, Id::DecisionStatus), CB_GETCURSEL, 0, 0);
        const auto decisionSource = SelectedDecisionSource();
        const bool decisionDirty = decisionText != (originalDecision_ ? originalDecision_->text : L"")
            || decisionStatus != (originalDecision_ ? static_cast<LRESULT>(originalDecision_->status) : 0)
            || decisionSource != (originalDecision_ ? originalDecision_->source : std::nullopt);
        std::wstring keepDecision = selectedDecisionId_;
        if (decisionDirty)
        {
            if (!Nonblank(decisionText) || decisionText.size() > 4096 || decisionStatus < 0 || decisionStatus > 1)
            {
                saving_ = false; SetStatus(L"决定正文需为 1–4096 个字符；当前输入仍保留。", true);
                RefreshActions(); return false;
            }
            if (decisionSource && (!originalDecision_ || originalDecision_->source != decisionSource)
                && (!AssociatedSource(*decisionSource) || !SourceCurrent(*decisionSource)))
            {
                saving_ = false; SetStatus(L"这个来源版本尚未确认或已不可用。请更新关联版本或选择用户手写；当前输入仍保留。", true);
                RefreshActions(); return false;
            }
            ProjectDecision decision;
            if (originalDecision_) decision = *originalDecision_;
            else decision.id = ProjectSpaceStore::NewDecisionId();
            decision.text = decisionText; decision.status = static_cast<ProjectDecisionStatus>(decisionStatus);
            decision.source = decisionSource; keepDecision = decision.id;
            const auto found = std::find_if(candidate.decisions.begin(), candidate.decisions.end(),
                [&](const auto& existing) { return existing.id == decision.id; });
            if (found == candidate.decisions.end()) candidate.decisions.push_back(std::move(decision));
            else *found = std::move(decision);
        }
        const auto id = original_->id;
        if (!store_.Commit(candidate, *original_))
        {
            saving_ = false; conflict_ = store_.ErrorCode() == ProjectStoreError::Conflict;
            SetStatus(store_.Error(), true); RefreshActions(); return false;
        }
        durableSaved = true;
        saving_ = false; RefreshProjectList(); LoadProject(id); LoadDecision(keepDecision);
        SetStatus(L"项目与本页修改已保存到本地。决定来源版本不会自动更新。");
        return true;
    }
    catch (...)
    {
        if (durableSaved)
        {
            saving_ = false; creating_ = false; conflict_ = true;
            SetStatus(L"已保存，但界面刷新失败；请重新加载核对。当前输入仍保留，请勿重复新建。", true);
            RefreshActions(); return true;
        }
        saving_ = false; SetStatus(L"保存未完成。项目名称需为 1–160 个字符，目标最多 4096 个字符；当前输入仍保留。", true);
        RefreshActions(); return false;
    }
}

bool ProjectSpaceWindow::Commit(ProjectSpaceRecord candidate, std::wstring_view message) noexcept
{
    if (!original_ || IsBusy() || conflict_ || !store_.CanWrite()) return false;
    saving_ = true;
    if (!store_.Commit(candidate, *original_))
    {
        saving_ = false; conflict_ = store_.ErrorCode() == ProjectStoreError::Conflict;
        SetStatus(store_.Error(), true); RefreshActions(); return false;
    }
    saving_ = false;
    try
    {
        const auto id = candidate.id, keepDecision = selectedDecisionId_;
        RefreshProjectList(); LoadProject(id); LoadDecision(keepDecision); SetStatus(message);
        return true;
    }
    catch (...) { SetStatus(L"已保存，但界面刷新失败；请重新打开项目空间核对。", true); return true; }
}

void ProjectSpaceWindow::NewProject() noexcept
{
    if (!store_.CanWrite() || IsBusy() || !ProtectDraft()) return;
    try { LoadProject({}); creating_ = true; RefreshActions(); SetStatus(L"写下项目名字和目标后保存。当前尚未建立项目。"); SetFocus(GetDlgItem(window_, Id::Name)); }
    catch (...) { SetStatus(L"暂时无法新建项目。", true); }
}

void ProjectSpaceWindow::NewDecision() noexcept
{
    if (!original_ || IsBusy() || !ProtectDraft()) return;
    try { LoadDecision({}); RefreshSources(); SetStatus(L"写下你的决定；可明确选择已关联来源，或保持“用户手写”。"); SetFocus(GetDlgItem(window_, Id::DecisionText)); }
    catch (...) { SetStatus(L"暂时无法新建决定。", true); }
}

void ProjectSpaceWindow::LinkSource() noexcept
{
    if (!original_ || IsBusy()) return;
    try
    {
        const auto project = original_->id;
        const int selected = static_cast<int>(SendMessageW(GetDlgItem(window_, Id::AvailableSources), CB_GETCURSEL, 0, 0));
        if (sourceReadFailed_ || selected < 0 || static_cast<std::size_t>(selected) >= availableSourceChoices_.size()) return;
        const auto source = availableSourceChoices_[static_cast<std::size_t>(selected)];
        if (!ProtectDraft()) return;
        ReadSources();
        if (!original_ || original_->id != project)
        { SetStatus(L"当前项目已变化，请重新选择要关联的记录。", true); return; }
        if (!SourceCurrent(source))
        { SetStatus(L"刚才选择的原记录版本已变化或不可用。请核对当前正文后重新选择，再关联。", true); return; }
        if (!source.createdAt || source.versionToken.empty()) { SetStatus(L"原记录版本无法确认，暂不能关联。", true); return; }
        auto candidate = *original_;
        if (std::any_of(candidate.sources.begin(), candidate.sources.end(), [&](const auto& linked)
            { return linked.key == source.key && linked.createdAt == source.createdAt; }))
        { SetStatus(L"这个原记录已经关联；如有变化，请选择下方关联并更新版本。"); return; }
        candidate.sources.push_back(source);
        static_cast<void>(Commit(std::move(candidate), L"已明确关联所选原记录，只保存身份与版本，不复制正文。"));
    }
    catch (...) { SetStatus(L"关联未完成，原记录不受影响。", true); }
}

void ProjectSpaceWindow::UnlinkSource() noexcept
{
    if (!original_ || IsBusy()) return;
    try
    {
        const auto project = original_->id;
        const auto target = SelectedLinkedSource();
        if (!target || !ProtectDraft()) return;
        if (!original_ || original_->id != project || !AssociatedExactly(*target))
        { SetStatus(L"刚才选择的关联已变化，未取消其他记录的关联。", true); return; }
        auto candidate = *original_;
        const auto found = std::find(candidate.sources.begin(), candidate.sources.end(), *target);
        if (found == candidate.sources.end()) return;
        candidate.sources.erase(found);
        static_cast<void>(Commit(std::move(candidate), L"已取消关联。决定的历史出处保留，但不能查看其正文；可撤销上次操作。"));
    }
    catch (...) { SetStatus(L"取消关联未完成，原记录不受影响。", true); }
}

void ProjectSpaceWindow::ReconfirmSource() noexcept
{
    if (!original_ || IsBusy()) return;
    try
    {
        const auto project = original_->id;
        const auto target = SelectedLinkedSource();
        if (!target || !ProtectDraft()) return;
        ReadSources();
        if (!original_ || original_->id != project || !AssociatedExactly(*target))
        { SetStatus(L"刚才选择的关联已变化，未更新其他来源版本。", true); return; }
        const auto* source = ResolveSource(*target);
        if (!source || source->reference.versionToken.empty()) return;
        auto candidate = *original_;
        const auto found = std::find(candidate.sources.begin(), candidate.sources.end(), *target);
        if (found == candidate.sources.end()) return;
        *found = source->reference;
        static_cast<void>(Commit(std::move(candidate), L"已确认当前原记录版本。已有决定仍保留其原依据版本；需要时请明确编辑决定来源。"));
    }
    catch (...) { SetStatus(L"关联版本未能更新。", true); }
}

void ProjectSpaceWindow::OpenSource() noexcept
{
    if (!original_ || IsBusy()) return;
    try
    {
        const auto project = original_->id;
        const auto target = SelectedLinkedSource();
        if (!target || !ProtectDraft()) return;
        ReadSources();
        if (!original_ || original_->id != project || !AssociatedExactly(*target)
            || !ResolveSource(*target) || !onOpenSource) return;
        const auto key = target->key;
        if (!onOpenSource(key)) SetStatus(L"原记录未能打开；项目内容保留。", true);
    }
    catch (...) { SetStatus(L"原记录未能打开；项目内容保留。", true); }
}

void ProjectSpaceWindow::LocateDecisionSource() noexcept
{
    if (!original_ || IsBusy()) return;
    try
    {
        const auto project = original_->id;
        const auto reference = SelectedDecisionSource();
        if (!reference) { SetStatus(L"用户手写决定没有外部来源可定位。"); return; }
        if (!AssociatedSource(*reference))
        { SetStatus(L"决定的历史来源已取消关联。请先通过现有记录选择器明确重新关联。", true); return; }
        ReadSources();
        if (!original_ || original_->id != project || !AssociatedSource(*reference)
            || !ResolveSource(*reference))
        { SetStatus(L"决定来源已缺失、身份变化或暂不可读，不能定位其正文。", true); return; }
        const auto target = *AssociatedSource(*reference);
        auto found = std::find(linkedSourceChoices_.begin(), linkedSourceChoices_.end(), target);
        if (found == linkedSourceChoices_.end() && !searchQuery_.empty())
        {
            // Viewing an already associated source never saves or replaces a
            // dirty decision. Clear only the transient search to expose it.
            updating_ = true; SetWindowTextW(GetDlgItem(window_, Id::Search), L""); updating_ = false;
            RefreshSearch();
            found = std::find(linkedSourceChoices_.begin(), linkedSourceChoices_.end(), target);
        }
        if (found == linkedSourceChoices_.end())
        { SetStatus(L"关联列表暂不可定位，当前决定输入仍保留。", true); return; }
        SendMessageW(GetDlgItem(window_, Id::LinkedSources), LB_SETCURSEL,
            static_cast<WPARAM>(found - linkedSourceChoices_.begin()), 0);
        ShowSelectedSource(); ShowDecisionSource(); RefreshActions();
        RECT body{}, state{}, client{};
        if (GetWindowRect(GetDlgItem(window_, Id::SourceBody), &body)
            && GetWindowRect(GetDlgItem(window_, Id::SourceState), &state)
            && GetClientRect(window_, &client))
        {
            MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&body), 2);
            MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&state), 2);
            const int top = std::min(body.top, state.top), bottom = std::max(body.bottom, state.bottom);
            const int margin = RuntimeUiTheme::Scale(12, dpi_);
            const int before = scrollOffset_;
            if (top < bodyViewport_.top + margin) scrollOffset_ += top - bodyViewport_.top - margin;
            else if (bottom > bodyViewport_.bottom - margin) scrollOffset_ += bottom - bodyViewport_.bottom + margin;
            if (scrollOffset_ != before) Layout();
        }
        SetStatus(L"已定位仍关联的决定来源。上方显示当前原文，决定的历史依据版本仍保留。");
    }
    catch (...) { updating_ = false; SetStatus(L"决定来源未能定位，当前输入仍保留。", true); }
}

void ProjectSpaceWindow::OpenLocalPlan() noexcept
{
    if (IsBusy() || !original_ || !onOpenLocalPlan || !store_.CanWrite() || conflict_) return;
    try
    {
        const std::wstring projectId = original_->id;
        if (!ProtectDraft()) return;
        const auto* current = store_.Find(projectId);
        if (!original_ || original_->id != projectId || !current || *current != *original_)
        {
            SetStatus(L"项目已变化，请重新加载后打开本地计划。", true);
            return;
        }
        // The callback may open another tool and pump messages: own the ID.
        if (!onOpenLocalPlan(projectId)) SetStatus(L"本地计划暂时无法打开，项目输入仍保留。", true);
    }
    catch (...) { SetStatus(L"本地计划未能打开，项目输入仍保留。", true); }
}

void ProjectSpaceWindow::DeleteProject() noexcept
{
    if (!original_ || IsBusy() || !ProtectDraft()) return;
    prompting_ = true;
    const int choice = FloatingToolDialog::Show(window_, L"删除这个项目及其关联和决定？\n原备忘、待办和提醒不受影响。成功后可以撤销上次操作。",
        L"删除项目？", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    prompting_ = false;
    if (choice != IDYES) return;
    if (!store_.Remove(original_->id, *original_))
    { conflict_ = store_.ErrorCode() == ProjectStoreError::Conflict; SetStatus(store_.Error(), true); RefreshActions(); return; }
    try { RefreshProjectList(); LoadProject({}); SetStatus(L"项目已删除。原记录未删除，可撤销上次操作。"); }
    catch (...) { SetStatus(L"已删除项目，但界面刷新失败。", true); }
}

void ProjectSpaceWindow::DeleteDecision() noexcept
{
    if (!original_ || !originalDecision_ || IsBusy() || !ProtectDraft()) return;
    try
    {
        if (!originalDecision_) return;
        auto candidate = *original_;
        std::erase_if(candidate.decisions, [&](const auto& decision) { return decision.id == originalDecision_->id; });
        static_cast<void>(Commit(std::move(candidate), L"决定已删除，原记录不受影响；可撤销上次操作。"));
    }
    catch (...) { SetStatus(L"决定未能删除。", true); }
}

void ProjectSpaceWindow::Reload() noexcept
{
    if (IsBusy() || !ProtectDraft()) return;
    try
    {
        const auto id = original_ ? original_->id : L"";
        if (!store_.Reload()) { SetStatus(store_.Error(), true); RefreshActions(); return; }
        RefreshProjectList(); LoadProject(id); ReadSources(); SetStatus(L"已重新加载本地项目资料；原记录未改动。");
    }
    catch (...) { SetStatus(L"重新加载未完成。", true); }
}

void ProjectSpaceWindow::Undo() noexcept
{
    if (IsBusy() || !ProtectDraft()) return;
    try
    {
        const auto id = original_ ? original_->id : L"";
        const auto keepDecision = selectedDecisionId_;
        if (!store_.Undo()) { SetStatus(store_.Error(), true); RefreshActions(); return; }
        RefreshProjectList();
        LoadProject(store_.Find(id) ? id : store_.Projects().empty() ? L"" : store_.Projects().front().id);
        LoadDecision(keepDecision);
        SetStatus(L"已撤销上次项目操作。撤销只影响项目空间，原记录保持原状。");
    }
    catch (...) { SetStatus(L"撤销未完成。", true); }
}

void ProjectSpaceWindow::CancelProjectDraft() noexcept
{
    if (IsBusy()) return;
    try
    {
        for (int id : {Id::Name, Id::Goal, Id::DecisionText}) CompleteEditorComposition(GetDlgItem(window_, id), true);
        const auto decision = selectedDecisionId_;
        updating_ = true;
        SetWindowTextW(GetDlgItem(window_, Id::Name), original_ ? original_->name.c_str() : L"");
        SetWindowTextW(GetDlgItem(window_, Id::Goal), original_ ? original_->goal.c_str() : L"");
        SendMessageW(GetDlgItem(window_, Id::ProjectStatus), CB_SETCURSEL, original_ ? static_cast<WPARAM>(original_->status) : 0, 0);
        updating_ = false; LoadDecision(decision); RefreshActions();
        SetStatus(L"已明确取消本页未保存修改，已保存项目和原记录保持原状。");
    }
    catch (...) { updating_ = false; SetStatus(L"取消修改未完成，当前输入仍保留。", true); }
}

void ProjectSpaceWindow::ClearReviewDraft() noexcept
{
    CompleteEditorComposition(GetDlgItem(window_, Id::ReviewNextGoal), true);
    reviewSelectedSources_.clear();
    const bool wasUpdating = updating_; updating_ = true;
    SetWindowTextW(GetDlgItem(window_, Id::ReviewNextGoal), L"");
    SendMessageW(GetDlgItem(window_, Id::ReviewSources), LB_SETSEL, FALSE, -1);
    updating_ = wasUpdating; RefreshActions();
}

void ProjectSpaceWindow::CancelDraft() noexcept
{
    if (IsBusy()) return;
    CancelProjectDraft(); ClearReviewDraft();
    SetStatus(L"已明确放弃本页未保存的项目修改与回顾输入；已保存的项目、计划和原记录保持原状。");
}

const ProjectFactRow* ProjectSpaceWindow::SelectedReviewFact() const noexcept
{
    if (!factReview_ || !selectedReviewFact_) return nullptr;
    const auto found = std::find_if(factReview_->rows.begin(), factReview_->rows.end(), [&](const auto& row)
        { return row.kind == selectedReviewFact_->first && row.id == selectedReviewFact_->second; });
    return found == factReview_->rows.end() ? nullptr : &*found;
}

void ProjectSpaceWindow::SetReviewView(bool review) noexcept
{
    if (IsBusy() || (review && !original_)) return;
    if (review && !ProtectProjectDraft()) return;
    reviewView_ = review; scrollOffset_ = 0;
    if (review)
    {
        // Review uses only its captured project's fresh association scope.
        sources_.clear(); availableSourceChoices_.clear(); sourceReadFailed_ = true;
        SetWindowTextW(GetDlgItem(window_, Id::SourceBody), L"");
        RefreshFactReview();
    }
    else ReadSources();
    Layout(); SetFocus(GetDlgItem(window_, review ? Id::ReviewFacts : Id::Projects)); EnsureFocusVisible();
}

void ProjectSpaceWindow::RefreshFactReview() noexcept
{
    try
    {
        const auto expected = original_;
        auto fresh = expected && onReadFactReview ? onReadFactReview(*expected) : std::nullopt;
        if (!expected || !fresh || fresh->project != *expected || !original_ || *original_ != *expected)
            throw std::runtime_error("Project review permission or revision changed");
        factReview_ = std::move(fresh); reviewReadFailed_ = false;
        PopulateFactReview(); RefreshActions();
    }
    catch (...)
    {
        updating_ = false; factReview_.reset(); reviewReadFailed_ = true; reviewSourceChoices_.clear();
        SendMessageW(GetDlgItem(window_, Id::ReviewFacts), LB_RESETCONTENT, 0, 0);
        SendMessageW(GetDlgItem(window_, Id::ReviewSources), LB_RESETCONTENT, 0, 0);
        for (int id : {Id::ReviewBody, Id::ReviewSummary}) SetWindowTextW(GetDlgItem(window_, id), L"");
        SetWindowTextW(GetDlgItem(window_, Id::ReviewState), L"项目版本或资料范围已变化，或暂时无法读取。正文和计数已清空；手写目标与明确选择仍保留，请重新加载项目后核对。");
        SetStatus(L"事实回顾未能核实当前项目范围；未读取旧关联资料，未使用缓存正文或完成数。", true);
        RefreshActions();
    }
}

void ProjectSpaceWindow::PopulateFactReview()
{
    if (!factReview_) return;
    const bool wasUpdating = updating_; updating_ = true;
    HWND facts = GetDlgItem(window_, Id::ReviewFacts), choices = GetDlgItem(window_, Id::ReviewSources);
    SendMessageW(facts, LB_RESETCONTENT, 0, 0); SendMessageW(choices, LB_RESETCONTENT, 0, 0);
    SetWindowTextW(GetDlgItem(window_, Id::ReviewBody), L"");
    int selection = -1;
    for (const auto& row : factReview_->rows)
    {
        const auto index = SendMessageW(facts, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row.label.c_str()));
        if (index < 0) throw std::runtime_error("Fact row population failed");
        if (selectedReviewFact_ && row.kind == selectedReviewFact_->first && row.id == selectedReviewFact_->second)
            selection = static_cast<int>(index);
    }
    if (!selectedReviewFact_ && !factReview_->rows.empty())
    {
        selectedReviewFact_ = std::make_pair(factReview_->rows.front().kind, factReview_->rows.front().id);
        selection = 0;
    }
    SendMessageW(facts, LB_SETCURSEL, selection, 0);
    reviewSourceChoices_ = factReview_->planSources;
    for (const auto& ref : reviewSourceChoices_)
    {
        const auto row = std::find_if(factReview_->rows.begin(), factReview_->rows.end(), [&](const auto& value)
            { return value.kind == ProjectFactRowKind::Source && value.canUseForPlan && value.currentRef == ref; });
        if (row == factReview_->rows.end()) throw std::runtime_error("Fact choice identity mismatch");
        const auto index = SendMessageW(choices, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(row->label.c_str()));
        if (index < 0) throw std::runtime_error("Fact choice population failed");
        if (std::find(reviewSelectedSources_.begin(), reviewSelectedSources_.end(), ref) != reviewSelectedSources_.end())
            SendMessageW(choices, LB_SETSEL, TRUE, index);
    }
    SetWindowTextW(GetDlgItem(window_, Id::ReviewSummary), factReview_->summary.c_str());
    updating_ = wasUpdating; ShowReviewFact();
    if (factReview_->project.status == ProjectStatus::Archived)
        SetStatus(L"归档项目只查看事实，不能交接新计划。计划已创建不代表待办已完成。");
    else if (std::any_of(reviewSelectedSources_.begin(), reviewSelectedSources_.end(), [&](const auto& ref)
        { return std::find(reviewSourceChoices_.begin(), reviewSourceChoices_.end(), ref) == reviewSourceChoices_.end(); }))
        SetStatus(L"已选资料版本或关联已变化，旧选择仍保留；请回编辑页核对并更新关联版本，再明确重新选择。", true);
}

void ProjectSpaceWindow::ShowReviewFact() noexcept
{
    try
    {
        const auto* fact = SelectedReviewFact();
        if (!fact || reviewReadFailed_)
        {
            SetWindowTextW(GetDlgItem(window_, Id::ReviewBody), L"");
            SetWindowTextW(GetDlgItem(window_, Id::ReviewState), L"请选择当前项目的事实；只展示仍获明确关联许可的原文，或决定自己的正文。");
        }
        else
        {
            const auto row = *fact;
            std::wstring state = FactStateName(row.sourceState);
            if (row.todoCompleted) state += *row.todoCompleted ? L" 当前待办已完成。" : L" 当前待办未完成。";
            if (row.decisionStatus) state += *row.decisionStatus == ProjectDecisionStatus::Current ? L" 当前决定。" : L" 已被替代的决定。";
            SetWindowTextW(GetDlgItem(window_, Id::ReviewBody), row.body.c_str());
            SetWindowTextW(GetDlgItem(window_, Id::ReviewState), state.c_str());
        }
        RefreshActions();
    }
    catch (...) { SetWindowTextW(GetDlgItem(window_, Id::ReviewBody), L""); SetStatus(L"事实正文无法显示，手写回顾输入仍保留。", true); }
}

void ProjectSpaceWindow::CaptureReviewSources()
{
    if (!factReview_ || reviewReadFailed_ || factReview_->sourceReadFailed) return;
    std::vector<ProjectSourceReference> selected;
    for (std::size_t i = 0; i < reviewSourceChoices_.size(); ++i)
    {
        const auto value = SendMessageW(GetDlgItem(window_, Id::ReviewSources), LB_GETSEL, i, 0);
        if (value == LB_ERR) throw std::runtime_error("Invalid fact source selection");
        if (value) selected.push_back(reviewSourceChoices_[i]);
    }
    // Timer refresh never changes this explicit selection. A deliberate picker
    // change accepts only the exact versions visibly chosen at that moment.
    reviewSelectedSources_ = std::move(selected); RefreshActions();
}

void ProjectSpaceWindow::OpenReviewSource() noexcept
{
    if (IsBusy() || !onOpenSource) return;
    try
    {
        const auto* chosen = SelectedReviewFact();
        if (!factReview_ || !chosen || !chosen->canOpenSource || !chosen->currentRef) return;
        const auto row = *chosen; const auto expected = factReview_->project;
        const ProjectSourceReference reference = *row.currentRef;
        if (!ProtectProjectDraft()) return;
        RefreshFactReview();
        const auto* current = SelectedReviewFact();
        if (!original_ || *original_ != expected || !factReview_ || factReview_->project != expected
            || !current || current->kind != row.kind || current->id != row.id
            || !current->canOpenSource || current->currentRef != reference)
        { SetStatus(L"出处或项目范围已变化，未打开原记录；回顾输入仍保留。", true); return; }
        const ProductivityKey key = reference.key;
        if (!onOpenSource(key)) SetStatus(L"原记录暂时无法安全打开；事实和回顾输入仍保留，请重新核对来源。", true);
    }
    catch (...) { SetStatus(L"原记录未能安全打开，回顾输入仍保留。", true); }
}

void ProjectSpaceWindow::HandoffReviewPreview() noexcept
{
    if (IsBusy() || !onOpenReviewPreview) return;
    try
    {
        CompleteEditorComposition(GetDlgItem(window_, Id::ReviewNextGoal));
        if (!original_ || !factReview_ || reviewReadFailed_ || factReview_->sourceReadFailed) return;
        const auto expected = factReview_->project;
        const auto selected = reviewSelectedSources_;
        const auto goal = Text(GetDlgItem(window_, Id::ReviewNextGoal));
        if (expected.status == ProjectStatus::Archived || selected.empty() || !Nonblank(goal) || goal.size() > 1600) return;
        if (!ProtectProjectDraft()) return;
        RefreshFactReview();
        const auto* saved = store_.Find(expected.id);
        const bool exact = original_ && *original_ == expected && saved && *saved == expected && factReview_
            && factReview_->project == expected && !factReview_->sourceReadFailed && !reviewReadFailed_
            && reviewSelectedSources_ == selected && Text(GetDlgItem(window_, Id::ReviewNextGoal)) == goal
            && std::all_of(selected.begin(), selected.end(), [&](const auto& ref)
                { return std::count(selected.begin(), selected.end(), ref) == 1
                    && std::find(factReview_->planSources.begin(), factReview_->planSources.end(), ref) != factReview_->planSources.end(); });
        if (!exact || !store_.CanWrite())
        { SetStatus(L"项目、资料版本或回顾输入已变化，交接未完成。目标和选择仍保留，请刷新并明确重新选择。", true); RefreshActions(); return; }
        // Host tool switching must run with neither prompting_ nor saving_ held.
        const bool opened = onOpenReviewPreview(expected, selected, goal);
        SetStatus(opened ? L"已交接未保存的回顾模板预览；本页目标和选择仍保留。请到计划页核对并保存预览；尚未确认或执行。"
            : L"回顾交接未完成；本页目标和资料选择仍保留，原计划输入也未自动替换。", !opened);
        RefreshActions();
    }
    catch (...) { SetStatus(L"回顾交接未完成；手写目标和明确选择仍保留，没有自动创建、确认或执行。", true); }
}

void ProjectSpaceWindow::SetStatus(std::wstring_view text, bool error) noexcept
{
    statusError_ = error;
    try { const std::wstring owned(text); SetWindowTextW(GetDlgItem(window_, Id::Status), owned.c_str()); }
    catch (...) { }
    if (window_) InvalidateRect(GetDlgItem(window_, Id::Status), nullptr, TRUE);
}

bool ProjectSpaceWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    {
        HWND focused = GetFocus();
        if (FloatingToolStyle::ImeActive(focused)) return false;
        if (ProtectDraft()) Hide(); return true;
    }
    if (message.message == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0 && message.wParam == VK_RETURN)
    {
        if (reviewView_) return true;
        if (!FloatingToolStyle::ImeActive(GetFocus())) static_cast<void>(SaveDraft());
        return true;
    }
    if (message.message == WM_KEYDOWN && GetKeyState(VK_CONTROL) < 0 && message.wParam == L'F')
    {
        if (IsBusy() || reviewView_ || FloatingToolStyle::ImeActive(GetFocus())) return false;
        HWND search = GetDlgItem(window_, Id::Search);
        if (IsWindowEnabled(search))
        {
            RECT bounds{}, client{}; GetWindowRect(search, &bounds); GetClientRect(window_, &client);
            MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&bounds), 2);
            if (bounds.top < bodyViewport_.top) scrollOffset_ += bounds.top - bodyViewport_.top - RuntimeUiTheme::Scale(12, dpi_);
            else if (bounds.bottom > bodyViewport_.bottom)
                scrollOffset_ += bounds.bottom - bodyViewport_.bottom + RuntimeUiTheme::Scale(12, dpi_);
            Layout(); SetFocus(search); SendMessageW(search, EM_SETSEL, 0, -1);
        }
        return true;
    }
    const bool handled = IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
    if (handled) EnsureFocusVisible();
    return handled;
}

LRESULT CALLBACK ProjectSpaceWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<ProjectSpaceWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<ProjectSpaceWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window; SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    try { return self->Handle(message, wParam, lParam); }
    catch (...) { self->updating_ = false; self->SetStatus(L"页面操作未完成，当前输入仍保留。", true); return 0; }
}

LRESULT ProjectSpaceWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: if (ProtectDraft()) Hide(); return 0;
    case WM_NCHITTEST:
    {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; ScreenToClient(window_, &point);
        for (int id : {Id::Close, Id::LocalPlan, Id::ReviewView, Id::EditingView})
        {
            const HWND child = GetDlgItem(window_, id);
            if (!IsWindowVisible(child)) continue;
            RECT bounds{}; GetWindowRect(child, &bounds);
            MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&bounds), 2);
            if (PtInRect(&bounds, point)) return HTCLIENT;
        }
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
    case WM_TIMER: if (wParam == RefreshTimer && !IsBusy()) { ReadSources(); return 0; } break;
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
            item && item->CtlType == ODT_LISTBOX && item->CtlID == Id::Projects)
        {
            const auto* project = item->itemID < projectIds_.size() ? store_.Find(projectIds_[item->itemID]) : nullptr;
            const auto state = !project ? L"" : project->status == ProjectStatus::Active ? L"进行中"
                : project->status == ProjectStatus::Completed ? L"已完成" : L"已归档";
            const auto detail = project ? std::wstring(state) + (project->goal.empty() ? L"" : L" · " + Preview(project->goal, 24)) : L"";
            RuntimeUiTheme::DrawListRow(*item, dpi_, project ? project->name : L"", detail);
            return TRUE;
        }
        if (reinterpret_cast<DRAWITEMSTRUCT*>(lParam)->CtlType == ODT_BUTTON)
        { RuntimeUiTheme::DrawOutlineButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam)); return TRUE; }
        break;
    case WM_MEASUREITEM:
        if (auto* item = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam); item && item->CtlID == Id::Projects)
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
        if ((id == Id::Name || id == Id::Goal || id == Id::DecisionText || id == Id::ReviewNextGoal) && notification == EN_CHANGE)
        { RefreshActions(); return 0; }
        if (id == Id::Search && notification == EN_CHANGE) { RefreshSearch(); return 0; }
        if ((id == Id::ProjectStatus || id == Id::DecisionStatus || id == Id::DecisionSource || id == Id::AvailableSources)
            && notification == CBN_SELCHANGE)
        { if (id == Id::DecisionSource) ShowDecisionSource(); RefreshActions(); return 0; }
        if (id == Id::Projects && notification == LBN_SELCHANGE)
        {
            const int selected = static_cast<int>(SendMessageW(GetDlgItem(window_, Id::Projects), LB_GETCURSEL, 0, 0));
            if (selected < 0 || static_cast<std::size_t>(selected) >= projectIds_.size()) return 0;
            const auto next = projectIds_[static_cast<std::size_t>(selected)];
            if (original_ && original_->id == next && !creating_) return 0;
            if (!ProtectDraft()) { RestoreProjectSelection(); return 0; }
            LoadProject(next); SetStatus(L"项目来源只供本页查看，不向模型发送资料。"); return 0;
        }
        if (id == Id::Decisions && notification == LBN_SELCHANGE)
        {
            const int selected = static_cast<int>(SendMessageW(GetDlgItem(window_, Id::Decisions), LB_GETCURSEL, 0, 0));
            if (selected < 0 || static_cast<std::size_t>(selected) >= decisionIds_.size()) return 0;
            const auto next = decisionIds_[static_cast<std::size_t>(selected)];
            if (selectedDecisionId_ == next) return 0;
            if (!ProtectDraft()) { RestoreDecisionSelection(); return 0; }
            LoadDecision(next); return 0;
        }
        if (id == Id::LinkedSources && notification == LBN_SELCHANGE) { ShowSelectedSource(); return 0; }
        if (id == Id::ReviewSources && notification == LBN_SELCHANGE) { CaptureReviewSources(); return 0; }
        if (id == Id::ReviewFacts && notification == LBN_SELCHANGE)
        {
            const auto selected = SendMessageW(GetDlgItem(window_, Id::ReviewFacts), LB_GETCURSEL, 0, 0);
            if (!factReview_ || selected < 0 || static_cast<std::size_t>(selected) >= factReview_->rows.size())
                selectedReviewFact_.reset();
            else
            {
                const auto& row = factReview_->rows[static_cast<std::size_t>(selected)];
                selectedReviewFact_ = std::make_pair(row.kind, row.id);
            }
            ShowReviewFact(); return 0;
        }
        if (notification != BN_CLICKED) return 0;
        switch (id)
        {
        case Id::Close: if (ProtectDraft()) Hide(); break;
        case ProjectSpaceControl::NewProject: NewProject(); break;
        case Id::SaveProject:
        case Id::SaveDecision: static_cast<void>(SaveDraft()); break;
        case ProjectSpaceControl::DeleteProject: DeleteProject(); break;
        case ProjectSpaceControl::Reload: Reload(); break;
        case ProjectSpaceControl::Undo: Undo(); break;
        case ProjectSpaceControl::CancelDraft: CancelDraft(); break;
        case ProjectSpaceControl::LinkSource: LinkSource(); break;
        case ProjectSpaceControl::UnlinkSource: UnlinkSource(); break;
        case ProjectSpaceControl::ReconfirmSource: ReconfirmSource(); break;
        case ProjectSpaceControl::OpenSource: OpenSource(); break;
        case Id::ClearSearch:
            updating_ = true; SetWindowTextW(GetDlgItem(window_, Id::Search), L""); updating_ = false;
            RefreshSearch(); break;
        case Id::LocateDecisionSource: LocateDecisionSource(); break;
        case Id::LocalPlan: OpenLocalPlan(); break;
        case Id::ReviewView: SetReviewView(true); break;
        case Id::EditingView: SetReviewView(false); break;
        case Id::ReviewRefresh: if (!IsBusy()) RefreshFactReview(); break;
        case Id::ReviewOpenSource: OpenReviewSource(); break;
        case Id::ReviewHandoff: HandoffReviewPreview(); break;
        case ProjectSpaceControl::NewDecision: NewDecision(); break;
        case ProjectSpaceControl::DeleteDecision: DeleteDecision(); break;
        }
        return 0;
    }
    case WM_NCDESTROY:
    { HWND previous = window_; window_ = nullptr; return DefWindowProcW(previous, message, wParam, lParam); }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
