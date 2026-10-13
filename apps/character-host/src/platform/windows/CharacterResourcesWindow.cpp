#include "platform/windows/CharacterResourcesWindow.h"
#include "character/CharacterAppearanceCatalog.h"
#include "platform/windows/FloatingToolStyle.h"
#include "platform/windows/FloatingToolDialog.h"

#include <Windowsx.h>
#include <algorithm>
#include <stdexcept>
#include <utility>

namespace
{
namespace Id = CharacterResourcesControl;
constexpr int Width = 920, Height = 820;
constexpr auto PreviewDuration = std::chrono::seconds(8);
struct BusyScope final
{
    bool& flag;
    explicit BusyScope(bool& value) : flag(value) { flag = true; }
    ~BusyScope() { flag = false; }
};
std::wstring AppearanceLabel(std::wstring_view id)
{
    const auto* appearance = FindCharacterAppearance(id);
    return appearance ? std::wstring(appearance->label) : L"尚未核实";
}
bool SameAppliedState(const CharacterResourcesAppliedState& left, const CharacterResourcesAppliedState& right)
{
    return left.appearanceId == right.appearanceId && left.revision == right.revision && left.rawToken == right.rawToken;
}
const wchar_t* MappingKind(CharacterResourceMappingKind kind) noexcept
{
    switch (kind)
    {
    case CharacterResourceMappingKind::Expression: return L"表情";
    case CharacterResourceMappingKind::Pose: return L"姿态";
    case CharacterResourceMappingKind::Effect: return L"符号";
    case CharacterResourceMappingKind::AnimationFrame: return L"动作帧";
    case CharacterResourceMappingKind::FixedLayer: return L"固定图层";
    }
    return L"映射";
}
}

CharacterResourcesWindow::~CharacterResourcesWindow() { Destroy(); }

void CharacterResourcesWindow::EnsureWindow(HWND owner)
{
    if (window_) return;
    WNDCLASSW type{};
    type.hInstance = GetModuleHandleW(nullptr);
    type.lpfnWndProc = Procedure;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = L"AIFriends.CharacterResources.F1";
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        throw std::runtime_error("Resource window registration failed");
    if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, type.lpszClassName, L"角色资源 · 小棉",
        WS_POPUP | WS_CLIPCHILDREN | WS_VSCROLL, 0, 0, Width, Height, owner, nullptr, type.hInstance, this))
        throw std::runtime_error("Resource window creation failed");
    try { CreateControls(); } catch (...) { Destroy(); throw; }
    FloatingToolStyle::Decorate(window_);
}

void CharacterResourcesWindow::CreateControls()
{
    const auto add = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id)
    {
        const auto extended = id == Id::Preview ? WS_EX_NOREDIRECTIONBITMAP : 0;
        HWND child = CreateWindowExW(extended, type, text, WS_CHILD | WS_VISIBLE | style,
            0, 0, 1, 1, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child) throw std::runtime_error("Resource control creation failed");
        if (std::wstring_view(type) == L"BUTTON")
        {
            FloatingToolVisuals::StyleButton(child);
            RuntimeUiTheme::SetButtonRole(child, id == Id::Apply ? RuntimeUiTheme::ButtonRole::Primary
                : id == Id::Close ? RuntimeUiTheme::ButtonRole::Quiet : RuntimeUiTheme::ButtonRole::Secondary);
        }
        return child;
    };
    add(L"BUTTON", L"关闭", BS_OWNERDRAW | WS_TABSTOP, Id::Close);
    add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, Id::Appearances);
    add(L"BUTTON", L"检查资源", BS_OWNERDRAW | WS_TABSTOP, Id::Inspect);
    add(L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS | WS_VSCROLL | WS_TABSTOP, Id::Mappings);
    for (int id : {Id::AppliedState, Id::Summary, Id::Status}) add(L"STATIC", L"", SS_LEFT, id);
    add(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL | WS_TABSTOP, Id::Details);
    previewWindow_ = add(L"STATIC", L"", SS_LEFT, Id::Preview);
    ShowWindow(previewWindow_, SW_HIDE);
    for (const auto [id, text] : {std::pair{Id::Apply,L"应用所选外观"}, {Id::RestoreDefault,L"恢复经典小棉"},
        {Id::StopPreview,L"停止预览"}, {Id::PlayPreview,L"预览 8 秒"}})
        add(L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, id);
    for (const auto [id, text] : {std::pair{9400,L"角色资源"}, {9401,L"选择已安装外观（候选尚未应用）"},
        {9402,L"独立预览 · 不改变桌面小棉"}, {9403,L"现有表情、动作与图层映射"}, {9404,L"所选映射与本地来源说明"}})
        add(L"STATIC", text, SS_LEFT, id);
    for (const auto& appearance : GetCharacterAppearances())
        if (SendMessageW(GetDlgItem(window_,Id::Appearances), CB_ADDSTRING, 0,
            reinterpret_cast<LPARAM>(appearance.label.data())) < 0) throw std::runtime_error("Resource catalog list failed");
}

