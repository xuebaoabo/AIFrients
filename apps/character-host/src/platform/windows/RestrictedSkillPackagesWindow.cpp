#include "platform/windows/RestrictedSkillPackagesWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include <algorithm>
#include <stdexcept>

using namespace RestrictedSkillControl;
namespace { constexpr int Width = 660, Height = 720; }
RestrictedSkillPackagesWindow::~RestrictedSkillPackagesWindow() { Destroy(); }
void RestrictedSkillPackagesWindow::Show(HWND owner, const RECT& anchor, const RECT& work, UINT dpi, bool topmost,
    const std::filesystem::path& sourceRoot, const std::filesystem::path& statePath)
{
    dpi_ = dpi ? dpi : 96;
    if (!initialized_) { packages_.Initialize(sourceRoot, statePath); initialized_ = true; }
    if (!window_)
    {
        WNDCLASSW type{}; type.lpfnWndProc = Procedure; type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW); type.lpszClassName = L"AIFriends.RestrictedSkills.F1";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) throw std::runtime_error("Skill window registration failed");
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT, type.lpszClassName,
            L"小棉 · 受限技能包", WS_POPUP | WS_CLIPCHILDREN, 0, 0, Width, Height, owner, nullptr, type.hInstance, this))
            throw std::runtime_error("Skill window unavailable");
        try { CreateControls(); } catch (...) { Destroy(); throw; }
        FloatingToolStyle::Decorate(window_);
    }
    packages_.onReadInput = [this](const RestrictedSkillInput& expected) -> std::optional<std::wstring>
    {
        if (InputDescriptor() != expected) return std::nullopt;
        return InputText();
    };
    FloatingToolStyle::Place(window_, anchor, work, dpi_, Width, Height, topmost);
    Layout(); Refresh(); ShowWindow(window_, SW_SHOW);
    shadow_.Update(window_, dpi_, false, RuntimeUiTheme::WindowRadius);
    SetForegroundWindow(window_); SetFocus(GetDlgItem(window_, Source));
}
void RestrictedSkillPackagesWindow::CreateControls()
{
    const auto make = [this](const wchar_t* type, const wchar_t* text, DWORD style, int id)
    {
        const HWND h = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!h) throw std::runtime_error("Skill control unavailable");
        return h;
    };
    make(L"STATIC", L"受限技能包 · 只处理本卡文本", 0, 9250);
    make(L"STATIC", L"审查原件", 0, 9251);
    const auto source = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, Source);
    for (const auto& s : RestrictedSkillPackages::Sources())
    {
        const auto label = s.name + L" · v" + std::to_wstring(s.version);
        SendMessageW(source, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
    SendMessageW(source, CB_SETCURSEL, 0, 0);
    make(L"STATIC", L"管理包", 0, 9252);
    const auto pack = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, Package);
    SendMessageW(pack, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"事项文本草稿"));
    SendMessageW(pack, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"英俄词句复习提纲"));
    SendMessageW(pack, CB_SETCURSEL, 0, 0);
    make(L"STATIC", L"", 0, State);
    make(L"STATIC", L"本次文本（最多4096字）", 0, 9253);
    const auto lang = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, Language);
    for (const wchar_t* label : {L"不指定语言", L"英语", L"俄语"}) SendMessageW(lang, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    SendMessageW(lang, CB_SETCURSEL, 0, 0);
    const auto input = make(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL | WS_TABSTOP | WS_BORDER, Input);
    SendMessageW(input, EM_SETLIMITTEXT, 4096, 0);
    make(L"STATIC", L"声明 / 本次计划 / 草稿（可选中文字复制）", 0, 9254);
    make(L"EDIT", L"", ES_MULTILINE | ES_AUTOVSCROLL | ES_READONLY | WS_VSCROLL | WS_TABSTOP | WS_BORDER, Detail);
    make(L"STATIC", L"", 0, Status);
    for (const auto& pair : std::initializer_list<std::pair<int, const wchar_t*>>{
        {Preflight,L"导入预检"},{ConfirmImport,L"确认导入 / 回退"},{Rollback,L"回退预览"},
        {Plan,L"本次计划预览"},{Enable,L"确认启用"},{Run,L"运行本次预览"},{Disable,L"禁用此包"},
        {Revoke,L"撤销全部授权"},{Clear,L"清除文本"},{Reload,L"重新读取"},{Close,L"关闭并撤权"}})
        make(L"BUTTON", pair.second, BS_OWNERDRAW | WS_TABSTOP, pair.first);
}
std::wstring RestrictedSkillPackagesWindow::InputText() const
{
    const HWND input = GetDlgItem(window_, Input); const int n = GetWindowTextLengthW(input);
    if (n < 0 || n > 4096) throw std::runtime_error("Input too large");
    std::wstring text(static_cast<std::size_t>(n) + 1, L'\0');
    GetWindowTextW(input, text.data(), n + 1); text.resize(static_cast<std::size_t>(n)); return text;
}
RestrictedSkillInput RestrictedSkillPackagesWindow::InputDescriptor() const
{
    const auto text = InputText(); const auto index = SendDlgItemMessageW(window_, Language, CB_GETCURSEL, 0, 0);
    const std::string language = index == 1 ? "en" : index == 2 ? "ru" : "";
    return {"input.currentText", RestrictedSkillPackages::InputVersion(text, language), language, text.size()};
}
std::string RestrictedSkillPackagesWindow::PackageId() const
{ return SendDlgItemMessageW(window_, Package, CB_GETCURSEL, 0, 0) == 1 ? "language-outline" : "task-draft"; }
void RestrictedSkillPackagesWindow::Refresh() noexcept
{
    if (!window_) return;
    try
    {
        updating_ = true; const auto id = PackageId(); const auto* record = packages_.Find(id);
        std::wstring state = record ? L"当前 v" + std::to_wstring(record->current) + (record->previous ? L"；可回退 v" + std::to_wstring(record->previous) : L"；无上一版本")
            : L"尚未导入";
        state += packages_.IsEnabled(id) ? L"；本次对象已授权" : L"；未授权";
        state += L"\r\n权限不落盘；重启、关闭本页、输入或包版本改变后须重新确认。";
        SetDlgItemTextW(window_, State, state.c_str());
        const auto& detail = packages_.Output().empty() ? packages_.Preview() : packages_.Output();
        SetDlgItemTextW(window_, Detail, detail.c_str()); SetDlgItemTextW(window_, Status, packages_.Status().c_str());
        const bool writable = packages_.CanWrite();
        EnableWindow(GetDlgItem(window_, Preflight), writable);
        EnableWindow(GetDlgItem(window_, ConfirmImport), writable && packages_.HasImportPreview());
        EnableWindow(GetDlgItem(window_, Rollback), writable && record && record->previous);
        EnableWindow(GetDlgItem(window_, Plan), writable && record);
        EnableWindow(GetDlgItem(window_, Enable), writable && packages_.HasPermissionPreview());
        EnableWindow(GetDlgItem(window_, Run), writable && packages_.IsEnabled(id));
        EnableWindow(GetDlgItem(window_, Disable), packages_.IsEnabled(id));
        updating_ = false;
    }
    catch (...) { updating_ = false; }
}
void RestrictedSkillPackagesWindow::Action(int id) noexcept
{
    if (busy_) return; busy_ = true;
    try
    {
        const auto pack = PackageId();
        switch (id)
        {
        case Preflight:
        {
            const auto index = SendDlgItemMessageW(window_, Source, CB_GETCURSEL, 0, 0);
            if (index >= 0 && index < static_cast<LRESULT>(RestrictedSkillPackages::Sources().size()))
            {
                const auto& selected = RestrictedSkillPackages::Sources()[index];
                SendDlgItemMessageW(window_, Package, CB_SETCURSEL, selected.id == "task-draft" ? 0 : 1, 0);
                static_cast<void>(packages_.Preflight(selected.filename));
            }
            break;
        }
        case ConfirmImport: static_cast<void>(packages_.ConfirmImport()); break;
        case Rollback: static_cast<void>(packages_.PreviewRollback(pack)); break;
        case Plan: static_cast<void>(packages_.PreviewPermission(pack, InputDescriptor())); break;
        case Enable: static_cast<void>(packages_.ConfirmEnable()); break;
        case Run: static_cast<void>(packages_.Run(pack, InputDescriptor())); break;
        case Disable: packages_.Disable(pack); break;
        case Revoke: packages_.DisableAll(); break;
        case Clear: SetDlgItemTextW(window_, Input, L""); packages_.InputChanged(InputDescriptor()); break;
        case Reload: static_cast<void>(packages_.Reload()); break;
        case Close: Hide(); break;
        }
    }
    catch (...) { packages_.DisableAll(); SetDlgItemTextW(window_, Status, L"本次操作无法完成；未授权或执行。请重新预检。"); }
    busy_ = false; Refresh();
}
void RestrictedSkillPackagesWindow::Layout() noexcept
{
    if (!window_) return; RECT bounds{}; GetClientRect(window_, &bounds);
    if (font_) DeleteObject(font_); if (titleFont_) DeleteObject(titleFont_);
    font_ = FloatingToolStyle::Font(dpi_, 14); titleFont_ = FloatingToolStyle::Font(dpi_, 19, FW_SEMIBOLD);
    const int s = RuntimeUiTheme::Scale(1, dpi_);
    // Convert actual client bounds back to DIP. All footer actions stay visible.
    const int width = MulDiv(bounds.right, 96, static_cast<int>(dpi_));
    const int height = MulDiv(bounds.bottom, 96, static_cast<int>(dpi_));
    const auto place = [this](int id, int x, int y, int w, int h)
    {
        const HWND control = GetDlgItem(window_, id);
        MoveWindow(control, RuntimeUiTheme::Scale(x,dpi_), RuntimeUiTheme::Scale(y,dpi_),
            RuntimeUiTheme::Scale(std::max(1,w),dpi_), RuntimeUiTheme::Scale(std::max(1,h),dpi_), TRUE);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(id == 9250 ? titleFont_ : font_), TRUE);
    };
    static_cast<void>(s);
    const int right = width - 20, selectWidth = std::max(140, width - 360);
    place(9250,20,16,width-40,30); place(9251,20,60,90,24);
    place(Source,110,55,selectWidth,180); place(Preflight,right-230,55,105,30); place(ConfirmImport,right-120,55,120,30);
    place(9252,20,100,90,24); place(Package,110,95,selectWidth,150);
    place(Rollback,right-230,95,105,30); place(Reload,right-120,95,120,30);
    place(State,20,138,width-40,42); place(9253,20,188,260,24);
    place(Language,right-265,183,150,150); place(Clear,right-105,183,105,30);
    const int inputHeight = std::clamp((height-460)/2,50,110);
    place(Input,20,218,width-40,inputHeight);
    const int detailTop = 250+inputHeight;
    place(9254,20,226+inputHeight,width-40,24);
    place(Detail,20,detailTop,width-40,std::max(40,height-130-detailTop));
    const int gap = 8, buttonWidth = (width-40-3*gap)/4;
    for (int i=0;i<4;++i) place(Plan+i,20+i*(buttonWidth+gap),height-112,buttonWidth,34);
    place(Revoke,20,height-68,150,34); place(Close,178,height-68,130,34);
    place(Status,320,height-72,width-340,60);
}
void RestrictedSkillPackagesWindow::RevokeAll() noexcept { packages_.DisableAll(); Refresh(); }
void RestrictedSkillPackagesWindow::Hide() noexcept
{ RevokeAll(); if(window_) ShowWindow(window_,SW_HIDE); shadow_.Update(window_, dpi_, false, RuntimeUiTheme::WindowRadius); }
void RestrictedSkillPackagesWindow::Destroy() noexcept
{
    Hide(); packages_.onReadInput = {};
    if(window_) { const auto h=window_; DestroyWindow(h); window_=nullptr; }
    shadow_.Destroy(); if(font_) {DeleteObject(font_);font_=nullptr;} if(titleFont_) {DeleteObject(titleFont_);titleFont_=nullptr;}
}
bool RestrictedSkillPackagesWindow::IsVisible() const noexcept { return window_ && IsWindowVisible(window_); }
void RestrictedSkillPackagesWindow::ClampToWorkArea() noexcept { FloatingToolStyle::Clamp(window_); Layout(); }
void RestrictedSkillPackagesWindow::SetTopmost(bool topmost) noexcept
{ if(window_) SetWindowPos(window_,topmost?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE); }
bool RestrictedSkillPackagesWindow::PreTranslateMessage(const MSG& m) noexcept
{
    if(!IsVisible() || (m.hwnd!=window_ && !IsChild(window_,m.hwnd))) return false;
    if(m.message==WM_KEYDOWN && m.wParam==VK_ESCAPE && !FloatingToolStyle::ImeActive(m.hwnd)) {Hide();return true;}
    return IsDialogMessageW(window_,const_cast<MSG*>(&m))!=FALSE;
}
LRESULT CALLBACK RestrictedSkillPackagesWindow::Procedure(HWND h,UINT m,WPARAM w,LPARAM l)
{
    auto* self=reinterpret_cast<RestrictedSkillPackagesWindow*>(GetWindowLongPtrW(h,GWLP_USERDATA));
    if(m==WM_NCCREATE) {self=static_cast<RestrictedSkillPackagesWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);self->window_=h;SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));}
    return self?self->Handle(m,w,l):DefWindowProcW(h,m,w,l);
}
LRESULT RestrictedSkillPackagesWindow::Handle(UINT m,WPARAM w,LPARAM l)
{
    switch(m)
    {
    case WM_CLOSE: Hide();return 0;
    case WM_SIZE: Layout();return 0;
    case WM_DPICHANGED: dpi_=HIWORD(w);Layout();ClampToWorkArea();return 0;
    case WM_WINDOWPOSCHANGED: shadow_.Update(window_,dpi_,false,RuntimeUiTheme::WindowRadius);break;
    case WM_ERASEBKGND:return 1;
    case WM_PAINT:{PAINTSTRUCT p{};HDC dc=BeginPaint(window_,&p);RECT r{};GetClientRect(window_,&r);FloatingToolVisuals::PaintMenu(dc,r,dpi_);EndPaint(window_,&p);return 0;}
    case WM_DRAWITEM:FloatingToolVisuals::PaintUtilityButton(*reinterpret_cast<DRAWITEMSTRUCT*>(l),dpi_);return TRUE;
    case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:case WM_CTLCOLORLISTBOX:
    {HDC dc=reinterpret_cast<HDC>(w);SetDCBrushColor(dc,FloatingToolStyle::Paper);SetBkColor(dc,FloatingToolStyle::Paper);SetTextColor(dc,FloatingToolStyle::Ink);return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));}
    case WM_COMMAND:
        if(updating_) return 0;
        if(LOWORD(w)==Input && HIWORD(w)==EN_CHANGE || LOWORD(w)==Language && HIWORD(w)==CBN_SELCHANGE)
        {try {packages_.InputChanged(InputDescriptor());} catch(...) {packages_.DisableAll();} Refresh();return 0;}
        if(LOWORD(w)==Package && HIWORD(w)==CBN_SELCHANGE) {packages_.DisableAll();Refresh();return 0;}
        if(LOWORD(w)==Source && HIWORD(w)==CBN_SELCHANGE) {packages_.DisableAll();Refresh();return 0;}
        if(HIWORD(w)==BN_CLICKED) {Action(LOWORD(w));return 0;}
    }
    return DefWindowProcW(window_,m,w,l);
}
