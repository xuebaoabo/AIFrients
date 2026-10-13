#pragma once

#include <Windows.h>
#include <CommCtrl.h>

#include <algorithm>
#include <string_view>

namespace RuntimeUiTheme
{
inline constexpr wchar_t LayoutDpiProperty[]{
    L'A', L'I', L'F', L'r', L'i', L'e', L'n', L'd', L's', L'.',
    L'R', L'u', L'n', L't', L'i', L'm', L'e', L'U', L'i', L'.',
    L'L', L'a', L'y', L'o', L'u', L't', L'D', L'p', L'i', L'\0'};

// One window-local palette for both GDI controls and the floating D2D pages.
// These are application colours; no system theme or global setting is changed.
constexpr COLORREF Background = RGB(33, 27, 50);        // #211B32
constexpr COLORREF NavigationBackground = RGB(40, 33, 54);
constexpr COLORREF Surface = RGB(48, 39, 62);           // #30273E
constexpr COLORREF SurfaceRaised = RGB(56, 46, 72);
constexpr COLORREF Field = RGB(38, 31, 53);
constexpr COLORREF SurfaceDisabled = RGB(43, 36, 56);
constexpr COLORREF Border = RGB(81, 68, 95);
constexpr COLORREF Focus = RGB(214, 183, 245);
constexpr COLORREF BorderFocused = Focus;
constexpr COLORREF Shadow = RGB(17, 14, 28);
constexpr COLORREF Text = RGB(247, 239, 231);            // #F7EFE7
constexpr COLORREF MutedText = RGB(193, 179, 203);
constexpr COLORREF Accent = RGB(238, 167, 152);          // #EEA798
constexpr COLORREF AccentHover = RGB(245, 184, 170);
constexpr COLORREF AccentPressed = RGB(220, 146, 131);
constexpr COLORREF AccentTint = RGB(75, 53, 68);
constexpr COLORREF AccentText = RGB(42, 32, 51);
constexpr COLORREF Selection = RGB(70, 54, 83);
constexpr COLORREF Success = RGB(184, 214, 181);
constexpr COLORREF SuccessTint = RGB(42, 58, 48);
constexpr COLORREF Warning = RGB(242, 200, 138);
constexpr COLORREF WarningTint = RGB(65, 49, 43);
constexpr COLORREF Danger = RGB(242, 170, 167);
constexpr COLORREF DangerTint = RGB(76, 45, 59);
constexpr COLORREF DisabledText = RGB(144, 130, 150);
constexpr COLORREF SliderTrack = RGB(90, 72, 103);
constexpr int PageMargin = 20;
constexpr int SectionGap = 16;
constexpr int ControlHeight = 38;
constexpr int HeaderHeight = 76;
constexpr int FooterHeight = 64;
constexpr int ListRowHeight = 64;
constexpr int TitleFontSize = 22;
constexpr int BodyFontSize = 15;
constexpr int DetailFontSize = 13;
constexpr int WindowRadius = 18;
constexpr int CardRadius = 12;
constexpr int ControlRadius = 8;

constexpr unsigned int Rgb(COLORREF colour) noexcept
{
    return (static_cast<unsigned int>(GetRValue(colour)) << 16)
        | (static_cast<unsigned int>(GetGValue(colour)) << 8)
        | static_cast<unsigned int>(GetBValue(colour));
}

enum class ButtonRole { Secondary, Primary, Quiet, Danger, Segment };
inline constexpr wchar_t ButtonRoleProperty[] = L"AIFriends.Ui.ButtonRole";
inline constexpr wchar_t ButtonActiveProperty[] = L"AIFriends.Ui.ButtonActive";

inline void SetLayoutDpi(HWND windowHandle, unsigned int dpi) noexcept
{
    if (windowHandle == nullptr) return;
    if (dpi == 0)
    {
        RemovePropW(windowHandle, LayoutDpiProperty);
        return;
    }
    SetPropW(
        windowHandle,
        LayoutDpiProperty,
        reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(dpi)));
}

inline unsigned int GetLayoutDpi(HWND windowHandle) noexcept
{
    const HWND original = windowHandle;
    for (HWND current = windowHandle;
         current != nullptr;
         current = GetParent(current))
    {
        const HANDLE value = GetPropW(current, LayoutDpiProperty);
        if (value != nullptr)
        {
            return static_cast<unsigned int>(
                reinterpret_cast<UINT_PTR>(value));
        }
    }
    return original != nullptr
        ? GetDpiForWindow(original)
        : USER_DEFAULT_SCREEN_DPI;
}

inline int Scale(int value, unsigned int dpi) noexcept
{
    return MulDiv(value, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI);
}

inline HFONT CreateUiFont(unsigned int dpi, int logicalHeight, int weight)
{
    return CreateFontW(
        -Scale(logicalHeight, dpi),
        0,
        0,
        0,
        weight,
        FALSE,
        FALSE,
        FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE,
        L"Microsoft YaHei UI");
}

