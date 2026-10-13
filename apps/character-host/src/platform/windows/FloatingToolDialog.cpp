#include "platform/windows/FloatingToolDialog.h"
#include "platform/windows/FloatingToolStyle.h"

#include <Windowsx.h>

#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace
{
constexpr int TitleId = 9500, BodyId = 9501, CloseId = 9502;

struct Choice final
{
    int id = 0;
    const wchar_t* label = L"";
    RuntimeUiTheme::ButtonRole role = RuntimeUiTheme::ButtonRole::Secondary;
};

struct DialogState final
{
    HWND owner = nullptr, window = nullptr, titleControl = nullptr, bodyControl = nullptr;
    HWND closeControl = nullptr;
    std::array<HWND, 3> buttons{};
    std::array<Choice, 3> choices{};
    std::wstring title, text;
    unsigned int dpi = USER_DEFAULT_SCREEN_DPI;
    int count = 0, defaultId = 0, cancelId = IDCANCEL;
    HFONT font = nullptr, titleFont = nullptr;
    HBRUSH fieldBrush = nullptr;
    FloatingToolVisuals::ScrollRail rail;
    FloatingToolVisuals::Shadow shadow;

    ~DialogState()
    {
        rail.Destroy(); shadow.Destroy();
        if (font) DeleteObject(font);
        if (titleFont) DeleteObject(titleFont);
        if (fieldBrush) DeleteObject(fieldBrush);
    }

    void Configure(UINT flags)
    {
        using Role = RuntimeUiTheme::ButtonRole;
        switch (flags & MB_TYPEMASK)
        {
        case MB_OK:
            choices[0] = {IDOK, L"知道了", Role::Primary}; count = 1; cancelId = IDOK; break;
        case MB_OKCANCEL:
            choices[0] = {IDOK, L"确定", Role::Primary};
            choices[1] = {IDCANCEL, L"取消", Role::Secondary}; count = 2; break;
        case MB_YESNO:
            choices[0] = {IDYES, L"是", Role::Primary};
            choices[1] = {IDNO, L"否", Role::Secondary}; count = 2; cancelId = IDNO; break;
        case MB_YESNOCANCEL:
            choices[0] = {IDYES, L"是", Role::Primary};
            choices[1] = {IDNO, L"否", Role::Secondary};
            choices[2] = {IDCANCEL, L"取消", Role::Secondary}; count = 3; break;
        default: return;
        }
        const UINT requested = flags & MB_DEFMASK;
        const int index = requested == MB_DEFBUTTON3 ? 2 : requested == MB_DEFBUTTON2 ? 1
            : requested == MB_DEFBUTTON4 ? 3 : count - 1;
        defaultId = choices[std::clamp(index, 0, count - 1)].id;
    }

    void Fonts() noexcept
    {
        HFONT next = RuntimeUiTheme::CreateUiFont(dpi, RuntimeUiTheme::BodyFontSize, FW_NORMAL);
        HFONT heading = RuntimeUiTheme::CreateUiFont(dpi, RuntimeUiTheme::TitleFontSize, FW_SEMIBOLD);
        if (!next || !heading)
        {
            if (next) DeleteObject(next);
            if (heading) DeleteObject(heading);
            return;
        }
        for (HWND child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(child == titleControl ? heading : next), FALSE);
        if (font) DeleteObject(font);
        if (titleFont) DeleteObject(titleFont);
        font = next; titleFont = heading;
    }

    void Layout() noexcept
    {
        if (!bodyControl) return;
        RECT client{}; GetClientRect(window, &client);
        const auto scale = [this](int value) { return RuntimeUiTheme::Scale(value, dpi); };
        const int margin = std::min(scale(20), static_cast<int>(std::max(0L, client.right / 8)));
        const int header = std::min(scale(RuntimeUiTheme::HeaderHeight), static_cast<int>(client.bottom));
        const int footer = std::min(scale(RuntimeUiTheme::FooterHeight), static_cast<int>(client.bottom) - header);
        const int closeWidth = scale(32);
        MoveWindow(titleControl, margin, scale(14),
            std::max(1, static_cast<int>(client.right) - margin * 2 - closeWidth - scale(12)), scale(36), TRUE);
        MoveWindow(closeControl, std::max(0, static_cast<int>(client.right) - margin - closeWidth),
            scale(16), closeWidth, closeWidth, TRUE);
        const int bodyTop = header + scale(16);
        const int bodyHeight = std::max(1, static_cast<int>(client.bottom) - footer - bodyTop - scale(16));
        MoveWindow(bodyControl, margin, bodyTop,
            std::max(1, static_cast<int>(client.right) - margin * 2 - scale(12)), bodyHeight, TRUE);
        RECT body{}; GetWindowRect(bodyControl, &body);
        MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&body), 2);
        rail.Place({body.right + scale(3), body.top, body.right + scale(9), body.bottom}, dpi);
        rail.ClipTo({0, header, client.right, client.bottom - footer});
        const int gap = scale(8);
        const int width = std::max(1, (static_cast<int>(client.right) - margin * 2 - gap * (count - 1)) / std::max(1, count));
        const int buttonHeight = std::min(scale(38), std::max(1, footer - scale(16)));
        for (int index = 0; index < count; ++index)
            MoveWindow(buttons[index], margin + index * (width + gap),
                static_cast<int>(client.bottom) - footer + (footer - buttonHeight) / 2,
                width, buttonHeight, TRUE);
        FloatingToolVisuals::ShapeWindow(window, dpi, false, RuntimeUiTheme::WindowRadius);
        shadow.Update(window, dpi, false, RuntimeUiTheme::WindowRadius);
        InvalidateRect(window, nullptr, FALSE);
    }

    bool Create(HWND handle)
    {
        window = handle;
        RuntimeUiTheme::SetLayoutDpi(window, dpi);
        FloatingToolStyle::Decorate(window);
        fieldBrush = CreateSolidBrush(RuntimeUiTheme::Field);
        if (!fieldBrush) return false;
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        titleControl = CreateWindowExW(0, L"STATIC", title.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT,
            0, 0, 1, 1, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(TitleId)), instance, nullptr);
        bodyControl = CreateWindowExW(0, L"EDIT", text.c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
            0, 0, 1, 1, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(BodyId)), instance, nullptr);
        closeControl = CreateWindowExW(0, L"BUTTON", L"×",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 1, 1, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(CloseId)), instance, nullptr);
        if (!titleControl || !bodyControl || !closeControl) return false;
        RuntimeUiTheme::StyleEdit(bodyControl);
        RuntimeUiTheme::SetButtonRole(closeControl, RuntimeUiTheme::ButtonRole::Quiet);
        for (int index = 0; index < count; ++index)
        {
            buttons[index] = CreateWindowExW(0, L"BUTTON", choices[index].label,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                0, 0, 1, 1, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(choices[index].id)), instance, nullptr);
            if (!buttons[index]) return false;
            RuntimeUiTheme::SetButtonRole(buttons[index], choices[index].role);
        }
        rail.Create(window, bodyControl, true);
        Fonts();
        RECT work = FloatingToolStyle::WorkArea(owner ? owner : window), anchor{};
        if (owner) GetWindowRect(owner, &anchor); else anchor = work;
        std::size_t lines = 3;
        for (wchar_t character : text) if (character == L'\n') ++lines;
        lines += text.size() / 52;
        const int width = std::min(RuntimeUiTheme::Scale(560, dpi), static_cast<int>(work.right - work.left));
        const int height = std::min(RuntimeUiTheme::Scale(180 + static_cast<int>(std::min<std::size_t>(lines, 16)) * 22, dpi),
            static_cast<int>(work.bottom - work.top));
        if (width <= 0 || height <= 0) return false;
        const int x = std::clamp(static_cast<int>(anchor.left + (anchor.right - anchor.left - width) / 2),
            static_cast<int>(work.left), static_cast<int>(work.right) - width);
        const int y = std::clamp(static_cast<int>(anchor.top + (anchor.bottom - anchor.top - height) / 2),
            static_cast<int>(work.top), static_cast<int>(work.bottom) - height);
        SetWindowPos(window, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        SendMessageW(window, DM_SETDEFID, static_cast<WPARAM>(defaultId), 0);
        SetFocus(GetDlgItem(window, defaultId));
        return true;
    }
};