bool CharacterResourcesWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
    const std::filesystem::path& installRoot)
{
    if (IsBusy() || work.right <= work.left || work.bottom <= work.top || installRoot.empty()) return false;
    try
    {
        EnsureWindow(owner);
        if (installRoot_ != installRoot)
        {
            StopPreview(false); snapshot_.reset(); previewLoaded_ = false;
            installRoot_ = installRoot;
        }
        dpi_ = dpi ? dpi : USER_DEFAULT_SCREEN_DPI;
        scrollOffset_ = 0;
        RefreshAppliedState();
        if (SendMessageW(GetDlgItem(window_,Id::Appearances),CB_GETCURSEL,0,0) == CB_ERR)
        {
            std::size_t row = 0;
            const auto& catalog = GetCharacterAppearances();
            for (std::size_t i = 0; i < catalog.size(); ++i) if (catalog[i].id == appliedState_.appearanceId) { row = i; break; }
            SendMessageW(GetDlgItem(window_,Id::Appearances),CB_SETCURSEL,row,0);
        }
        FloatingToolStyle::Place(window_,anchor,work,dpi_,Width,Height,topmost);
        Layout(); ShowWindow(window_,SW_SHOW); shadow_.Update(window_,dpi_,false);
        if (!snapshot_ || snapshot_->GetDefinition().GetAppearanceId() != SelectedAppearance()) InspectSelection();
        else if (snapshot_->CanApply())
        {
            try { LoadPreview(); StopPreview(); } catch (...) { SetStatus(L"独立预览暂不可用；资源检查结果仍可查看。",true); }
        }
        SetTimer(window_,Id::StateTimer,500,nullptr);
        RefreshActions(); SetForegroundWindow(window_); SetFocus(GetDlgItem(window_,Id::Appearances));
        EnsureFocusVisible(GetFocus());
        return IsVisible();
    }
    catch (...)
    {
        Hide(); SetStatus(L"角色资源页暂时不能完整打开；未改变桌面小棉。",true); return false;
    }
}