inline HFONT CreateIconFont(unsigned int dpi, int logicalHeight)
{
    return CreateFontW(
        -Scale(logicalHeight, dpi),
        0,
        0,
        0,
        FW_NORMAL,
        FALSE,
        FALSE,
        FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE,
        L"Segoe MDL2 Assets");
}

inline void Fill(HDC deviceContext, const RECT& rectangle, COLORREF color) noexcept
{
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(deviceContext, &rectangle, brush);
    DeleteObject(brush);
}

inline void FillRounded(
    HDC deviceContext,
    const RECT& rectangle,
    COLORREF color,
    int radius) noexcept
{
    HPEN pen = CreatePen(PS_SOLID, 1, color);
    HBRUSH brush = CreateSolidBrush(color);
    const HGDIOBJ oldPen = SelectObject(deviceContext, pen);
    const HGDIOBJ oldBrush = SelectObject(deviceContext, brush);
    RoundRect(
        deviceContext,
        rectangle.left,
        rectangle.top,
        rectangle.right,
        rectangle.bottom,
        radius,
        radius);
    SelectObject(deviceContext, oldBrush);
    SelectObject(deviceContext, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

inline void DrawCard(HDC deviceContext, const RECT& rectangle, unsigned int dpi) noexcept
{
    RECT shadowRectangle = rectangle;
    OffsetRect(&shadowRectangle, 0, Scale(2, dpi));
    HPEN shadowPen = CreatePen(PS_SOLID, 1, Shadow);
    HBRUSH shadowBrush = CreateSolidBrush(Shadow);
    HGDIOBJ oldPen = SelectObject(deviceContext, shadowPen);
    HGDIOBJ oldBrush = SelectObject(deviceContext, shadowBrush);
    const int radius = Scale(12, dpi);
    RoundRect(
        deviceContext,
        shadowRectangle.left,
        shadowRectangle.top,
        shadowRectangle.right,
        shadowRectangle.bottom,
        radius,
        radius);
    SelectObject(deviceContext, oldBrush);
    SelectObject(deviceContext, oldPen);
    DeleteObject(shadowBrush);
    DeleteObject(shadowPen);

    HPEN pen = CreatePen(PS_SOLID, 1, Border);
    HBRUSH brush = CreateSolidBrush(Surface);
    oldPen = SelectObject(deviceContext, pen);
    oldBrush = SelectObject(deviceContext, brush);
    RoundRect(
        deviceContext,
        rectangle.left,
        rectangle.top,
        rectangle.right,
        rectangle.bottom,
        radius,
        radius);
    SelectObject(deviceContext, oldBrush);
    SelectObject(deviceContext, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

inline void DrawControlFrame(
    HDC deviceContext,
    const RECT& rectangle,
    unsigned int dpi,
    bool enabled,
    bool focused = false) noexcept
{
    const COLORREF borderColor = focused ? BorderFocused : Border;
    HPEN pen = CreatePen(PS_SOLID, 1, borderColor);
    HBRUSH brush = CreateSolidBrush(enabled ? Field : SurfaceDisabled);
    const HGDIOBJ oldPen = SelectObject(deviceContext, pen);
    const HGDIOBJ oldBrush = SelectObject(deviceContext, brush);
    const int radius = Scale(8, dpi);
    RoundRect(
        deviceContext,
        rectangle.left,
        rectangle.top,
        rectangle.right,
        rectangle.bottom,
        radius,
        radius);
    SelectObject(deviceContext, oldBrush);
    SelectObject(deviceContext, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

inline void DrawControlOutline(
    HDC deviceContext,
    const RECT& rectangle,
    unsigned int dpi,
    bool enabled,
    bool focused = false) noexcept
{
    const COLORREF borderColor = focused
        ? BorderFocused
        : (enabled ? Border : SurfaceDisabled);
    HPEN pen = CreatePen(PS_SOLID, 1, borderColor);
    const HGDIOBJ oldPen = SelectObject(deviceContext, pen);
    const HGDIOBJ oldBrush = SelectObject(
        deviceContext, GetStockObject(HOLLOW_BRUSH));
    const int radius = Scale(7, dpi);
    RoundRect(
        deviceContext,
        rectangle.left,
        rectangle.top,
        rectangle.right,
        rectangle.bottom,
        radius,
        radius);
    SelectObject(deviceContext, oldBrush);
    SelectObject(deviceContext, oldPen);
    DeleteObject(pen);
}

inline void DrawEditOutline(HWND control, HDC deviceContext) noexcept
{
    RECT rectangle{};
    GetWindowRect(control, &rectangle);
    OffsetRect(&rectangle, -rectangle.left, -rectangle.top);
    const unsigned int dpi = GetLayoutDpi(control);
    DrawControlOutline(
        deviceContext,
        rectangle,
        dpi,
        IsWindowEnabled(control) != FALSE,
        GetFocus() == control);
}

inline LRESULT CALLBACK EditSubclassProcedure(
    HWND control,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR subclassId,
    DWORD_PTR) noexcept
{
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(control, EditSubclassProcedure, subclassId);
        return DefSubclassProc(control, message, wParam, lParam);
    }
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS
        || message == WM_ENABLE)
    {
        const LRESULT result = DefSubclassProc(control, message, wParam, lParam);
        InvalidateRect(control, nullptr, FALSE);
        return result;
    }
    if (message == WM_PAINT)
    {
        const LRESULT result = DefSubclassProc(control, message, wParam, lParam);
        HDC deviceContext = GetWindowDC(control);
        if (deviceContext != nullptr)
        {
            DrawEditOutline(control, deviceContext);
            ReleaseDC(control, deviceContext);
        }
        return result;
    }
    if (message == WM_PRINTCLIENT)
    {
        const LRESULT result = DefSubclassProc(control, message, wParam, lParam);
        DrawEditOutline(control, reinterpret_cast<HDC>(wParam));
        return result;
    }
    return DefSubclassProc(control, message, wParam, lParam);
}

inline void DrawComboBox(HWND control, HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(control, &client);
    const unsigned int dpi = GetLayoutDpi(control);
    const bool enabled = IsWindowEnabled(control) != FALSE;
    DrawControlFrame(
        deviceContext,
        client,
        dpi,
        enabled,
        GetFocus() == control);

    const int arrowWidth = Scale(32, dpi);
    RECT textRectangle = client;
    textRectangle.left += Scale(12, dpi);
    textRectangle.right -= arrowWidth + Scale(5, dpi);
    wchar_t text[512]{};
    // The face text is the current selection for a dropdown list too. Bound the
    // copy; CB_GETLBTEXT would trust an arbitrary item length with this buffer.
    GetWindowTextW(control, text, static_cast<int>(sizeof(text) / sizeof(text[0])));
    HFONT font = reinterpret_cast<HFONT>(
        SendMessageW(control, WM_GETFONT, 0, 0));
    const HGDIOBJ oldFont = SelectObject(deviceContext, font);
    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, enabled ? Text : DisabledText);
    DrawTextW(deviceContext, text, -1, &textRectangle,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);

    const int centerX = client.right - arrowWidth / 2;
    const int centerY = (client.bottom - client.top) / 2;
    const COLORREF arrowColor = enabled ? MutedText : DisabledText;
    HPEN arrowPen = CreatePen(PS_SOLID, Scale(1, dpi), arrowColor);
    const HGDIOBJ oldPen = SelectObject(deviceContext, arrowPen);
    POINT arrow[3]{
        POINT{centerX - Scale(4, dpi), centerY - Scale(2, dpi)},
        POINT{centerX, centerY + Scale(2, dpi)},
        POINT{centerX + Scale(4, dpi), centerY - Scale(2, dpi)}};
    Polyline(deviceContext, arrow, 3);
    SelectObject(deviceContext, oldPen);
    DeleteObject(arrowPen);
    SelectObject(deviceContext, oldFont);
}

inline LRESULT CALLBACK ComboBoxSubclassProcedure(
    HWND control,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR subclassId,
    DWORD_PTR) noexcept
{
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(control, ComboBoxSubclassProcedure, subclassId);
        return DefSubclassProc(control, message, wParam, lParam);
    }
    if (message == WM_PAINT)
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(control, &paint);
        DrawComboBox(control, deviceContext);
        EndPaint(control, &paint);
        return 0;
    }
    if (message == WM_PRINTCLIENT)
    {
        DrawComboBox(control, reinterpret_cast<HDC>(wParam));
        return 0;
    }
    if (message == WM_ERASEBKGND)
        return 1;
    if (message == WM_NCPAINT)
        return 0;
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS
        || message == WM_ENABLE || message == WM_SETTEXT
        || message == CB_SETCURSEL || message == CB_RESETCONTENT
        || message == CB_ADDSTRING || message == CB_DELETESTRING)
    {
        const LRESULT result = DefSubclassProc(control, message, wParam, lParam);
        InvalidateRect(control, nullptr, FALSE);
        return result;
    }
    return DefSubclassProc(control, message, wParam, lParam);
}

