#include "platform/windows/ProductivitySummaryWindow.h"
#include "platform/windows/FloatingToolStyle.h"
#include "reminder/ReminderSchedule.h"
#include <Windowsx.h>
#include <algorithm>
#include <stdexcept>

namespace V = FloatingToolVisuals;
namespace
{
constexpr int Close = 800, Fold = 801, Pin = 802, Add = 803;
const wchar_t* Name(ProductivityKind kind)
{
    return kind == ProductivityKind::Memo ? L"备忘" : kind == ProductivityKind::Todo ? L"待办" : L"提醒";
}
bool SameRecords(const std::vector<ProductivityRecord>& a, const std::vector<ProductivityRecord>& b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const auto& left, const auto& right)
    {
        return left.key == right.key && left.text == right.text && left.completed == right.completed
            && left.due == right.due && left.attachments == right.attachments;
    });
}
}

ProductivitySummaryWindow::~ProductivitySummaryWindow()
{
    if (window_) DestroyWindow(window_);
    if (font_) DeleteObject(font_);
    if (smallFont_) DeleteObject(smallFont_);
    if (completedFont_) DeleteObject(completedFont_);
}

void ProductivitySummaryWindow::Show(const DesktopCardPlacement& placement, const RECT& work, UINT dpi)
{
    work_ = work; dpi_ = dpi; width_ = placement.width; height_ = placement.height;
    compact_ = placement.compact; topmost_ = placement.topmost;
    if (!window_)
    {
        WNDCLASSW type{}; type.style = CS_DBLCLKS; type.lpfnWndProc = Procedure; type.hInstance = GetModuleHandleW(nullptr);
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW); type.lpszClassName = L"AIFriends.DesktopSummary";
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw std::runtime_error("Desktop summary registration failed");
        // Establish the topmost ownership group before creating native controls.
        if (!CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT | WS_EX_TOPMOST, type.lpszClassName,
            Name(kind_), WS_POPUP | WS_THICKFRAME | WS_CLIPCHILDREN | WS_VSCROLL,
            placement.x, placement.y, RuntimeUiTheme::Scale(width_, dpi_), RuntimeUiTheme::Scale(compact_ ? 64 : height_, dpi_),
            nullptr, nullptr, type.hInstance, this)) throw std::runtime_error("Desktop summary creation failed");
        CreateControls(); FloatingToolStyle::Decorate(window_);
    }
    Refresh(); Layout();
    SetWindowPos(window_, topmost_ ? HWND_TOPMOST : HWND_NOTOPMOST, placement.x, placement.y,
        RuntimeUiTheme::Scale(width_, dpi_), RuntimeUiTheme::Scale(compact_ ? 64 : height_, dpi_), SWP_NOACTIVATE);
    ClampToWorkArea(); ShowWindow(window_, SW_SHOWNOACTIVATE); SetTimer(window_, 1, 1000, nullptr);
}