INT_PTR CALLBACK Procedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) noexcept
{
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(window, DWLP_USER));
    try
    {
        if (message == WM_INITDIALOG)
        {
            state = reinterpret_cast<DialogState*>(lParam);
            SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
            if (!state || !state->Create(window)) EndDialog(window, 0);
            return FALSE; // Create selected the declared default, usually cancel.
        }
        if (!state) return FALSE;
        switch (message)
        {
        case WM_CLOSE: EndDialog(window, state->cancelId); return TRUE;
        case WM_COMMAND:
            if (LOWORD(wParam) == CloseId || LOWORD(wParam) == IDCANCEL)
            { EndDialog(window, state->cancelId); return TRUE; }
            for (int index = 0; index < state->count; ++index)
                if (LOWORD(wParam) == state->choices[index].id && HIWORD(wParam) == BN_CLICKED)
                { EndDialog(window, state->choices[index].id); return TRUE; }
            return FALSE;
        case WM_SIZE: state->Layout(); return TRUE;
        case WM_DPICHANGED:
        {
            state->dpi = HIWORD(wParam);
            RuntimeUiTheme::SetLayoutDpi(window, state->dpi);
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) SetWindowPos(window, nullptr, suggested->left, suggested->top,
                suggested->right - suggested->left, suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
            FloatingToolStyle::Clamp(window); state->Fonts(); state->Layout(); return TRUE;
        }
        case WM_NCHITTEST:
        {
            const auto hit = DefWindowProcW(window, message, wParam, lParam);
            if (hit != HTCLIENT)
            { SetWindowLongPtrW(window, DWLP_MSGRESULT, hit); return TRUE; }
            POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; ScreenToClient(window, &point);
            SetWindowLongPtrW(window, DWLP_MSGRESULT,
                point.y < RuntimeUiTheme::Scale(RuntimeUiTheme::HeaderHeight, state->dpi) ? HTCAPTION : HTCLIENT);
            return TRUE;
        }
        case WM_ERASEBKGND: SetWindowLongPtrW(window, DWLP_MSGRESULT, TRUE); return TRUE;
        case WM_PAINT:
        {
            PAINTSTRUCT paint{}; const HDC dc = BeginPaint(window, &paint);
            RECT client{}; GetClientRect(window, &client);
            RuntimeUiTheme::DrawPageSurface(dc, client, state->dpi);
            RECT header = client; header.bottom = std::min(client.bottom, static_cast<LONG>(RuntimeUiTheme::Scale(RuntimeUiTheme::HeaderHeight, state->dpi)));
            RuntimeUiTheme::DrawHeaderSurface(dc, header, state->dpi);
            RECT footer = client; footer.top = std::max(header.bottom, client.bottom - RuntimeUiTheme::Scale(RuntimeUiTheme::FooterHeight, state->dpi));
            RuntimeUiTheme::DrawFooterSurface(dc, footer, state->dpi);
            EndPaint(window, &paint); return TRUE;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        {
            const HDC dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, RuntimeUiTheme::Text);
            if (reinterpret_cast<HWND>(lParam) == state->bodyControl)
            { SetBkColor(dc, RuntimeUiTheme::Field); return reinterpret_cast<INT_PTR>(state->fieldBrush); }
            SetBkMode(dc, TRANSPARENT); return reinterpret_cast<INT_PTR>(GetStockObject(NULL_BRUSH));
        }
        case WM_DRAWITEM:
            if (const auto* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam))
            { RuntimeUiTheme::DrawOutlineButton(*item); return TRUE; }
            return FALSE;
        case WM_DESTROY: state->rail.Destroy(); state->shadow.Destroy(); return TRUE;
        }
    }
    catch (...) { EndDialog(window, 0); return TRUE; }
    return FALSE;
}