inline void DrawModernCheckControl(
    HWND control,
    HDC deviceContext,
    bool drawAsToggle) noexcept
{
    RECT client{};
    GetClientRect(control, &client);
    const unsigned int dpi = GetLayoutDpi(control);
    const bool enabled = IsWindowEnabled(control) != FALSE;
    const bool checked = SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
    Fill(deviceContext, client, Surface);
    wchar_t text[256]{};
    GetWindowTextW(control, text,
        static_cast<int>(sizeof(text) / sizeof(text[0])));
    HFONT font = reinterpret_cast<HFONT>(
        SendMessageW(control, WM_GETFONT, 0, 0));
    const HGDIOBJ oldFont = SelectObject(deviceContext, font);
    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, enabled ? Text : DisabledText);

    if (drawAsToggle)
    {
        const COLORREF dotColor = checked && enabled ? Success : DisabledText;
        const int centerY = (client.bottom - client.top) / 2;
        RECT dot{Scale(3, dpi), centerY - Scale(3, dpi),
            Scale(9, dpi), centerY + Scale(3, dpi)};
        FillRounded(deviceContext, dot, dotColor, Scale(6, dpi));
        RECT textRectangle = client;
        textRectangle.left += Scale(20, dpi);
        textRectangle.right -= Scale(52, dpi);
        DrawTextW(deviceContext, text, -1, &textRectangle,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        const int trackWidth = Scale(36, dpi);
        const int trackHeight = Scale(20, dpi);
        RECT track{
            client.right - trackWidth,
            centerY - trackHeight / 2,
            client.right,
            centerY + trackHeight / 2};
        const COLORREF trackColor = checked && enabled ? Accent : SliderTrack;
        FillRounded(deviceContext, track, trackColor, trackHeight);
        const int thumbSize = Scale(16, dpi);
        const int thumbLeft = checked
            ? track.right - thumbSize - Scale(2, dpi)
            : track.left + Scale(2, dpi);
        RECT thumb{thumbLeft, track.top + Scale(2, dpi),
            thumbLeft + thumbSize, track.top + Scale(2, dpi) + thumbSize};
        FillRounded(
            deviceContext, thumb, checked && enabled ? AccentText : Text, thumbSize);
    }
    else
    {
        const int boxSize = Scale(18, dpi);
        const int boxTop = (client.bottom - client.top - boxSize) / 2;
        RECT box{Scale(1, dpi), boxTop,
            Scale(1, dpi) + boxSize, boxTop + boxSize};
        if (checked)
            FillRounded(deviceContext, box,
                enabled ? Accent : DisabledText, Scale(5, dpi));
        else
            DrawControlFrame(deviceContext, box, dpi, enabled);
        if (checked)
        {
            HPEN checkPen = CreatePen(
                PS_SOLID, Scale(2, dpi), AccentText);
            const HGDIOBJ oldPen = SelectObject(deviceContext, checkPen);
            POINT check[3]{
                POINT{box.left + Scale(4, dpi), box.top + Scale(9, dpi)},
                POINT{box.left + Scale(8, dpi), box.top + Scale(13, dpi)},
                POINT{box.left + Scale(15, dpi), box.top + Scale(5, dpi)}};
            Polyline(deviceContext, check, 3);
            SelectObject(deviceContext, oldPen);
            DeleteObject(checkPen);
        }
        RECT textRectangle = client;
        textRectangle.left += Scale(29, dpi);
        DrawTextW(deviceContext, text, -1, &textRectangle,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    if (GetFocus() == control)
    {
        RECT focus = client;
        InflateRect(&focus, -Scale(1, dpi), -Scale(1, dpi));
        HPEN pen = CreatePen(PS_SOLID, std::max(1, Scale(1, dpi)), Focus);
        const HGDIOBJ oldPen = SelectObject(deviceContext, pen);
        const HGDIOBJ oldBrush = SelectObject(deviceContext, GetStockObject(HOLLOW_BRUSH));
        RoundRect(deviceContext, focus.left, focus.top, focus.right, focus.bottom,
            Scale(ControlRadius, dpi), Scale(ControlRadius, dpi));
        SelectObject(deviceContext, oldBrush);
        SelectObject(deviceContext, oldPen);
        DeleteObject(pen);
    }
    SelectObject(deviceContext, oldFont);
}

inline LRESULT CALLBACK CheckControlSubclassProcedure(
    HWND control,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR subclassId,
    DWORD_PTR referenceData) noexcept
{
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(control, CheckControlSubclassProcedure, subclassId);
        return DefSubclassProc(control, message, wParam, lParam);
    }
    if (message == WM_PAINT)
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(control, &paint);
        DrawModernCheckControl(control, deviceContext, referenceData != 0);
        EndPaint(control, &paint);
        return 0;
    }
    if (message == WM_PRINTCLIENT)
    {
        DrawModernCheckControl(
            control, reinterpret_cast<HDC>(wParam), referenceData != 0);
        return 0;
    }
    if (message == WM_ERASEBKGND)
        return 1;
    if (message == WM_NCPAINT)
        return 0;
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS
        || message == WM_ENABLE || message == WM_SETTEXT
        || message == BM_SETCHECK)
    {
        const LRESULT result = DefSubclassProc(control, message, wParam, lParam);
        InvalidateRect(control, nullptr, FALSE);
        return result;
    }
    return DefSubclassProc(control, message, wParam, lParam);
}