void ProductivitySummaryWindow::CreateControls()
{
    const auto button = [this](const wchar_t* text, int id)
    {
        HWND child = CreateWindowExW(0, L"BUTTON", text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
        if (!child) throw std::runtime_error("Desktop summary control unavailable");
        V::StyleButton(child); return child;
    };
    close_ = button(L"关闭", Close); fold_ = button(L"收起", Fold);
    add_ = button(L"添加", Add);
    pin_ = button(L"取消置顶", Pin);
    tooltip_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
        window_, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!tooltip_) throw std::runtime_error("Desktop summary hints unavailable");
    for (const HWND child : {pin_,fold_,close_})
    {
        TOOLINFOW tool{sizeof(tool)};tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;tool.hwnd=window_;tool.uId=reinterpret_cast<UINT_PTR>(child);tool.lpszText=LPSTR_TEXTCALLBACKW;
        SendMessageW(tooltip_,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
    }
}

void ProductivitySummaryWindow::Refresh()
{
    auto records = service_.Records(kind_);
    if (kind_ == ProductivityKind::Todo)
        std::stable_sort(records.begin(), records.end(), [](const auto& a, const auto& b) { return !a.completed && b.completed; });
    if (kind_ == ProductivityKind::Reminder)
        std::stable_sort(records.begin(), records.end(), [](const auto& a, const auto& b) { return a.due < b.due; });
    if (!SameRecords(records_, records)) { records_ = std::move(records); Layout(); }
    if (window_)
    {
        SetWindowTextW(window_, (L"小棉 · 全部" + std::wstring(Name(kind_))).c_str());
        InvalidateRect(window_, nullptr, FALSE);
    }
}

RECT ProductivitySummaryWindow::BodyBounds() const noexcept
{
    RECT client{}; GetClientRect(window_, &client);
    return {RuntimeUiTheme::Scale(14, dpi_), RuntimeUiTheme::Scale(46, dpi_),
        client.right - RuntimeUiTheme::Scale(14, dpi_), client.bottom - RuntimeUiTheme::Scale(76, dpi_)};
}

void ProductivitySummaryWindow::Layout()
{
    if (!close_ || layingOut_) return; layingOut_ = true;
    RECT client{}; GetClientRect(window_, &client);
    layout_ = V::ArrangeProductivityCard(client.right * 96.0f / dpi_, client.bottom * 96.0f / dpi_, true, compact_, false);
    layout_.kind = kind_;
    const auto place = [this](HWND child, D2D1_RECT_F bounds)
    {
        const auto r = V::Pixels(bounds, dpi_); MoveWindow(child, r.left, r.top, r.right - r.left, r.bottom - r.top, TRUE);
    };
    place(close_, layout_.close); place(fold_, layout_.fold);
    place(pin_, {layout_.width - 94, 10, layout_.width - 70, 34});
    place(add_, layout_.primary);
    ShowWindow(add_, compact_ ? SW_HIDE : SW_SHOWNA);
    SetWindowTextW(fold_, compact_ ? L"展开" : L"收起"); SetWindowTextW(pin_,topmost_?L"取消置顶":L"置顶便签");
    EnableWindow(add_, service_.CanWrite(kind_));
    if (font_) DeleteObject(font_); if (smallFont_) DeleteObject(smallFont_); if (completedFont_) DeleteObject(completedFont_);
    font_ = FloatingToolStyle::Font(dpi_, 16); smallFont_ = FloatingToolStyle::Font(dpi_, 12);
    LOGFONTW font{}; GetObjectW(font_, sizeof(font), &font); font.lfStrikeOut = TRUE; completedFont_ = CreateFontIndirectW(&font);
    SendMessageW(pin_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    rows_.clear(); contentHeight_ = 0;
    HDC dc = GetDC(window_); const int saved = SaveDC(dc); SelectObject(dc, font_);
    const auto body = BodyBounds(); const int textLeft = body.left + RuntimeUiTheme::Scale(kind_ == ProductivityKind::Todo ? 30 : 4, dpi_);
    for (const auto& record : records_)
    {
        RECT measured{textLeft, 0, body.right - RuntimeUiTheme::Scale(8, dpi_), 0};
        DrawTextW(dc, record.text.c_str(), static_cast<int>(record.text.size()), &measured, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        const int height = std::max(RuntimeUiTheme::Scale(24, dpi_), static_cast<int>(measured.bottom))
            + RuntimeUiTheme::Scale(kind_ == ProductivityKind::Reminder ? 38 : 18, dpi_);
        rows_.push_back({body.left, contentHeight_, body.right, contentHeight_ + height}); contentHeight_ += height;
    }
    RestoreDC(dc, saved); ReleaseDC(window_, dc);
    const int page = std::max(1L, body.bottom - body.top);
    scroll_ = compact_ ? scroll_ : std::clamp(scroll_, 0, std::max(0, contentHeight_ - page));
    SCROLLINFO scroll{sizeof(scroll)}; scroll.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    scroll.nMax = compact_ ? 0 : std::max(0, contentHeight_ - 1); scroll.nPage = compact_ ? 1 : page; scroll.nPos = scroll_;
    SetScrollInfo(window_, SB_VERT, &scroll, TRUE);
    V::ShapeWindow(window_, dpi_, true); InvalidateRect(window_, nullptr, FALSE); layingOut_ = false;
}

RECT ProductivitySummaryWindow::RowBounds(std::wstring_view id) const noexcept
{
    const auto body = BodyBounds();
    for (std::size_t i = 0; i < records_.size() && i < rows_.size(); ++i) if (records_[i].key.id == id)
    {
        auto r = rows_[i]; OffsetRect(&r, 0, body.top - scroll_); return r;
    }
    return {};
}

int ProductivitySummaryWindow::HitRow(POINT point) const noexcept
{
    if (compact_) return -1;
    const auto body = BodyBounds(); if (!PtInRect(&body, point)) return -1;
    point.y += scroll_ - body.top;
    for (std::size_t i = 0; i < rows_.size(); ++i) if (PtInRect(&rows_[i], point)) return static_cast<int>(i);
    return -1;
}

void ProductivitySummaryWindow::Paint(HDC dc)
{
    RECT client{}; GetClientRect(window_, &client); V::PaintProductivityCard(dc, client, dpi_, layout_);
    const auto brush = CreateSolidBrush(V::ProductivityPaperColor(kind_));
    RECT heading{RuntimeUiTheme::Scale(14, dpi_), RuntimeUiTheme::Scale(8, dpi_), client.right - RuntimeUiTheme::Scale(108, dpi_), RuntimeUiTheme::Scale(35, dpi_)};
    FillRect(dc, &heading, brush); SetBkMode(dc, TRANSPARENT); SetTextColor(dc, V::ProductivityWritingColor(kind_)); SelectObject(dc, smallFont_);
    const std::wstring title = std::wstring(Name(kind_)) + L" · " + std::to_wstring(records_.size());
    DrawTextW(dc, title.c_str(), -1, &heading, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    if (compact_)
    {
        RECT brief{RuntimeUiTheme::Scale(16, dpi_), RuntimeUiTheme::Scale(36, dpi_), client.right - RuntimeUiTheme::Scale(16, dpi_), client.bottom - 4};
        const auto pending = std::count_if(records_.begin(), records_.end(), [](const auto& item) { return !item.completed; });
        const std::wstring text = kind_ == ProductivityKind::Todo ? L"未完成 " + std::to_wstring(pending) + L" / 共 " + std::to_wstring(records_.size())
            : L"共 " + std::to_wstring(records_.size()) + L" 条";
        DrawTextW(dc, text.c_str(), -1, &brief, DT_SINGLELINE | DT_NOPREFIX); DeleteObject(brush); return;
    }
    const auto body = BodyBounds(); const int state = SaveDC(dc); IntersectClipRect(dc, body.left, body.top, body.right, body.bottom);
    if (records_.empty())
    {
        RECT empty = body; empty.top += RuntimeUiTheme::Scale(12, dpi_); SelectObject(dc, font_);
        DrawTextW(dc, L"还没有条目，点“添加”记一条。", -1, &empty, DT_WORDBREAK | DT_NOPREFIX);
    }
    for (std::size_t i = 0; i < records_.size() && i < rows_.size(); ++i)
    {
        const auto& record = records_[i]; auto row = rows_[i]; OffsetRect(&row, 0, body.top - scroll_);
        if (row.bottom < body.top || row.top > body.bottom) continue;
        if (selectedId_ == record.key.id) { const auto selected = CreateSolidBrush(RuntimeUiTheme::Field); FillRect(dc, &row, selected); DeleteObject(selected); }
        RECT text = row; text.top += RuntimeUiTheme::Scale(5, dpi_); text.right -= RuntimeUiTheme::Scale(8, dpi_);
        text.left += RuntimeUiTheme::Scale(kind_ == ProductivityKind::Todo ? 30 : 4, dpi_);
        if (kind_ == ProductivityKind::Todo)
        {
            RECT check{row.left + RuntimeUiTheme::Scale(3, dpi_), text.top + 2, row.left + RuntimeUiTheme::Scale(21, dpi_), text.top + RuntimeUiTheme::Scale(18, dpi_) + 2};
            DrawFrameControl(dc, &check, DFC_BUTTON, DFCS_BUTTONCHECK | (record.completed ? DFCS_CHECKED : 0) | (service_.CanWrite(kind_) ? 0 : DFCS_INACTIVE));
        }
        SetTextColor(dc, V::ProductivityWritingColor(kind_, record.completed)); SelectObject(dc, record.completed ? completedFont_ : font_);
        DrawTextW(dc, record.text.c_str(), static_cast<int>(record.text.size()), &text, DT_WORDBREAK | DT_NOPREFIX);
        if (kind_ == ProductivityKind::Reminder)
        {
            RECT due = row; due.left = text.left; due.top = row.bottom - RuntimeUiTheme::Scale(29, dpi_); SelectObject(dc, smallFont_);
            const auto label = FormatReminderDue(record.due, GetCurrentReminderUtcFileTime()); DrawTextW(dc, label.c_str(), -1, &due, DT_SINGLELINE | DT_NOPREFIX);
        }
        const auto pen = CreatePen(PS_SOLID, 1, RuntimeUiTheme::Field); const auto previous = SelectObject(dc, pen);
        MoveToEx(dc, row.left + 4, row.bottom - 5, nullptr); LineTo(dc, row.right - 4, row.bottom - 5); SelectObject(dc, previous); DeleteObject(pen);
    }
    RestoreDC(dc, state); SelectObject(dc, smallFont_); SetTextColor(dc, V::ProductivityWritingColor(kind_));
    auto status = V::Pixels(layout_.meta, dpi_); const auto hint = message_.empty() ? L"双击条目编辑" : message_.c_str();
    DrawTextW(dc, hint, -1, &status, DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX); DeleteObject(brush);
}

void ProductivitySummaryWindow::SetMessage(std::wstring message) { message_ = std::move(message); InvalidateRect(window_, nullptr, FALSE); }
void ProductivitySummaryWindow::Hide() noexcept { if (window_) { KillTimer(window_, 1); ShowWindow(window_, SW_HIDE); } }
void ProductivitySummaryWindow::ClampToWorkArea() noexcept
{
    if (!window_ || work_.right <= work_.left || work_.bottom <= work_.top) return;
    if (MonitorFromRect(&work_, MONITOR_DEFAULTTONULL)) work_ = FloatingToolStyle::WorkArea(window_);
    RECT r{}; GetWindowRect(window_, &r); const int width = std::min(r.right - r.left, work_.right - work_.left), height = std::min(r.bottom - r.top, work_.bottom - work_.top);
    SetWindowPos(window_, nullptr, std::clamp(static_cast<int>(r.left), static_cast<int>(work_.left), static_cast<int>(work_.right) - width),
        std::clamp(static_cast<int>(r.top), static_cast<int>(work_.top), static_cast<int>(work_.bottom) - height), width, height, SWP_NOZORDER | SWP_NOACTIVATE);
}
void ProductivitySummaryWindow::PlacementChanged()
{
    RECT r{}; GetWindowRect(window_, &r); width_ = std::clamp(MulDiv(r.right - r.left, 96, dpi_), 280, 4096);
    if (!compact_) height_ = std::clamp(MulDiv(r.bottom - r.top, 96, dpi_), 248, 4096);
    if (onMoved) onMoved(r, dpi_, compact_);
}
void ProductivitySummaryWindow::SetCompact(bool compact)
{
    if (compact == compact_) return;
    if (!compact_) PlacementChanged(); compact_ = compact;
    SetWindowPos(window_, nullptr, 0, 0, RuntimeUiTheme::Scale(width_, dpi_), RuntimeUiTheme::Scale(compact_ ? 64 : height_, dpi_), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    Layout(); ClampToWorkArea(); PlacementChanged();
}
void ProductivitySummaryWindow::Complete(const ProductivityRecord& record)
{
    const auto current = service_.Find(record.key);
    if (!current || current->text != record.text || current->completed != record.completed)
    { Refresh(); SetMessage(L"条目已变化，请确认后再勾选。"); return; }
    const auto result = service_.Complete(record.key, !record.completed); Refresh(); SetMessage(result.message);
    if (result.success && onFeedback) onFeedback(kind_, !record.completed, result.message);
}
void ProductivitySummaryWindow::Select(int direction)
{
    if (records_.empty()) return;
    auto found = std::find_if(records_.begin(), records_.end(), [this](const auto& item) { return item.key.id == selectedId_; });
    const int index = std::clamp(found == records_.end() ? 0 : static_cast<int>(found - records_.begin()) + direction, 0, static_cast<int>(records_.size()) - 1);
    selectedId_ = records_[index].key.id; const auto body = BodyBounds(); const auto r = RowBounds(selectedId_);
    if (r.top < body.top) scroll_ += r.top - body.top; else if (r.bottom > body.bottom) scroll_ += r.bottom - body.bottom;
    Layout();
}
bool ProductivitySummaryWindow::PreTranslateMessage(const MSG& message)
{
    if (!window_ || !IsWindowVisible(window_) || (message.hwnd != window_ && !IsChild(window_, message.hwnd))) return false;
    if (message.message == WM_KEYDOWN && message.wParam == VK_ESCAPE) { SetCompact(true); return true; }
    if (message.hwnd == window_ && message.message == WM_KEYDOWN
        && (message.wParam == VK_UP || message.wParam == VK_DOWN || message.wParam == VK_RETURN || message.wParam == VK_SPACE))
    { SendMessageW(window_, message.message, message.wParam, message.lParam); return true; }
    return IsDialogMessageW(window_, const_cast<MSG*>(&message)) != FALSE;
}
LRESULT CALLBACK ProductivitySummaryWindow::Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* self = reinterpret_cast<ProductivitySummaryWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) { self = static_cast<ProductivitySummaryWindow*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams); self->window_ = window; SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self)); }
    if (!self) return DefWindowProcW(window, message, wParam, lParam);
    try { return self->Handle(message, wParam, lParam); }
    catch (...) { self->SetMessage(L"操作未完成，原记录仍保留。"); return 0; }
}
LRESULT ProductivitySummaryWindow::Handle(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_NCCALCSIZE: return 0;
    case WM_SIZE: Layout(); return 0;
    case WM_CLOSE: if (!onClose || onClose()) Hide(); return 0;
    case WM_EXITSIZEMOVE: ClampToWorkArea(); PlacementChanged(); return 0;
    case WM_DISPLAYCHANGE: case WM_SETTINGCHANGE: work_ = FloatingToolStyle::WorkArea(window_); ClampToWorkArea(); PlacementChanged(); return 0;
    case WM_DPICHANGED: dpi_ = HIWORD(wParam); { const auto& r = *reinterpret_cast<RECT*>(lParam); SetWindowPos(window_, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE); } Layout(); PlacementChanged(); return 0;
    case WM_GETMINMAXINFO: { auto* info = reinterpret_cast<MINMAXINFO*>(lParam); info->ptMinTrackSize = {RuntimeUiTheme::Scale(280, dpi_), RuntimeUiTheme::Scale(compact_ ? 64 : 248, dpi_)}; info->ptMaxTrackSize = {RuntimeUiTheme::Scale(4096, dpi_), RuntimeUiTheme::Scale(4096, dpi_)}; } return 0;
    case WM_NCHITTEST:
        {
            POINT p{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; ScreenToClient(window_, &p); RECT r{}; GetClientRect(window_, &r); const int edge = RuntimeUiTheme::Scale(7, dpi_);
            if (!compact_) { const bool left = p.x < edge, right = p.x >= r.right - edge, top = p.y < edge, bottom = p.y >= r.bottom - edge;
                if (top && left) return HTTOPLEFT; if (top && right) return HTTOPRIGHT; if (bottom && left) return HTBOTTOMLEFT; if (bottom && right) return HTBOTTOMRIGHT;
                if (left) return HTLEFT; if (right) return HTRIGHT; if (top) return HTTOP; if (bottom) return HTBOTTOM; }
            if (p.y < RuntimeUiTheme::Scale(40, dpi_) && p.x < r.right - RuntimeUiTheme::Scale(108, dpi_)) return HTCAPTION;
            return HTCLIENT;
        }
    case WM_TIMER: Refresh(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: { PAINTSTRUCT p{}; HDC dc = BeginPaint(window_, &p); Paint(dc); EndPaint(window_, &p); } return 0;
    case WM_PRINTCLIENT: Paint(reinterpret_cast<HDC>(wParam)); return 0;
    case WM_DRAWITEM:
        { auto layout = layout_; layout.capture = true; const auto role = wParam == Close ? V::ProductivityButtonRole::Close : wParam == Fold ? V::ProductivityButtonRole::Fold : wParam == Pin ? V::ProductivityButtonRole::Pin : V::ProductivityButtonRole::Primary;
            V::PaintProductivityButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam), dpi_, layout, role,wParam==Pin&&topmost_); } return TRUE;
    case WM_NOTIFY:
        if(reinterpret_cast<NMHDR*>(lParam)->code==TTN_GETDISPINFOW)
        {
            auto& hint=*reinterpret_cast<NMTTDISPINFOW*>(lParam);GetWindowTextW(reinterpret_cast<HWND>(hint.hdr.idFrom),hint.szText,static_cast<int>(std::size(hint.szText)));hint.lpszText=hint.szText;return 0;
        }
        break;
    case WM_CTLCOLORSTATIC: { SetBkColor(reinterpret_cast<HDC>(wParam), V::ProductivityPaperColor(kind_)); SetTextColor(reinterpret_cast<HDC>(wParam), V::ProductivityWritingColor(kind_)); SetDCBrushColor(reinterpret_cast<HDC>(wParam), V::ProductivityPaperColor(kind_)); return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH)); }
    case WM_COMMAND:
        if (HIWORD(wParam) != BN_CLICKED) break;
        if (LOWORD(wParam) == Close) SendMessageW(window_, WM_CLOSE, 0, 0);
        else if (LOWORD(wParam) == Fold) SetCompact(!compact_);
        else if (LOWORD(wParam) == Add && onCreate) onCreate();
        else if (LOWORD(wParam) == Pin) { topmost_ = !topmost_; SetWindowPos(window_, topmost_ ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);SetWindowTextW(pin_,topmost_?L"取消置顶":L"置顶便签");InvalidateRect(pin_,nullptr,FALSE); PlacementChanged(); }
        return 0;
    case WM_MOUSEWHEEL: scroll_ -= GET_WHEEL_DELTA_WPARAM(wParam) * RuntimeUiTheme::Scale(48, dpi_) / WHEEL_DELTA; Layout(); return 0;
    case WM_VSCROLL:
        { SCROLLINFO info{sizeof(info)}; info.fMask = SIF_ALL; GetScrollInfo(window_, SB_VERT, &info);
            switch (LOWORD(wParam)) { case SB_LINEUP: scroll_ -= RuntimeUiTheme::Scale(24, dpi_); break; case SB_LINEDOWN: scroll_ += RuntimeUiTheme::Scale(24, dpi_); break; case SB_PAGEUP: scroll_ -= info.nPage; break; case SB_PAGEDOWN: scroll_ += info.nPage; break; case SB_THUMBTRACK: scroll_ = info.nTrackPos; break; case SB_TOP: scroll_ = 0; break; case SB_BOTTOM: scroll_ = contentHeight_; break; } Layout(); } return 0;
    case WM_LBUTTONDOWN:
        { const int row = HitRow({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}); pressed_.reset(); if (row >= 0) { selectedId_ = records_[row].key.id; if (kind_ == ProductivityKind::Todo && GET_X_LPARAM(lParam) < RuntimeUiTheme::Scale(42, dpi_)) pressed_ = records_[row]; SetFocus(window_); InvalidateRect(window_, nullptr, FALSE); } } return 0;
    case WM_LBUTTONUP:
        { const int row = HitRow({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}); const auto pressed = pressed_; pressed_.reset(); if (pressed && row >= 0 && records_[row].key == pressed->key && GET_X_LPARAM(lParam) < RuntimeUiTheme::Scale(42, dpi_)) Complete(*pressed); } return 0;
    case WM_LBUTTONDBLCLK:
        { const int row = HitRow({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}); if (row >= 0 && onEdit) { const auto key = records_[row].key; if (!onEdit(key)) SetMessage(L"请先处理已有编辑草稿。"); } } return 0;
    case WM_KEYDOWN:
        if (wParam == VK_UP || wParam == VK_DOWN) { Select(wParam == VK_UP ? -1 : 1); return 0; }
        if (wParam == VK_RETURN || wParam == VK_SPACE) { const auto selected = std::find_if(records_.begin(), records_.end(), [this](const auto& row) { return row.key.id == selectedId_; }); if (selected != records_.end()) { const auto record = *selected; if (wParam == VK_SPACE && kind_ == ProductivityKind::Todo) Complete(record); else if (onEdit) static_cast<void>(onEdit(record.key)); } return 0; }
        break;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}