std::vector<WORD> Template(const std::wstring& title)
{
    DLGTEMPLATE header{};
    header.style = WS_POPUP | WS_SYSMENU | DS_MODALFRAME | DS_SETFONT;
    header.cx = 360; header.cy = 220;
    std::vector<WORD> value((sizeof(header) + sizeof(WORD) - 1) / sizeof(WORD));
    std::memcpy(value.data(), &header, sizeof(header));
    value.push_back(0); // no menu
    value.push_back(0); // standard #32770 dialog class
    const auto append = [&](std::wstring_view text)
    { for (wchar_t character : text) value.push_back(static_cast<WORD>(character)); value.push_back(0); };
    append(title);
    value.push_back(10);
    append(L"Microsoft YaHei UI");
    return value;
}
}

int FloatingToolDialog::Show(HWND owner, std::wstring_view text, std::wstring_view title, UINT flags) noexcept
{
    try
    {
        if (text.size() > 65536 || title.size() > 256) return 0;
        DialogState state;
        state.owner = owner; state.text.assign(text); state.title.assign(title);
        state.dpi = RuntimeUiTheme::GetLayoutDpi(owner);
        if (!state.dpi) state.dpi = USER_DEFAULT_SCREEN_DPI;
        state.Configure(flags);
        if (!state.count) return 0;
        const auto data = Template(state.title);
        const INT_PTR result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr),
            reinterpret_cast<const DLGTEMPLATE*>(data.data()), owner, Procedure, reinterpret_cast<LPARAM>(&state));
        return result == -1 ? 0 : static_cast<int>(result);
    }
    catch (...) { return 0; }
}