inline void DrawTrackbar(HWND control, HDC deviceContext) noexcept
{
    RECT client{};
    GetClientRect(control, &client);
    const unsigned int dpi = GetLayoutDpi(control);
    const bool enabled = IsWindowEnabled(control) != FALSE;
    Fill(deviceContext, client, Surface);
    const int left = Scale(7, dpi);
    const int right = static_cast<int>(client.right) - Scale(7, dpi);
    const int trackY = Scale(11, dpi);
    const int trackThickness = Scale(2, dpi);
    RECT track{left, trackY, right, trackY + trackThickness};
    FillRounded(
        deviceContext, track, SliderTrack, std::max(1, trackThickness));

    const int minimum = static_cast<int>(
        SendMessageW(control, TBM_GETRANGEMIN, 0, 0));
    const int maximum = static_cast<int>(
        SendMessageW(control, TBM_GETRANGEMAX, 0, 0));
    const int position = static_cast<int>(
        SendMessageW(control, TBM_GETPOS, 0, 0));
    int thumbCenterX = left;
    if (maximum > minimum && right > left)
    {
        thumbCenterX = left + MulDiv(
            position - minimum, right - left, maximum - minimum);
    }
    if (thumbCenterX < left) thumbCenterX = left;
    if (thumbCenterX > right) thumbCenterX = right;
    track.right = thumbCenterX;
    if (track.right > track.left)
    {
        FillRounded(
            deviceContext,
            track,
            enabled ? Accent : DisabledText,
            std::max(1, trackThickness));
    }

    for (int index = 0; index <= 10; ++index)
    {
        const int x = left + MulDiv(index, right - left, 10);
        RECT tick{x, Scale(23, dpi),
            x + std::max(1, Scale(1, dpi)), Scale(24, dpi)};
        Fill(deviceContext, tick, SliderTrack);
    }

    const int radius = Scale(6, dpi);
    RECT thumb{
        thumbCenterX - radius,
        trackY + trackThickness / 2 - radius,
        thumbCenterX + radius,
        trackY + trackThickness / 2 + radius};
    FillRounded(
        deviceContext,
        thumb,
        enabled ? Accent : DisabledText,
        radius * 2);
}