void CharacterResourcesWindow::Hide() noexcept
{
    if (!window_ || IsBusy()) return;
    StopPreview(false); KillTimer(window_,Id::StateTimer);
    ShowWindow(window_,SW_HIDE); shadow_.Update(window_,dpi_,false);
}
void CharacterResourcesWindow::Destroy() noexcept
{
    StopPreview(false);
    previewRenderer_.Shutdown(); rendererReady_ = previewLoaded_ = false;
    shadow_.Destroy();
    if (window_) DestroyWindow(window_);
    window_ = previewWindow_ = nullptr;
    if (font_) DeleteObject(font_); if (titleFont_) DeleteObject(titleFont_);
    if (paperBrush_) DeleteObject(paperBrush_); if (inputBrush_) DeleteObject(inputBrush_);
    font_ = titleFont_ = nullptr; paperBrush_ = inputBrush_ = nullptr;
    snapshot_.reset(); selectedMapping_.reset(); installRoot_.clear();
    checking_ = prompting_ = applying_ = false;
}
bool CharacterResourcesWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void CharacterResourcesWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); }
void CharacterResourcesWindow::SetTopmost(bool topmost) noexcept
{
    if (window_) SetWindowPos(window_,topmost?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    shadow_.Update(window_,dpi_,false);
}
void CharacterResourcesWindow::SetAppliedState(const CharacterResourcesAppliedState& state) noexcept
{
    try { appliedState_ = state; RefreshAppliedState(); } catch (...) { SetStatus(L"实际外观状态暂不可读取。",true); }
}
void CharacterResourcesWindow::RefreshAppliedState() noexcept
{
    try
    {
        if (onReadAppliedState) appliedState_ = onReadAppliedState();
        if (!window_) return;
        std::wstring text = IsKnownCharacterAppearance(appliedState_.appearanceId)
            ? L"桌面实际外观：" + AppearanceLabel(appliedState_.appearanceId)
                + (appliedState_.persisted ? L" · 已保存选择" : L" · 本次状态，尚未保存选择")
            : L"桌面实际外观尚未核实；候选与预览不会替代实际状态。";
        if (!appliedState_.diagnostic.empty()) text += L"\r\n" + appliedState_.diagnostic;
        SetWindowTextW(GetDlgItem(window_,Id::AppliedState),text.c_str()); RefreshActions();
    }
    catch (...)
    {
        appliedState_.appearanceId.clear();
        if (window_) SetWindowTextW(GetDlgItem(window_,Id::AppliedState),L"桌面实际外观不能核实；暂不可应用或恢复。");
        RefreshActions();
    }
}

std::wstring CharacterResourcesWindow::SelectedAppearance() const
{
    const auto row = SendMessageW(GetDlgItem(window_,Id::Appearances),CB_GETCURSEL,0,0);
    const auto& catalog = GetCharacterAppearances();
    if (row < 0 || static_cast<std::size_t>(row) >= catalog.size()) throw std::runtime_error("No explicit resource selection");
    return std::wstring(catalog[static_cast<std::size_t>(row)].id);
}
void CharacterResourcesWindow::SelectAppearance() noexcept
{
    if (IsBusy()) return;
    StopPreview(false); snapshot_.reset(); selectedMapping_.reset(); previewLoaded_ = false;
    SendMessageW(GetDlgItem(window_,Id::Mappings),LB_RESETCONTENT,0,0);
    SetWindowTextW(GetDlgItem(window_,Id::Details),L"");
    SetWindowTextW(GetDlgItem(window_,Id::Summary),L"候选尚未检查或应用。请先检查资源；目录名称不代表资源完整或视觉验收通过。");
    SetStatus(L"所选外观仅是当前窗口的临时选择，关闭不会保存。" ); RefreshActions();
}
void CharacterResourcesWindow::InspectSelection() noexcept
{
    if (IsBusy()) return;
    try
    {
        {
            BusyScope busy(checking_); RefreshActions(); StopPreview(false);
            const auto appearance = SelectedAppearance();
            snapshot_.reset(); previewLoaded_ = false; selectedMapping_.reset();
            SendMessageW(GetDlgItem(window_,Id::Mappings),LB_RESETCONTENT,0,0);
            SetWindowTextW(GetDlgItem(window_,Id::Details),L"");
            SetStatus(L"正在检查当前安装资源，未改变桌面小棉。"); UpdateWindow(window_);
            auto checked = InspectKnownCharacterResources(installRoot_,appearance, {false,true});
            if (!checked || checked->GetToken().empty() || SelectedAppearance() != appearance)
                throw std::runtime_error("Inspection selection changed");
            snapshot_ = std::move(checked); FillInspection();
            if (snapshot_->CanApply())
            {
                try { LoadPreview(); SetStatus(L"检查结果已就绪；独立预览不会应用或保存外观。" ); }
                catch (...) { StopPreview(false); SetStatus(L"资源已检查；独立预览未能加载，不显示上一套图片。",true); }
            }
            else SetStatus(L"当前候选不能安全应用；桌面原外观保持可用。",true);
        }
        RefreshActions();
    }
    catch (...)
    {
        snapshot_.reset(); previewLoaded_ = false; StopPreview(false);
        SetWindowTextW(GetDlgItem(window_,Id::Summary),L"检查未完成；不使用旧结果应用新的候选。");
        SetStatus(L"当前候选检查失败，请检查安装资源后重试。",true); RefreshActions();
    }
}
void CharacterResourcesWindow::FillInspection()
{
    if (!snapshot_) return;
    std::size_t ready = 0, shared = 0, reuse = 0, broken = 0;
    for (const auto& mapping : snapshot_->GetMappings())
    {
        if (!IsUsableCharacterResourceState(mapping.state)) ++broken;
        else if (mapping.state == CharacterResourceState::SharedFile) ++shared;
        else if (mapping.state == CharacterResourceState::BaseExpressionReuse) ++reuse;
        else ++ready;
        const auto label = std::wstring(MappingKind(mapping.kind)) + L" · " + mapping.label + L" · " + std::wstring(CharacterResourceStateLabel(mapping.state));
        if (SendMessageW(GetDlgItem(window_,Id::Mappings),LB_ADDSTRING,0,reinterpret_cast<LPARAM>(label.c_str())) < 0)
            throw std::runtime_error("Resource mapping list failed");
    }
    std::wstring summary = AppearanceLabel(snapshot_->GetDefinition().GetAppearanceId())
        + (snapshot_->CanApply() ? L" · 默认图可用，可明确应用" : L" · 当前不可应用")
        + L"\r\n可用映射 " + std::to_wstring(ready) + L" · 共用图片 " + std::to_wstring(shared)
        + L" · 复用基础表情 " + std::to_wstring(reuse) + L" · 缺失或异常 " + std::to_wstring(broken)
        + L"\r\n宿主版本兼容性：未知。图片共用不代表每个动作都有独立美术。"
        + L"\r\n本地清单只作来源声明；不执行脚本，不验证外部授权或视觉接受度。";
    if (!snapshot_->IsComplete()) summary += L"\r\n部分映射不完整，逐行查看原因；渲染回退不代表原件完整。";
    SetWindowTextW(GetDlgItem(window_,Id::Summary),summary.c_str());
    std::wstring details = L"选择映射查看对应资源与预览。\r\n安装资源清单：";
    for (const auto& manifest : snapshot_->GetManifests())
    {
        details += L"\r\n" + manifest.relativePath.generic_wstring() + L" · " + std::wstring(CharacterResourceStateLabel(manifest.state));
        if (!manifest.diagnostic.empty()) details += L"\r\n" + manifest.diagnostic;
    }
    SetWindowTextW(GetDlgItem(window_,Id::Details),details.c_str());
}

void CharacterResourcesWindow::LoadPreview()
{
    if (!snapshot_ || !snapshot_->CanApply() || snapshot_->GetDefinition().GetAppearanceId() != SelectedAppearance())
        throw std::runtime_error("No usable checked preview");
    RECT client{}; GetClientRect(previewWindow_,&client);
    if (client.right <= 0 || client.bottom <= 0) throw std::runtime_error("No preview viewport");
    if (!rendererReady_)
    {
        previewRenderer_.Initialize(previewWindow_,static_cast<unsigned>(client.right),static_cast<unsigned>(client.bottom));
        rendererReady_ = true;
    }
    previewRenderer_.LoadCharacterAssetsChecked(snapshot_);
    previewRenderer_.SetExpression(snapshot_->GetDefinition().GetDefaultExpression());
    previewRenderer_.SetVisualState({}); previewRenderer_.ClearAnimationFrame();
    previewRenderer_.Render(); previewLoaded_ = true; ShowWindow(previewWindow_,SW_SHOWNA);
}

void CharacterResourcesWindow::RenderMapping(std::size_t index)
{
    if (!snapshot_ || snapshot_->GetDefinition().GetAppearanceId() != SelectedAppearance() || index >= snapshot_->GetMappings().size())
        throw std::runtime_error("Invalid mapping selection");
    const auto& mapping = snapshot_->GetMappings()[index];
    if (!IsUsableCharacterResourceState(mapping.state)) throw std::runtime_error("Broken mapping cannot be previewed");
    if (!previewLoaded_) LoadPreview();
    previewRenderer_.ClearAnimationFrame(); previewRenderer_.SetVisualState({});
    previewRenderer_.SetExpression(mapping.expression.value_or(mapping.baseExpression.value_or(snapshot_->GetDefinition().GetDefaultExpression())));
    if (mapping.pose)
    {
        if (!previewRenderer_.IsPoseAvailable(*mapping.pose)) throw std::runtime_error("Pose unavailable");
        CharacterVisualState state{}; state.pose = *mapping.pose; previewRenderer_.SetVisualState(state);
    }
    if (mapping.effect)
    {
        if (!previewRenderer_.IsEffectAvailable(*mapping.effect)) throw std::runtime_error("Effect unavailable");
        CharacterVisualState state{}; state.effect = *mapping.effect; state.compositionEffectOverride = *mapping.effect;
        previewRenderer_.SetVisualState(state);
    }
    if (mapping.animationKind && mapping.baseExpression && mapping.frameIndex)
    {
        if (!previewRenderer_.SetAnimationFrame(*mapping.animationKind,*mapping.baseExpression,*mapping.frameIndex))
            throw std::runtime_error("Animation frame unavailable");
    }
    previewRenderer_.Render(); ShowWindow(previewWindow_,SW_SHOWNA);
}

void CharacterResourcesWindow::SelectMapping() noexcept
{
    if (IsBusy()) return;
    StopPreview(false); selectedMapping_.reset();
    try
    {
        const auto row = SendMessageW(GetDlgItem(window_,Id::Mappings),LB_GETCURSEL,0,0);
        if (!snapshot_ || snapshot_->GetDefinition().GetAppearanceId() != SelectedAppearance()
            || row < 0 || static_cast<std::size_t>(row) >= snapshot_->GetMappings().size())
        { SetWindowTextW(GetDlgItem(window_,Id::Details),L"请选择当前检查结果中的一条映射。"); RefreshActions(); return; }
        selectedMapping_ = static_cast<std::size_t>(row);
        const auto& mapping = snapshot_->GetMappings()[*selectedMapping_];
        std::wstring details = std::wstring(MappingKind(mapping.kind)) + L" · " + mapping.label + L"\r\n状态：" + std::wstring(CharacterResourceStateLabel(mapping.state));
        details += mapping.relativePath ? L"\r\n资源：" + mapping.relativePath->generic_wstring() : L"\r\n按既有定义复用基础表情，不新增美术。";
        if (!mapping.diagnostic.empty()) details += L"\r\n" + mapping.diagnostic;
        if (mapping.fileIndex && *mapping.fileIndex < snapshot_->GetFiles().size())
        {
            const auto& file = snapshot_->GetFiles()[*mapping.fileIndex];
            details += L"\r\n图像 " + std::to_wstring(file.widthPx) + L" × " + std::to_wstring(file.heightPx)
                + L" · " + std::to_wstring(file.bytes) + L" 字节";
        }
        for (const auto& manifest : snapshot_->GetManifests())
        {
            details += L"\r\n清单 " + manifest.relativePath.generic_wstring() + L" · " + std::wstring(CharacterResourceStateLabel(manifest.state));
            for (const auto& claim : manifest.claims) details += L"\r\n" + claim.label + L"（本地声明）：" + claim.value;
        }
        SetWindowTextW(GetDlgItem(window_,Id::Details),details.c_str());
        if (!IsUsableCharacterResourceState(mapping.state))
        { SetStatus(L"这条映射缺失或异常，不显示回退图片冒充该资源；可查看检查原因。",true); RefreshActions(); return; }
        RenderMapping(*selectedMapping_); previewStarted_ = std::chrono::steady_clock::now();
        SetTimer(window_,Id::PreviewTimer,33,nullptr);
        SetStatus(L"正在独立预览所选映射；8 秒后恢复本面板默认表情。桌面小棉未改变。" ); RefreshActions();
    }
    catch (...)
    {
        StopPreview(false); SetStatus(L"所选映射预览未完成，不显示旧画面冒充成功。",true); RefreshActions();
    }
}
void CharacterResourcesWindow::PlayPreview() noexcept
{
    if (IsBusy() || !snapshot_ || !selectedMapping_ || *selectedMapping_ >= snapshot_->GetMappings().size()) return;
    try
    {
        StopPreview(false); RenderMapping(*selectedMapping_);
        const auto& mapping = snapshot_->GetMappings()[*selectedMapping_];
        if (mapping.animationKind && mapping.baseExpression)
        {
            if (!previewRenderer_.IsAnimationClipAvailable(*mapping.animationKind,*mapping.baseExpression))
                throw std::runtime_error("Whole animation unavailable");
            playingKind_ = *mapping.animationKind; playingBase_ = *mapping.baseExpression;
        }
        previewStarted_ = std::chrono::steady_clock::now(); SetTimer(window_,Id::PreviewTimer,33,nullptr);
        SetStatus(L"独立预览最多 8 秒，可随时停止；未应用或保存外观。" ); RefreshActions();
    }
    catch (...) { StopPreview(false); SetStatus(L"该动作不能完整预览；查看缺失映射后再检查。",true); RefreshActions(); }
}
void CharacterResourcesWindow::StopPreview(bool restore) noexcept
{
    if (window_) KillTimer(window_,Id::PreviewTimer);
    playingKind_.reset(); previewStarted_ = {};
    if (!restore)
    {
        if (previewWindow_) ShowWindow(previewWindow_,SW_HIDE);
        return;
    }
    try
    {
        if (!previewLoaded_ || !snapshot_) return;
        if (snapshot_->GetDefinition().GetAppearanceId() != SelectedAppearance())
        { if (previewWindow_) ShowWindow(previewWindow_,SW_HIDE); return; }
        previewRenderer_.ClearAnimationFrame(); previewRenderer_.SetVisualState({});
        previewRenderer_.SetExpression(snapshot_->GetDefinition().GetDefaultExpression()); previewRenderer_.Render();
        if (IsVisible()) ShowWindow(previewWindow_,SW_SHOWNA);
    }
    catch (...) { if (previewWindow_) ShowWindow(previewWindow_,SW_HIDE); previewLoaded_ = false; }
}
void CharacterResourcesWindow::TickPreview() noexcept
{
    if (IsBusy() || !IsVisible() || !snapshot_ || !previewLoaded_ || previewStarted_ == std::chrono::steady_clock::time_point{}) return;
    try
    {
        if (snapshot_->GetDefinition().GetAppearanceId() != SelectedAppearance())
        { StopPreview(false); SetStatus(L"候选已变化；请重新检查再预览。",true); RefreshActions(); return; }
        const auto elapsed = std::chrono::steady_clock::now() - previewStarted_;
        if (elapsed >= PreviewDuration)
        { StopPreview(); SetStatus(L"独立预览已结束，已恢复本面板默认表情；桌面外观未改变。" ); RefreshActions(); return; }
        if (playingKind_)
        {
            const auto* clip = snapshot_->GetDefinition().FindAnimationClip(*playingKind_,playingBase_);
            const auto frame = clip ? clip->GetFrameIndex(elapsed,CharacterAnimationPlayback::Loop) : std::nullopt;
            if (!frame || !previewRenderer_.SetAnimationFrame(*playingKind_,playingBase_,*frame)) throw std::runtime_error("Preview frame unavailable");
            previewRenderer_.Render();
        }
    }
    catch (...) { StopPreview(false); SetStatus(L"独立动作预览已停止；未更改桌面外观。",true); RefreshActions(); }
}

void CharacterResourcesWindow::ApplySelection(bool restoreDefault) noexcept
{
    if (IsBusy() || !onApply) return;
    try
    {
        [&]
        {
        BusyScope operation(applying_);
        RefreshActions();
        const auto selected = SelectedAppearance();
        const auto selectedSnapshot = snapshot_;
        const auto target = restoreDefault ? InspectKnownCharacterResources(installRoot_,L"chibi_v1", {false,true}) : selectedSnapshot;
        if (!target || !target->CanApply() || (!restoreDefault && target->GetDefinition().GetAppearanceId() != selected))
        { SetStatus(L"当前目标尚未通过资源检查，未应用或恢复。",true); return; }
        RefreshAppliedState();
        const auto expected = appliedState_;
        if (!IsKnownCharacterAppearance(expected.appearanceId))
        { SetStatus(L"桌面实际外观尚未核实，未应用或恢复。",true); return; }
        const auto token = target->GetToken();
        StopPreview();
        int answer = IDCANCEL;
        {
            BusyScope busy(prompting_); RefreshActions();
            const std::wstring text = restoreDefault
                ? L"恢复经典小棉外观？\r\n仅恢复角色外观与临时预览，不清除个人资料，不改变声音、缩放或陪伴安排。"
                : L"应用“" + AppearanceLabel(target->GetDefinition().GetAppearanceId()) + L"”？\r\n检查结果不等于视觉验收；缺失的可选映射仍可能使用既有回退。\r\n本次应用与保存选择将分别显示结果。";
            answer = FloatingToolDialog::Show(window_,text,L"角色外观",MB_OKCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
        }
        if (answer != IDOK) { SetStatus(L"已取消；桌面外观和保存选择未改变。" ); RefreshActions(); return; }
        RefreshAppliedState();
        if (SelectedAppearance() != selected || snapshot_ != selectedSnapshot || token != target->GetToken()
            || !SameAppliedState(expected,appliedState_) || !RevalidateCharacterResourceInspection(*target))
        { SetStatus(L"候选、资源或实际外观已变化；请重新检查并确认。当前选择仍保留。",true); RefreshActions(); return; }
        const auto result = onApply(target,expected,restoreDefault);
        appliedState_ = result.current;
        RefreshAppliedState();
        if (result.applied && result.persisted)
            SetStatus(restoreDefault ? L"已恢复经典小棉并保存外观选择；个人资料与声音设置保留。" : L"已应用并保存外观选择。候选预览与桌面实际状态分别显示。" );
        else if (result.applied)
            SetStatus(L"本次外观已应用，但选择未持久保存；重启可能恢复之前的外观。" + (result.error.empty()?std::wstring{}:L"\r\n"+result.error),true);
        else SetStatus(result.error.empty()?L"外观未应用；当前桌面状态以上方实际状态为准。":result.error,true);
        }();
    }
    catch (...) { SetStatus(L"外观操作未能完整确认；请核对上方实际状态后重试。候选仍保留。",true); RefreshAppliedState(); RefreshActions(); }
    RefreshActions();
}

void CharacterResourcesWindow::RefreshActions() noexcept
{
    if (!window_) return;
    bool selectedMatches = false, mappingUsable = false;
    try
    {
        selectedMatches = snapshot_ && snapshot_->GetDefinition().GetAppearanceId() == SelectedAppearance();
        mappingUsable = selectedMatches && selectedMapping_ && *selectedMapping_ < snapshot_->GetMappings().size()
            && previewLoaded_ && IsUsableCharacterResourceState(snapshot_->GetMappings()[*selectedMapping_].state);
        if (mappingUsable)
        {
            const auto& mapping = snapshot_->GetMappings()[*selectedMapping_];
            if (mapping.animationKind && mapping.baseExpression)
                mappingUsable = previewRenderer_.IsAnimationClipAvailable(*mapping.animationKind,*mapping.baseExpression);
            if (mapping.pose) mappingUsable = mappingUsable && previewRenderer_.IsPoseAvailable(*mapping.pose);
            if (mapping.effect) mappingUsable = mappingUsable && previewRenderer_.IsEffectAvailable(*mapping.effect);
        }
    }
    catch (...) {}
    const bool idle = !IsBusy();
    EnableWindow(GetDlgItem(window_,Id::Appearances),idle);
    EnableWindow(GetDlgItem(window_,Id::Inspect),idle);
    EnableWindow(GetDlgItem(window_,Id::Mappings),idle);
    EnableWindow(GetDlgItem(window_,Id::Apply),idle && onApply && selectedMatches && snapshot_->CanApply() && IsKnownCharacterAppearance(appliedState_.appearanceId));
    EnableWindow(GetDlgItem(window_,Id::RestoreDefault),idle && onApply && IsKnownCharacterAppearance(appliedState_.appearanceId));
    EnableWindow(GetDlgItem(window_,Id::PlayPreview),idle && mappingUsable);
    EnableWindow(GetDlgItem(window_,Id::StopPreview),idle && previewLoaded_);
    EnableWindow(GetDlgItem(window_,Id::Close),idle);
}
void CharacterResourcesWindow::SetStatus(std::wstring_view message, bool error) noexcept
{
    statusError_ = error;
    try { const std::wstring copy(message); if (window_) SetWindowTextW(GetDlgItem(window_,Id::Status),copy.c_str()); } catch (...) {}
}

void CharacterResourcesWindow::Layout() noexcept
{
    if (!window_ || !GetDlgItem(window_,Id::Summary) || layingOut_) return;
    layingOut_ = true; BusyScope scope(layingOut_);
    RECT client{}; GetClientRect(window_,&client);
    const auto scale = [this](int value) { return RuntimeUiTheme::Scale(value,dpi_); };
    const int width = std::max(1,MulDiv(client.right,96,dpi_));
    const int height = std::max(1,MulDiv(client.bottom,96,dpi_));
    const bool narrow = width < 700;
    const bool compact = height < 500;
    const int bodyTop = compact ? 76 : 128;
    const int footerTop = std::max(0,height - (compact ? 64 : 130));
    const int bodyHeight = std::max(1,footerTop-bodyTop-12);
    const int selectorTop = compact ? 64 : 0;
    const int summaryHeight = narrow ? 170 : 122;
    const int previewY = compact ? selectorTop + 82 + summaryHeight + 14 : narrow ? 266 : 214;
    const int previewHeight = std::min(narrow ? 300 : 352,std::max(1,bodyHeight-8));
    const int playY = previewY + previewHeight + 38;
    const int mapY = narrow ? playY + 56 : previewY;
    const int mapHeight = std::min(narrow ? 222 : previewHeight + 80,std::max(1,bodyHeight-8));
    const int detailsY = narrow ? mapY + mapHeight + 54 : std::max(playY + 56,mapY + mapHeight + 54);
    const int detailsHeight = std::min(186,std::max(1,bodyHeight-8));
    const int statusY = detailsY + 32 + detailsHeight + 12;
    const int totalHeight = compact ? statusY + 70 : detailsY + 32 + detailsHeight + 12;
    scrollMaximum_ = std::max(0,scale(totalHeight-bodyHeight));
    scrollOffset_ = std::clamp(scrollOffset_,0,scrollMaximum_);
    SCROLLINFO scroll{sizeof(SCROLLINFO)}; scroll.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    scroll.nMax = scale(totalHeight)-1; scroll.nPage = scale(bodyHeight); scroll.nPos = scrollOffset_;
    SetScrollInfo(window_,SB_VERT,&scroll,TRUE);
    GetClientRect(window_,&client);
    const int finalWidth = std::max(1,MulDiv(client.right,96,dpi_));
    bodyViewport_ = {0,scale(bodyTop),client.right,scale(footerTop-12)};
    footerViewport_ = {0,scale(footerTop),client.right,client.bottom};
    const auto fixed = [&](int id,int x,int y,int w,int h)
    { HWND child=GetDlgItem(window_,id); SetWindowRgn(child,nullptr,FALSE); MoveWindow(child,scale(x),scale(y),scale(std::max(1,w)),scale(h),TRUE); };
    const auto body = [&](int id,int x,int y,int w,int h)
    {
        HWND child=GetDlgItem(window_,id);
        const int pixelY=scale(bodyTop+y)-scrollOffset_;
        MoveWindow(child,scale(x),pixelY,scale(std::max(1,w)),scale(h),TRUE);
        RECT actual{}; GetClientRect(child,&actual);
        RECT outer{}; GetWindowRect(child,&outer);
        // Window regions include the nonclient scrollbar; keep its full outer width.
        const int outerWidth=std::max(1,static_cast<int>(outer.right-outer.left));
        HRGN visible=CreateRectRgn(0,std::clamp(scale(bodyTop)-pixelY,0,static_cast<int>(actual.bottom)),outerWidth,
            std::clamp(scale(footerTop-12)-pixelY,0,static_cast<int>(actual.bottom)));
        if (visible && !SetWindowRgn(child,visible,TRUE)) DeleteObject(visible);
    };
    HFONT next = FloatingToolStyle::Font(dpi_,15), title = FloatingToolStyle::Font(dpi_,24,FW_SEMIBOLD);
    if (next && title)
    {
        for (HWND child = GetWindow(window_,GW_CHILD); child; child = GetWindow(child,GW_HWNDNEXT))
            SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(GetDlgCtrlID(child)==9400?title:next),FALSE);
        if (font_) DeleteObject(font_); if (titleFont_) DeleteObject(titleFont_); font_ = next; titleFont_ = title;
    }
    else { if (next) DeleteObject(next); if (title) DeleteObject(title); }
    SendMessageW(GetDlgItem(window_,Id::Mappings),LB_SETITEMHEIGHT,0,scale(38));
    fixed(9400,24,18,finalWidth-128,38); fixed(Id::Close,finalWidth-92,22,68,34);
    if (compact) body(Id::AppliedState,24,0,finalWidth-48,52);
    else fixed(Id::AppliedState,24,64,finalWidth-48,52);
    body(9401,24,selectorTop,finalWidth-48,24);
    body(Id::Appearances,24,selectorTop+32,finalWidth-196,320);
    body(Id::Inspect,finalWidth-152,selectorTop+32,128,38);
    body(Id::Summary,24,selectorTop+82,finalWidth-48,summaryHeight);
    const int previewWidth = narrow ? finalWidth-48 : std::max(280,(finalWidth-72)*2/5);
    body(9402,24,previewY,previewWidth,26); body(Id::Preview,24,previewY+32,previewWidth,previewHeight);
    const int mapX = narrow ? 24 : 48+previewWidth;
    body(9403,mapX,mapY,finalWidth-mapX-24,26); body(Id::Mappings,mapX,mapY+32,finalWidth-mapX-24,mapHeight);
    body(Id::PlayPreview,24,playY,132,38); body(Id::StopPreview,168,playY,132,38);
    body(9404,24,detailsY,finalWidth-48,26); body(Id::Details,24,detailsY+32,finalWidth-48,detailsHeight);
    const int actionWidth=std::max(1,(finalWidth-60)/2);
    fixed(Id::Apply,24,footerTop+14,actionWidth,40); fixed(Id::RestoreDefault,36+actionWidth,footerTop+14,actionWidth,40);
    if (compact) body(Id::Status,24,statusY,finalWidth-48,58);
    else fixed(Id::Status,24,footerTop+64,finalWidth-48,58);
    if (rendererReady_)
    {
        RECT preview{}; GetClientRect(previewWindow_,&preview);
        try { previewRenderer_.Resize(static_cast<unsigned>(std::max(1L,preview.right)),static_cast<unsigned>(std::max(1L,preview.bottom)));
            if (previewLoaded_) previewRenderer_.Render(); }
        catch (...) { ShowWindow(previewWindow_,SW_HIDE); previewLoaded_ = false; }
    }
    shadow_.Update(window_,dpi_,false); InvalidateRect(window_,nullptr,FALSE);
}

void CharacterResourcesWindow::EnsureFocusVisible(HWND control) noexcept
{
    if (!window_ || layingOut_ || !control || !IsChild(window_,control)
        || !IsWindowVisible(control) || !IsWindowEnabled(control)) return;
    const int id = GetDlgCtrlID(control);
    if (id == Id::Close || id == Id::Apply || id == Id::RestoreDefault) return;
    RECT bounds{}; GetWindowRect(control,&bounds);
    MapWindowPoints(nullptr,window_,reinterpret_cast<POINT*>(&bounds),2);
    int next = scrollOffset_;
    const int viewportHeight = bodyViewport_.bottom-bodyViewport_.top;
    if (bounds.bottom-bounds.top > viewportHeight || bounds.top < bodyViewport_.top)
        next += bounds.top-bodyViewport_.top;
    else if (bounds.bottom > bodyViewport_.bottom)
        next += bounds.bottom-bodyViewport_.bottom;
    next = std::clamp(next,0,scrollMaximum_);
    if (next != scrollOffset_) { scrollOffset_ = next; Layout(); }
}

void CharacterResourcesWindow::Paint(HDC dc) noexcept
{
    RECT client{}; GetClientRect(window_,&client); FloatingToolVisuals::PaintMenu(dc,client,dpi_,false);
    const int saved=SaveDC(dc); if(!saved) return;
    const RECT footer = footerViewport_;
    SetDCBrushColor(dc,RuntimeUiTheme::Surface); FillRect(dc,&footer,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetDCPenColor(dc,RuntimeUiTheme::Border); SelectObject(dc,GetStockObject(DC_PEN));
    MoveToEx(dc,RuntimeUiTheme::Scale(24,dpi_),footer.top,nullptr); LineTo(dc,client.right-RuntimeUiTheme::Scale(24,dpi_),footer.top);
    RestoreDC(dc,saved);
}

bool CharacterResourcesWindow::PreTranslateMessage(const MSG& message) noexcept
{
    if (!IsVisible() || (message.hwnd != window_ && !IsChild(window_,message.hwnd))) return false;
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE)
    { if (FloatingToolStyle::ImeActive(GetFocus())) return false; if (!IsBusy()) Hide(); return true; }
    const HWND previousFocus = GetFocus();
    const bool handled = IsDialogMessageW(window_,const_cast<MSG*>(&message)) != FALSE;
    if (message.message == WM_KEYDOWN || GetFocus() != previousFocus) EnsureFocusVisible(GetFocus());
    return handled;
}
LRESULT CALLBACK CharacterResourcesWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<CharacterResourcesWindow*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        self = static_cast<CharacterResourcesWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->window_ = window; SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->Handle(message,wParam,lParam) : DefWindowProcW(window,message,wParam,lParam);
}
LRESULT CharacterResourcesWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_CLOSE: if (!IsBusy()) Hide(); return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_DPICHANGED:
        dpi_ = HIWORD(wParam); if (const auto* rect = reinterpret_cast<RECT*>(lParam))
            SetWindowPos(window_,nullptr,rect->left,rect->top,rect->right-rect->left,rect->bottom-rect->top,SWP_NOZORDER|SWP_NOACTIVATE);
        Layout(); return 0;
    case WM_VSCROLL:
    {
        SCROLLINFO scroll{sizeof(SCROLLINFO)}; scroll.fMask = SIF_TRACKPOS; GetScrollInfo(window_,SB_VERT,&scroll);
        switch (LOWORD(wParam))
        {
        case SB_LINEUP: scrollOffset_ -= RuntimeUiTheme::Scale(32,dpi_); break;
        case SB_LINEDOWN: scrollOffset_ += RuntimeUiTheme::Scale(32,dpi_); break;
        case SB_PAGEUP: scrollOffset_ -= std::max(1,static_cast<int>(bodyViewport_.bottom-bodyViewport_.top)-RuntimeUiTheme::Scale(32,dpi_)); break;
        case SB_PAGEDOWN: scrollOffset_ += std::max(1,static_cast<int>(bodyViewport_.bottom-bodyViewport_.top)-RuntimeUiTheme::Scale(32,dpi_)); break;
        case SB_TOP: scrollOffset_ = 0; break;
        case SB_BOTTOM: scrollOffset_ = scrollMaximum_; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: scrollOffset_ = scroll.nTrackPos; break;
        default: return 0;
        }
        Layout(); return 0;
    }
    case WM_MOUSEWHEEL: scrollOffset_ -= GET_WHEEL_DELTA_WPARAM(wParam) / WHEEL_DELTA * RuntimeUiTheme::Scale(64,dpi_); Layout(); return 0;
    case WM_COMMAND:
        if (IsBusy()) return 0;
        if (LOWORD(wParam) == Id::Appearances && HIWORD(wParam) == CBN_SELCHANGE) { SelectAppearance(); return 0; }
        if (LOWORD(wParam) == Id::Mappings && HIWORD(wParam) == LBN_SELCHANGE) { SelectMapping(); return 0; }
        if (HIWORD(wParam) != BN_CLICKED) return 0;
        switch (LOWORD(wParam))
        {
        case Id::Close: Hide(); break;
        case Id::Inspect: InspectSelection(); break;
        case Id::Apply: ApplySelection(false); break;
        case Id::RestoreDefault: ApplySelection(true); break;
        case Id::PlayPreview: PlayPreview(); break;
        case Id::StopPreview: StopPreview(); SetStatus(L"已停止本面板预览；桌面外观未改变。" ); RefreshActions(); break;
        }
        return 0;
    case WM_TIMER:
        if (wParam == Id::PreviewTimer) { TickPreview(); return 0; }
        if (wParam == Id::StateTimer && IsVisible() && !IsBusy()) { RefreshAppliedState(); return 0; }
        break;
    case WM_PAINT: { PAINTSTRUCT paint{}; const auto dc = BeginPaint(window_,&paint); Paint(dc); EndPaint(window_,&paint); return 0; }
    case WM_PRINTCLIENT: Paint(reinterpret_cast<HDC>(wParam)); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_DRAWITEM:
        if (const auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(lParam))
        {
            if (item->CtlID == Id::Mappings)
            {
                const int saved=SaveDC(item->hDC);
                if (!saved) return TRUE;
                const bool selected=(item->itemState&ODS_SELECTED)!=0;
                SetDCBrushColor(item->hDC,selected?RuntimeUiTheme::Selection:RuntimeUiTheme::Field);
                FillRect(item->hDC,&item->rcItem,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                SetBkMode(item->hDC,TRANSPARENT); SetTextColor(item->hDC,RuntimeUiTheme::Text);
                if(font_) SelectObject(item->hDC,font_);
                if(item->itemID!=static_cast<UINT>(-1))
                {
                    const auto length=SendMessageW(item->hwndItem,LB_GETTEXTLEN,item->itemID,0);
                    if(length>=0 && length<65536)
                    {
                        std::wstring text(static_cast<std::size_t>(length)+1,L'\0');
                        SendMessageW(item->hwndItem,LB_GETTEXT,item->itemID,reinterpret_cast<LPARAM>(text.data()));
                        RECT bounds=item->rcItem; InflateRect(&bounds,-RuntimeUiTheme::Scale(10,dpi_),0);
                        DrawTextW(item->hDC,text.c_str(),static_cast<int>(length),&bounds,DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
                    }
                }
                if((item->itemState&ODS_FOCUS)!=0) DrawFocusRect(item->hDC,&item->rcItem);
                RestoreDC(item->hDC,saved); return TRUE;
            }
            FloatingToolVisuals::PaintUtilityButton(*item,dpi_); return TRUE;
        }
        break;
    case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX:
    {
        const auto dc = reinterpret_cast<HDC>(wParam);
        const int controlId=GetDlgCtrlID(reinterpret_cast<HWND>(lParam));
        const bool input = message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX || controlId == Id::Appearances;
        const bool footer = controlId == Id::Status;
        if (!paperBrush_) paperBrush_ = CreateSolidBrush(FloatingToolStyle::Paper);
        if (!inputBrush_) inputBrush_ = CreateSolidBrush(RuntimeUiTheme::Field);
        SetBkColor(dc,input?RuntimeUiTheme::Field:footer?RuntimeUiTheme::Surface:RuntimeUiTheme::Background);
        SetTextColor(dc,controlId==Id::Status && statusError_?RuntimeUiTheme::Danger:controlId==Id::Status?RuntimeUiTheme::MutedText:RuntimeUiTheme::Text);
        if(footer) { SetDCBrushColor(dc,RuntimeUiTheme::Surface); return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH)); }
        return reinterpret_cast<LRESULT>(input?inputBrush_:paperBrush_);
    }
    }
    return DefWindowProcW(window_,message,wParam,lParam);
}