inline LRESULT CALLBACK TrackbarSubclassProcedure(
    HWND control,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR subclassId,
    DWORD_PTR) noexcept
{
    if (message == WM_NCDESTROY)
    {
        RemoveWindowSubclass(control, TrackbarSubclassProcedure, subclassId);
        return DefSubclassProc(control, message, wParam, lParam);
    }
    if (message == WM_PAINT)
    {
        PAINTSTRUCT paint{};
        HDC deviceContext = BeginPaint(control, &paint);
        DrawTrackbar(control, deviceContext);
        EndPaint(control, &paint);
        return 0;
    }
    if (message == WM_PRINTCLIENT)
    {
        DrawTrackbar(control, reinterpret_cast<HDC>(wParam));
        return 0;
    }
    if (message == WM_ERASEBKGND || message == WM_NCPAINT)
        return 1;
    if (message == WM_ENABLE || message == WM_SETFOCUS
        || message == WM_KILLFOCUS || message == TBM_SETPOS
        || message == TBM_SETRANGE || message == TBM_SETRANGEMIN
        || message == TBM_SETRANGEMAX || message == WM_MOUSEMOVE
        || message == WM_LBUTTONDOWN || message == WM_LBUTTONUP)
    {
        const LRESULT result = DefSubclassProc(control, message, wParam, lParam);
        InvalidateRect(control, nullptr, FALSE);
        return result;
    }
    return DefSubclassProc(control, message, wParam, lParam);
}

inline constexpr wchar_t HotControlProperty[] = L"AIFriends.RuntimeUi.Hot";

inline bool IsControlHot(HWND control) noexcept
{
    return GetPropW(control, HotControlProperty) != nullptr;
}

inline LRESULT CALLBACK OwnerDrawButtonSubclassProcedure(
    HWND control,
    UINT message,
    WPARAM wParam,
    LPARAM lParam,
    UINT_PTR subclassId,
    DWORD_PTR) noexcept
{
    if (message == BM_SETSTYLE)
        wParam = (wParam & ~static_cast<WPARAM>(BS_TYPEMASK)) | BS_OWNERDRAW;
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_NCDESTROY)
    {
        RemovePropW(control, HotControlProperty);
        RemovePropW(control, ButtonRoleProperty);
        RemovePropW(control, ButtonActiveProperty);
        RemoveWindowSubclass(
            control, OwnerDrawButtonSubclassProcedure, subclassId);
        return DefSubclassProc(control, message, wParam, lParam);
    }
    if (message == WM_MOUSEMOVE && !IsControlHot(control))
    {
        SetPropW(control, HotControlProperty,
            reinterpret_cast<HANDLE>(static_cast<INT_PTR>(1)));
        TRACKMOUSEEVENT tracking{};
        tracking.cbSize = sizeof(tracking);
        tracking.dwFlags = TME_LEAVE;
        tracking.hwndTrack = control;
        TrackMouseEvent(&tracking);
        InvalidateRect(control, nullptr, FALSE);
    }
    else if (message == WM_MOUSELEAVE)
    {
        RemovePropW(control, HotControlProperty);
        InvalidateRect(control, nullptr, FALSE);
    }
    else if (message == WM_ENABLE || message == WM_SETFOCUS
        || message == WM_KILLFOCUS)
    {
        const LRESULT result = DefSubclassProc(control, message, wParam, lParam);
        InvalidateRect(control, nullptr, FALSE);
        return result;
    }
    return DefSubclassProc(control, message, wParam, lParam);
}

inline void StyleEdit(HWND control) noexcept
{
    SetWindowSubclass(control, EditSubclassProcedure, 1, 0);
}

inline void StyleComboBox(HWND control) noexcept
{
    SetWindowSubclass(control, ComboBoxSubclassProcedure, 2, 0);
}

inline void StyleCheckControl(HWND control, bool drawAsToggle) noexcept
{
    SetWindowSubclass(
        control,
        CheckControlSubclassProcedure,
        3,
        drawAsToggle ? 1 : 0);
}

inline void StyleTrackbar(HWND control) noexcept
{
    SetWindowSubclass(control, TrackbarSubclassProcedure, 4, 0);
}

inline void StyleOwnerDrawButton(HWND control) noexcept
{
    SetWindowSubclass(control, OwnerDrawButtonSubclassProcedure, 5, 0);
}

inline void SetButtonRole(HWND control, ButtonRole role, bool active = false) noexcept
{
    if (!control) return;
    SetPropW(control, ButtonRoleProperty,
        reinterpret_cast<HANDLE>(static_cast<INT_PTR>(role) + 1));
    if (active) SetPropW(control, ButtonActiveProperty, reinterpret_cast<HANDLE>(1));
    else RemovePropW(control, ButtonActiveProperty);
    StyleOwnerDrawButton(control);
    InvalidateRect(control, nullptr, FALSE);
}

inline ButtonRole GetButtonRole(HWND control, ButtonRole fallback = ButtonRole::Secondary) noexcept
{
    const auto value = reinterpret_cast<INT_PTR>(GetPropW(control, ButtonRoleProperty));
    return value >= 1 && value <= static_cast<INT_PTR>(ButtonRole::Segment) + 1
        ? static_cast<ButtonRole>(value - 1) : fallback;
}

template<class Draw>
inline void PaintBufferedButton(const DRAWITEMSTRUCT& item, Draw draw) noexcept
{
    const int width = item.rcItem.right - item.rcItem.left, height = item.rcItem.bottom - item.rcItem.top;
    if (width <= 0 || height <= 0) return;
    HDC buffer = CreateCompatibleDC(item.hDC);
    HBITMAP bitmap = buffer ? CreateCompatibleBitmap(item.hDC, width, height) : nullptr;
    if (!bitmap)
    {
        if (buffer) DeleteDC(buffer);
        Fill(item.hDC, item.rcItem, Background); draw(item); return;
    }
    const auto previous = SelectObject(buffer, bitmap);
    auto buffered = item; buffered.hDC = buffer; buffered.rcItem = {0, 0, width, height};
    Fill(buffer, buffered.rcItem, Background);
    draw(buffered);
    BitBlt(item.hDC, item.rcItem.left, item.rcItem.top, width, height, buffer, 0, 0, SRCCOPY);
    SelectObject(buffer, previous); DeleteObject(bitmap); DeleteDC(buffer);
}

inline void DrawButtonContent(
    const DRAWITEMSTRUCT& item,
    ButtonRole role,
    bool active = false,
    std::wstring_view glyph = {},
    HFONT glyphFont = nullptr) noexcept
{
    if (item.CtlType != ODT_BUTTON) return;
    const int saved = SaveDC(item.hDC);
    if (!saved) return;
    const unsigned int dpi = GetLayoutDpi(item.hwndItem);
    const bool enabled = IsWindowEnabled(item.hwndItem) != FALSE;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    const bool hot = (item.itemState & ODS_HOTLIGHT) != 0
        || IsControlHot(item.hwndItem)
        || GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
    active = active || GetPropW(item.hwndItem, ButtonActiveProperty) != nullptr;
    const bool primary = role == ButtonRole::Primary;
    const bool danger = role == ButtonRole::Danger;
    const bool quiet = role == ButtonRole::Quiet;
    COLORREF background = primary ? Accent : active ? Selection : quiet ? Background : Surface;
    COLORREF border = primary ? Accent : active ? Focus : quiet ? background : Border;
    COLORREF foreground = primary ? AccentText : danger ? Danger : active ? Focus : Text;
    if (!enabled)
    {
        background = SurfaceDisabled;
        border = Border;
        foreground = DisabledText;
    }
    else if (pressed)
    {
        background = primary ? AccentPressed : danger ? DangerTint : Selection;
        border = primary ? AccentPressed : danger ? Danger : Focus;
    }
    else if (hot)
    {
        background = primary ? AccentHover : danger ? DangerTint : SurfaceRaised;
        border = primary ? AccentHover : danger ? Danger : Focus;
    }
    if (enabled && focused)
        border = BorderFocused;

    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HBRUSH brush = CreateSolidBrush(background);
    const HGDIOBJ oldPen = SelectObject(item.hDC, pen);
    const HGDIOBJ oldBrush = SelectObject(item.hDC, brush);
    const int radius = Scale(ControlRadius, dpi);
    RoundRect(item.hDC, item.rcItem.left, item.rcItem.top,
        item.rcItem.right, item.rcItem.bottom, radius, radius);
    SelectObject(item.hDC, oldBrush);
    SelectObject(item.hDC, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
    if (enabled && focused)
    {
        RECT ring = item.rcItem;
        InflateRect(&ring, -Scale(3, dpi), -Scale(3, dpi));
        HPEN focusPen = CreatePen(PS_SOLID, std::max(1, Scale(1, dpi)), primary ? AccentText : Focus);
        const HGDIOBJ previousPen = SelectObject(item.hDC, focusPen);
        const HGDIOBJ previousBrush = SelectObject(item.hDC, GetStockObject(HOLLOW_BRUSH));
        RoundRect(item.hDC, ring.left, ring.top, ring.right, ring.bottom,
            Scale(ControlRadius - 2, dpi), Scale(ControlRadius - 2, dpi));
        SelectObject(item.hDC, previousBrush);
        SelectObject(item.hDC, previousPen);
        DeleteObject(focusPen);
    }

    wchar_t text[128]{};
    GetWindowTextW(item.hwndItem, text,
        static_cast<int>(sizeof(text) / sizeof(text[0])));
    HFONT textFont = reinterpret_cast<HFONT>(
            SendMessageW(item.hwndItem, WM_GETFONT, 0, 0));
    const HGDIOBJ oldFont = SelectObject(item.hDC, textFont);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, foreground);
    RECT textRectangle = item.rcItem;
    if (glyph.empty())
    {
        DrawTextW(item.hDC, text, -1, &textRectangle,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    else
    {
        SIZE textSize{};
        GetTextExtentPoint32W(
            item.hDC, text, lstrlenW(text), &textSize);
        const int iconWidth = Scale(18, dpi);
        const int spacing = Scale(8, dpi);
        const int groupWidth = iconWidth + spacing + textSize.cx;
        RECT iconRectangle = item.rcItem;
        const int itemWidth = static_cast<int>(
            item.rcItem.right - item.rcItem.left);
        iconRectangle.left += std::max(
            0, (itemWidth - groupWidth) / 2);
        iconRectangle.right = iconRectangle.left + iconWidth;
        textRectangle.left = iconRectangle.right + spacing;
        textRectangle.right = textRectangle.left + textSize.cx;
        if (glyphFont != nullptr) SelectObject(item.hDC, glyphFont);
        DrawTextW(item.hDC, glyph.data(), static_cast<int>(glyph.size()),
            &iconRectangle,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(item.hDC, textFont);
        DrawTextW(item.hDC, text, -1, &textRectangle,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(item.hDC, oldFont);
    RestoreDC(item.hDC, saved);
}

inline void DrawButton(const DRAWITEMSTRUCT& item, ButtonRole role, bool active = false,
    std::wstring_view glyph = {}, HFONT glyphFont = nullptr) noexcept
{
    PaintBufferedButton(item, [&](const DRAWITEMSTRUCT& buffered)
        { DrawButtonContent(buffered, role, active, glyph, glyphFont); });
}

inline void DrawOutlineButton(
    const DRAWITEMSTRUCT& item,
    std::wstring_view glyph = {}, HFONT glyphFont = nullptr, bool filled = false) noexcept
{
    DrawButton(item, GetButtonRole(item.hwndItem,
        filled ? ButtonRole::Primary : ButtonRole::Secondary), false, glyph, glyphFont);
}

inline void DrawPageSurface(HDC dc, const RECT& bounds, UINT) noexcept
{
    Fill(dc, bounds, Background);
}

inline void DrawHeaderSurface(HDC dc, const RECT& bounds, UINT dpi) noexcept
{
    Fill(dc, bounds, Surface);
    RECT edge = bounds;
    edge.top = std::max(edge.top, edge.bottom - std::max(1, Scale(1, dpi)));
    Fill(dc, edge, Border);
}

inline void DrawFooterSurface(HDC dc, const RECT& bounds, UINT dpi) noexcept
{
    Fill(dc, bounds, Surface);
    RECT edge = bounds;
    edge.bottom = std::min(edge.bottom, edge.top + std::max(1, Scale(1, dpi)));
    Fill(dc, edge, Border);
}

inline void DrawListRow(const DRAWITEMSTRUCT& item, UINT dpi,
    std::wstring_view title, std::wstring_view subtitle = {},
    std::wstring_view metadata = {}, bool inactive = false) noexcept
{
    const int saved = SaveDC(item.hDC);
    if (!saved) return;
    IntersectClipRect(item.hDC, item.rcItem.left, item.rcItem.top,
        item.rcItem.right, item.rcItem.bottom);
    Fill(item.hDC, item.rcItem, Field);
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    const bool enabled = (item.itemState & ODS_DISABLED) == 0;
    RECT card = item.rcItem;
    InflateRect(&card, -Scale(3, dpi), -Scale(3, dpi));
    FillRounded(item.hDC, card, selected ? Selection : Surface, Scale(CardRadius, dpi));
    if (selected)
    {
        RECT marker = card;
        marker.right = marker.left + Scale(3, dpi);
        marker.top += Scale(8, dpi); marker.bottom -= Scale(8, dpi);
        FillRounded(item.hDC, marker, Focus, Scale(3, dpi));
    }
    const HFONT titleFont = reinterpret_cast<HFONT>(SendMessageW(item.hwndItem, WM_GETFONT, 0, 0));
    HFONT detailFont = CreateUiFont(dpi, DetailFontSize, FW_NORMAL);
    if (titleFont) SelectObject(item.hDC, titleFont);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, !enabled ? DisabledText : inactive ? MutedText : Text);
    RECT text = card;
    text.left += Scale(13, dpi); text.right -= Scale(10, dpi);
    const bool compact = text.bottom - text.top < Scale(48, dpi)
        || (subtitle.empty() && metadata.empty());
    if (!compact) { text.top += Scale(5, dpi); text.bottom = text.top + Scale(24, dpi); }
    DrawTextW(item.hDC, title.data(), static_cast<int>(title.size()), &text,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (!compact)
    {
        if (detailFont) SelectObject(item.hDC, detailFont);
        SetTextColor(item.hDC, enabled ? MutedText : DisabledText);
        text.top = card.top + Scale(30, dpi); text.bottom = card.bottom - Scale(4, dpi);
        if (!subtitle.empty() && !metadata.empty())
        {
            SIZE measured{};
            GetTextExtentPoint32W(item.hDC, metadata.data(), static_cast<int>(metadata.size()), &measured);
            RECT meta = text;
            const int width = std::min(static_cast<int>((text.right - text.left) * 45 / 100),
                static_cast<int>(measured.cx));
            meta.left = meta.right - std::max(1, width);
            text.right = meta.left - Scale(8, dpi);
            DrawTextW(item.hDC, subtitle.data(), static_cast<int>(subtitle.size()), &text,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            DrawTextW(item.hDC, metadata.data(), static_cast<int>(metadata.size()), &meta,
                DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
        else
        {
            const auto detail = subtitle.empty() ? metadata : subtitle;
            DrawTextW(item.hDC, detail.data(), static_cast<int>(detail.size()), &text,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
    }
    if (enabled && (item.itemState & ODS_FOCUS))
    {
        HPEN pen = CreatePen(PS_SOLID, std::max(1, Scale(1, dpi)), Focus);
        SelectObject(item.hDC, pen);
        SelectObject(item.hDC, GetStockObject(HOLLOW_BRUSH));
        RoundRect(item.hDC, card.left, card.top, card.right, card.bottom,
            Scale(CardRadius, dpi), Scale(CardRadius, dpi));
        RestoreDC(item.hDC, saved);
        DeleteObject(pen);
    }
    else RestoreDC(item.hDC, saved);
    if (detailFont) DeleteObject(detailFont);
}

inline void ConfigureDatePickerColors(HWND control) noexcept
{
    // Only this date picker's calendar; its date and notifications are untouched.
    SendMessageW(control, DTM_SETMCCOLOR, MCSC_BACKGROUND, Surface);
    SendMessageW(control, DTM_SETMCCOLOR, MCSC_MONTHBK, Field);
    SendMessageW(control, DTM_SETMCCOLOR, MCSC_TEXT, Text);
    SendMessageW(control, DTM_SETMCCOLOR, MCSC_TITLEBK, Selection);
    SendMessageW(control, DTM_SETMCCOLOR, MCSC_TITLETEXT, Text);
    SendMessageW(control, DTM_SETMCCOLOR, MCSC_TRAILINGTEXT, MutedText);
}

inline void DrawSectionTitle(
    HDC deviceContext,
    const RECT& rectangle,
    std::wstring_view title,
    HFONT font,
    unsigned int dpi) noexcept
{
    RECT indicator = rectangle;
    indicator.left += Scale(1, dpi);
    indicator.right = indicator.left + Scale(3, dpi);
    indicator.top += Scale(3, dpi);
    indicator.bottom -= Scale(3, dpi);
    FillRounded(deviceContext, indicator, Accent, Scale(3, dpi));

    RECT textRectangle = rectangle;
    textRectangle.left += Scale(13, dpi);
    const HGDIOBJ oldFont = SelectObject(deviceContext, font);
    SetBkMode(deviceContext, TRANSPARENT);
    SetTextColor(deviceContext, Text);
    DrawTextW(
        deviceContext,
        title.data(),
        static_cast<int>(title.size()),
        &textRectangle,
        DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(deviceContext, oldFont);
}

inline void DrawSeparator(HDC deviceContext, int left, int right, int y) noexcept
{
    HPEN pen = CreatePen(PS_SOLID, 1, Border);
    const HGDIOBJ oldPen = SelectObject(deviceContext, pen);
    MoveToEx(deviceContext, left, y, nullptr);
    LineTo(deviceContext, right, y);
    SelectObject(deviceContext, oldPen);
    DeleteObject(pen);
}

inline void DrawVerticalSeparator(
    HDC deviceContext, int x, int top, int bottom) noexcept
{
    HPEN pen = CreatePen(PS_SOLID, 1, Border);
    const HGDIOBJ oldPen = SelectObject(deviceContext, pen);
    MoveToEx(deviceContext, x, top, nullptr);
    LineTo(deviceContext, x, bottom);
    SelectObject(deviceContext, oldPen);
    DeleteObject(pen);
}
}
