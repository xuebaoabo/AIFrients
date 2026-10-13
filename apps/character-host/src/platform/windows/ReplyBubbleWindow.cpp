#include "platform/windows/ReplyBubbleWindow.h"

#include "platform/windows/CompanionUiPalette.h"
#include "platform/windows/DisplayMonitorInfo.h"

#include <d2d1helper.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <stdexcept>
#include <system_error>
#include <utility>

using Microsoft::WRL::ComPtr;

namespace
{
constexpr wchar_t WindowClassName[] = L"AIFriendsReplyBubbleWindow";
constexpr UINT_PTR HideTimerId = 1;
constexpr float MinimumTextWidthDip = 56.0f;
constexpr float MaximumTextWidthDip = 384.0f;
constexpr float MaximumTextHeightDip = 148.0f;
constexpr float FontSizeDip = 16.0f;
constexpr float HorizontalPaddingDip = 16.0f;
constexpr float VerticalPaddingDip = 14.0f;
constexpr float AvatarSizeDip = 28.0f;
constexpr float AvatarGapDip = 12.0f;
constexpr float TailWidthDip = 12.0f;
constexpr float TailHalfHeightDip = 6.0f;
constexpr float CornerRadiusDip = 18.0f;
constexpr float CharacterGapDip = 8.0f;
constexpr float IdentityHeightDip = 24.0f;
constexpr float MinimumWindowWidthDip = 108.0f;
constexpr unsigned int MinimumDurationMs = 4'000;
constexpr unsigned int MaximumDurationMs = 12'000;

[[noreturn]] void ThrowLastError(const char* stage)
{
    throw std::system_error(
        static_cast<int>(GetLastError()),
        std::system_category(),
        stage);
}

void CheckHResult(HRESULT result, const char* stage)
{
    if (FAILED(result))
    {
        throw std::system_error(
            static_cast<int>(result),
            std::system_category(),
            stage);
    }
}

int DipToPx(float dip, unsigned int dpi) noexcept
{
    return std::max(1, static_cast<int>(std::ceil(dip * static_cast<float>(dpi) / 96.0f)));
}

D2D1_COLOR_F ToD2DColor(COLORREF color, float alpha = 1.0f) noexcept
{
    return D2D1::ColorF(
        static_cast<float>(GetRValue(color)) / 255.0f,
        static_cast<float>(GetGValue(color)) / 255.0f,
        static_cast<float>(GetBValue(color)) / 255.0f,
        alpha);
}

RECT ClampRectangleToWorkArea(RECT rectangle, const RECT& workArea) noexcept
{
    const int width = rectangle.right - rectangle.left;
    const int height = rectangle.bottom - rectangle.top;
    rectangle.left = std::clamp(rectangle.left, workArea.left, std::max(workArea.left, workArea.right - width));
    rectangle.top = std::clamp(rectangle.top, workArea.top, std::max(workArea.top, workArea.bottom - height));
    rectangle.right = rectangle.left + width;
    rectangle.bottom = rectangle.top + height;
    return rectangle;
}
}

ReplyBubbleWindow::~ReplyBubbleWindow()
{
    Destroy();
}

void ReplyBubbleWindow::Create(HINSTANCE instance)
{
    if (windowHandle_ != nullptr)
    {
        throw std::logic_error("ReplyBubbleWindow already owns an HWND.");
    }

    instance_ = instance;
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.lpfnWndProc = &ReplyBubbleWindow::WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hbrBackground = nullptr;
    windowClass.lpszClassName = WindowClassName;
    if (RegisterClassExW(&windowClass) == 0)
    {
        ThrowLastError("RegisterClassExW for ReplyBubbleWindow failed");
    }
    windowClassRegistered_ = true;

    windowHandle_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        WindowClassName,
        L"",
        WS_POPUP,
        0,
        0,
        1,
        1,
        nullptr,
        nullptr,
        instance_,
        this);
    if (windowHandle_ == nullptr)
    {
        const DWORD error = GetLastError();
        Destroy();
        throw std::system_error(
            static_cast<int>(error),
            std::system_category(),
            "CreateWindowExW for ReplyBubbleWindow failed");
    }

    CheckHResult(
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()),
        "Direct2D factory creation for ReplyBubbleWindow");
    CheckHResult(
        DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(writeFactory_.GetAddressOf())),
        "DirectWrite factory creation for ReplyBubbleWindow");
    CheckHResult(
        writeFactory_->CreateTextFormat(
            L"Microsoft YaHei UI",
            nullptr,
            DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            FontSizeDip,
            L"zh-CN",
            textFormat_.GetAddressOf()),
        "DirectWrite text format creation for ReplyBubbleWindow");
    textFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    textFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    textFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    CheckHResult(writeFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        11.0f, L"zh-CN", labelFormat_.GetAddressOf()), "ReplyBubble identity text format");
    labelFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    CheckHResult(
        writeFactory_->CreateEllipsisTrimmingSign(textFormat_.Get(), ellipsisSign_.GetAddressOf()),
        "DirectWrite ellipsis creation for ReplyBubbleWindow");
}

void ReplyBubbleWindow::SetAvatarAsset(const std::filesystem::path& path) noexcept
{
    avatarPixels_.clear();
    avatarWidth_ = avatarHeight_ = 0;
    avatarBitmap_.Reset();
    try
    {
        ComPtr<IWICImagingFactory> factory;
        CheckHResult(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(factory.GetAddressOf())), "Reply bubble avatar WIC factory");
        ComPtr<IWICBitmapDecoder> decoder;
        CheckHResult(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
            WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()), "Reply bubble avatar decoder");
        ComPtr<IWICBitmapFrameDecode> frame;
        CheckHResult(decoder->GetFrame(0, frame.GetAddressOf()), "Reply bubble avatar frame");
        UINT width = 0, height = 0;
        CheckHResult(frame->GetSize(&width, &height), "Reply bubble avatar dimensions");
        if (width == 0 || height == 0 || width > 8192 || height > 8192)
            throw std::runtime_error("Reply bubble avatar dimensions are invalid.");
        const double scale = 96.0 / std::max(width, height);
        const UINT targetWidth = std::max(1u, static_cast<UINT>(width * scale));
        const UINT targetHeight = std::max(1u, static_cast<UINT>(height * scale));
        ComPtr<IWICBitmapScaler> scaler;
        CheckHResult(factory->CreateBitmapScaler(scaler.GetAddressOf()), "Reply bubble avatar scaler");
        CheckHResult(scaler->Initialize(frame.Get(), targetWidth, targetHeight,
            WICBitmapInterpolationModeFant), "Reply bubble avatar scaling");
        ComPtr<IWICFormatConverter> converter;
        CheckHResult(factory->CreateFormatConverter(converter.GetAddressOf()), "Reply bubble avatar converter");
        CheckHResult(converter->Initialize(scaler.Get(), GUID_WICPixelFormat32bppPBGRA,
            WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom),
            "Reply bubble avatar pixel format");
        std::vector<std::uint8_t> pixels(targetWidth * targetHeight * 4);
        CheckHResult(converter->CopyPixels(nullptr, targetWidth * 4,
            static_cast<UINT>(pixels.size()), pixels.data()), "Reply bubble avatar pixels");
        avatarPixels_ = std::move(pixels);
        avatarWidth_ = targetWidth;
        avatarHeight_ = targetHeight;
    }
    catch (...)
    {
        // Optional decoration. Keep normal text and do not retry decoding in Paint.
        OutputDebugStringW(L"ReplyBubbleWindow avatar is unavailable; text-only layout retained.\n");
    }
    if (windowHandle_ != nullptr && !text_.empty())
    {
        try
        {
            MeasureContent();
            PlaceWindow();
            ApplyWindowRegion();
            InvalidateRect(windowHandle_, nullptr, FALSE);
        }
        catch (...) { Hide(); }
    }
}

void ReplyBubbleWindow::Destroy() noexcept
{
    clickCallback_ = {};
    Hide();
    DiscardDeviceResources();
    avatarPixels_.clear();
    avatarWidth_ = avatarHeight_ = 0;
    ellipsisSign_.Reset();
    textLayout_.Reset();
    textFormat_.Reset();
    labelFormat_.Reset();
    writeFactory_.Reset();
    d2dFactory_.Reset();

    if (windowHandle_ != nullptr && IsWindow(windowHandle_))
    {
        DestroyWindow(windowHandle_);
    }
    windowHandle_ = nullptr;
    characterWindow_ = nullptr;
    if (windowClassRegistered_ && instance_ != nullptr)
    {
        UnregisterClassW(WindowClassName, instance_);
    }
    windowClassRegistered_ = false;
    instance_ = nullptr;
}

void ReplyBubbleWindow::Show(
    std::wstring_view text,
    HWND characterWindow,
    RECT characterClientRectangle,
    bool autoHide) noexcept
{
    if (windowHandle_ == nullptr
        || characterWindow == nullptr
        || text.empty()
        || characterClientRectangle.right <= characterClientRectangle.left
        || characterClientRectangle.bottom <= characterClientRectangle.top)
    {
        Hide();
        return;
    }

    try
    {
        KillTimer(windowHandle_, HideTimerId);
        hideDeadlineTick_ = 0;
        text_.assign(text);
        characterWindow_ = characterWindow;
        characterClientRectangle_ = characterClientRectangle;
        MeasureContent();
        PlaceWindow();
        ApplyWindowRegion();
        InvalidateRect(windowHandle_, nullptr, FALSE);
        ShowWindow(windowHandle_, SW_SHOWNOACTIVATE);
        if (autoHide)
        {
            HideAfter(CalculateDisplayDurationMs());
        }
    }
    catch (...)
    {
        Hide();
        OutputDebugStringW(L"ReplyBubbleWindow could not show the completed reply.\n");
    }
}

void ReplyBubbleWindow::HideAfter(unsigned int delayMs) noexcept
{
    if (!IsVisible())
    {
        return;
    }
    KillTimer(windowHandle_, HideTimerId);
    hideDeadlineTick_ = delayMs == 0 ? 0 : GetTickCount64() + delayMs;
    if (delayMs != 0)
    {
        SetTimer(windowHandle_, HideTimerId, delayMs, nullptr);
    }
}

void ReplyBubbleWindow::Reposition(
    HWND characterWindow,
    RECT characterClientRectangle) noexcept
{
    if (!IsVisible())
    {
        return;
    }

    characterWindow_ = characterWindow;
    characterClientRectangle_ = characterClientRectangle;
    try
    {
        const unsigned int characterDpi = GetDpiForWindow(characterWindow_);
        if (characterDpi != layoutDpi_)
        {
            MeasureContent();
        }
        PlaceWindow();
        ApplyWindowRegion();
        InvalidateRect(windowHandle_, nullptr, FALSE);
    }
    catch (...)
    {
        Hide();
    }
}

void ReplyBubbleWindow::Hide() noexcept
{
    hideDeadlineTick_ = 0;
    if (windowHandle_ != nullptr)
    {
        KillTimer(windowHandle_, HideTimerId);
        ShowWindow(windowHandle_, SW_HIDE);
    }
    text_.clear();
    textLayout_.Reset();
    characterWindow_ = nullptr;
}

bool ReplyBubbleWindow::IsVisible() const noexcept
{
    return windowHandle_ != nullptr && IsWindowVisible(windowHandle_);
}

void ReplyBubbleWindow::SetClickCallback(ClickCallback callback) noexcept
{
    clickCallback_ = std::move(callback);
}

LRESULT CALLBACK ReplyBubbleWindow::WindowProcedure(
    HWND windowHandle,
    UINT message,
    WPARAM wParam,
    LPARAM lParam)
{
    ReplyBubbleWindow* window = reinterpret_cast<ReplyBubbleWindow*>(
        GetWindowLongPtrW(windowHandle, GWLP_USERDATA));
    if (message == WM_NCCREATE)
    {
        const auto* createStructure = reinterpret_cast<CREATESTRUCTW*>(lParam);
        window = static_cast<ReplyBubbleWindow*>(createStructure->lpCreateParams);
        window->windowHandle_ = windowHandle;
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(window));
    }
    if (window == nullptr)
    {
        return DefWindowProcW(windowHandle, message, wParam, lParam);
    }

    const LRESULT result = window->HandleMessage(message, wParam, lParam);
    if (message == WM_NCDESTROY)
    {
        SetWindowLongPtrW(windowHandle, GWLP_USERDATA, 0);
        window->windowHandle_ = nullptr;
    }
    return result;
}

LRESULT ReplyBubbleWindow::HandleMessage(UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message)
    {
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_LBUTTONUP:
        if (clickCallback_)
        {
            Hide();
            clickCallback_();
            return 0;
        }
        break;
    case WM_TIMER:
        if (wParam == HideTimerId)
        {
            // KillTimer cannot retract an already queued WM_TIMER. A previous
            // reply's timer must not hide a new sentence that is still spoken.
            if (hideDeadlineTick_ != 0 && GetTickCount64() >= hideDeadlineTick_)
            {
                Hide();
            }
            return 0;
        }
        break;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        Paint();
        return 0;
    case WM_DPICHANGED:
        if (!text_.empty())
        {
            try
            {
                MeasureContent();
                PlaceWindow();
                ApplyWindowRegion();
            }
            catch (...)
            {
                Hide();
            }
        }
        return 0;
    case WM_DISPLAYCHANGE:
        if (IsVisible())
        {
            Reposition(characterWindow_, characterClientRectangle_);
        }
        return 0;
    }
    return DefWindowProcW(windowHandle_, message, wParam, lParam);
}

void ReplyBubbleWindow::CreateGraphicsResources()
{
    if (renderTarget_ != nullptr)
    {
        return;
    }

    RECT clientRectangle{};
    GetClientRect(windowHandle_, &clientRectangle);
    const D2D1_SIZE_U size = D2D1::SizeU(
        static_cast<UINT32>(std::max(1L, clientRectangle.right)),
        static_cast<UINT32>(std::max(1L, clientRectangle.bottom)));
    CheckHResult(
        d2dFactory_->CreateHwndRenderTarget(
            D2D1::RenderTargetProperties(),
            D2D1::HwndRenderTargetProperties(windowHandle_, size),
            renderTarget_.GetAddressOf()),
        "Direct2D HWND render target creation for ReplyBubbleWindow");
    const float dpi = static_cast<float>(layoutDpi_);
    renderTarget_->SetDpi(dpi, dpi);
    CheckHResult(
        renderTarget_->CreateSolidColorBrush(
            ToD2DColor(CompanionUiPalette::Surface, 0.98f),
            backgroundBrush_.GetAddressOf()),
        "ReplyBubbleWindow background brush creation");
    CheckHResult(
        renderTarget_->CreateSolidColorBrush(
            ToD2DColor(CompanionUiPalette::Border),
            borderBrush_.GetAddressOf()),
        "ReplyBubbleWindow border brush creation");
    CheckHResult(
        renderTarget_->CreateSolidColorBrush(
            ToD2DColor(CompanionUiPalette::Text),
            textBrush_.GetAddressOf()),
        "ReplyBubbleWindow text brush creation");
    if (!avatarPixels_.empty())
    {
        const auto properties = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
        // CPU pixels survive target recreation; an optional bitmap failure never hides text.
        static_cast<void>(renderTarget_->CreateBitmap(D2D1::SizeU(avatarWidth_, avatarHeight_),
            avatarPixels_.data(), avatarWidth_ * 4, properties, avatarBitmap_.GetAddressOf()));
    }
}

void ReplyBubbleWindow::DiscardDeviceResources() noexcept
{
    avatarBitmap_.Reset();
    textBrush_.Reset();
    borderBrush_.Reset();
    backgroundBrush_.Reset();
    renderTarget_.Reset();
}

void ReplyBubbleWindow::MeasureContent()
{
    layoutDpi_ = characterWindow_ != nullptr
        ? GetDpiForWindow(characterWindow_)
        : USER_DEFAULT_SCREEN_DPI;
    textLayout_.Reset();
    CheckHResult(
        writeFactory_->CreateTextLayout(
            text_.c_str(),
            static_cast<UINT32>(text_.size()),
            textFormat_.Get(),
            MaximumTextWidthDip,
            MaximumTextHeightDip,
            textLayout_.GetAddressOf()),
        "DirectWrite text layout creation for ReplyBubbleWindow");

    DWRITE_TRIMMING trimming{};
    trimming.granularity = DWRITE_TRIMMING_GRANULARITY_CHARACTER;
    CheckHResult(
        textLayout_->SetTrimming(&trimming, ellipsisSign_.Get()),
        "DirectWrite trimming setup for ReplyBubbleWindow");

    DWRITE_TEXT_METRICS metrics{};
    CheckHResult(
        textLayout_->GetMetrics(&metrics),
        "DirectWrite text metrics for ReplyBubbleWindow");
    const float textWidth = std::clamp(
        std::ceil(metrics.widthIncludingTrailingWhitespace),
        MinimumTextWidthDip,
        MaximumTextWidthDip);
    const float textHeight = std::min(std::ceil(metrics.height), MaximumTextHeightDip);
    CheckHResult(
        textLayout_->SetMaxWidth(textWidth),
        "DirectWrite final text width for ReplyBubbleWindow");

    const float avatarColumn = avatarPixels_.empty() ? 0.0f : AvatarSizeDip + AvatarGapDip;
    const float widthDip = std::max(
        MinimumWindowWidthDip,
        textWidth + avatarColumn + (HorizontalPaddingDip * 2.0f) + TailWidthDip);
    const float heightDip = std::max(textHeight, avatarPixels_.empty() ? 0.0f : AvatarSizeDip)
        + (VerticalPaddingDip * 2.0f) + IdentityHeightDip;
    windowSizePx_ = SIZE{
        DipToPx(widthDip, layoutDpi_),
        DipToPx(heightDip, layoutDpi_)};
    DiscardDeviceResources();
}

void ReplyBubbleWindow::PlaceWindow()
{
    const RECT character = GetCharacterScreenRectangle();
    if (character.right <= character.left || character.bottom <= character.top)
    {
        throw std::logic_error("ReplyBubbleWindow requires a valid character rectangle.");
    }
    const HMONITOR monitorHandle = MonitorFromRect(&character, MONITOR_DEFAULTTONEAREST);
    RECT workArea{};
    const std::vector<DisplayMonitorInfo> monitors = EnumerateDisplayMonitorInfo();
    for (const DisplayMonitorInfo& monitor : monitors)
    {
        if (monitor.handle == monitorHandle)
        {
            workArea = monitor.workRectangle;
            break;
        }
    }
    if (workArea.right <= workArea.left || workArea.bottom <= workArea.top)
    {
        MONITORINFO monitorInfo{};
        monitorInfo.cbSize = sizeof(monitorInfo);
        if (!GetMonitorInfoW(monitorHandle, &monitorInfo))
        {
            ThrowLastError("GetMonitorInfoW for ReplyBubbleWindow failed");
        }
        workArea = monitorInfo.rcWork;
    }

    const int gap = static_cast<int>(std::lround(
        CharacterGapDip * static_cast<float>(layoutDpi_) / 96.0f));
    const bool fitsOnRight = character.right + gap + windowSizePx_.cx <= workArea.right;
    tailSide_ = fitsOnRight ? TailSide::Left : TailSide::Right;
    const int left = fitsOnRight
        ? character.right + gap
        : character.left - gap - windowSizePx_.cx;
    const int preferredTop = character.top - (windowSizePx_.cy / 5);
    RECT bubble{
        left,
        preferredTop,
        left + windowSizePx_.cx,
        preferredTop + windowSizePx_.cy};
    bubble = ClampRectangleToWorkArea(bubble, workArea);

    SetWindowPos(
        windowHandle_,
        HWND_TOPMOST,
        bubble.left,
        bubble.top,
        windowSizePx_.cx,
        windowSizePx_.cy,
        SWP_NOACTIVATE);
}

void ReplyBubbleWindow::ApplyWindowRegion() noexcept
{
    const int tailWidth = DipToPx(TailWidthDip, layoutDpi_);
    const int radius = DipToPx(CornerRadiusDip, layoutDpi_);
    const int tailHalfHeight = DipToPx(TailHalfHeightDip, layoutDpi_);
    const int windowHeight = static_cast<int>(windowSizePx_.cy);
    const int tailClearance = radius + tailHalfHeight;
    const int tailCenter = windowHeight <= tailClearance * 2
        ? windowHeight / 2
        : std::clamp(
            (windowHeight * 2) / 3,
            tailClearance,
            windowHeight - tailClearance);
    const int bodyLeft = tailSide_ == TailSide::Left ? tailWidth : 0;
    const int bodyRight = tailSide_ == TailSide::Right
        ? windowSizePx_.cx - tailWidth
        : windowSizePx_.cx;
    HRGN bodyRegion = CreateRoundRectRgn(
        bodyLeft,
        0,
        bodyRight + 1,
        windowSizePx_.cy + 1,
        radius * 2,
        radius * 2);
    POINT tailPoints[3]{};
    if (tailSide_ == TailSide::Left)
    {
        tailPoints[0] = POINT{bodyLeft, tailCenter - tailHalfHeight};
        tailPoints[1] = POINT{0, tailCenter};
        tailPoints[2] = POINT{bodyLeft, tailCenter + tailHalfHeight};
    }
    else
    {
        tailPoints[0] = POINT{bodyRight, tailCenter - tailHalfHeight};
        tailPoints[1] = POINT{windowSizePx_.cx, tailCenter};
        tailPoints[2] = POINT{bodyRight, tailCenter + tailHalfHeight};
    }
    HRGN tailRegion = CreatePolygonRgn(tailPoints, 3, WINDING);
    if (bodyRegion != nullptr && tailRegion != nullptr)
    {
        CombineRgn(bodyRegion, bodyRegion, tailRegion, RGN_OR);
        if (SetWindowRgn(windowHandle_, bodyRegion, TRUE) != 0)
        {
            bodyRegion = nullptr;
        }
    }
    if (bodyRegion != nullptr)
    {
        DeleteObject(bodyRegion);
    }
    if (tailRegion != nullptr)
    {
        DeleteObject(tailRegion);
    }
}

void ReplyBubbleWindow::Paint() noexcept
{
    PAINTSTRUCT paint{};
    BeginPaint(windowHandle_, &paint);
    try
    {
        CreateGraphicsResources();
        const float dpiScale = static_cast<float>(layoutDpi_) / 96.0f;
        const float widthDip = static_cast<float>(windowSizePx_.cx) / dpiScale;
        const float heightDip = static_cast<float>(windowSizePx_.cy) / dpiScale;
        const float bodyLeft = tailSide_ == TailSide::Left ? TailWidthDip : 0.0f;
        const float bodyRight = tailSide_ == TailSide::Right
            ? widthDip - TailWidthDip
            : widthDip;
        constexpr float tailClearance = CornerRadiusDip + TailHalfHeightDip;
        const float tailCenter = heightDip <= tailClearance * 2.0f
            ? heightDip / 2.0f
            : std::clamp(
                heightDip * (2.0f / 3.0f),
                tailClearance,
                heightDip - tailClearance);

        renderTarget_->BeginDraw();
        renderTarget_->Clear(ToD2DColor(CompanionUiPalette::Background, 0.0f));
        const D2D1_ROUNDED_RECT body{
            D2D1::RectF(bodyLeft, 0.5f, bodyRight - 0.5f, heightDip - 0.5f),
            CornerRadiusDip,
            CornerRadiusDip};
        renderTarget_->FillRoundedRectangle(body, backgroundBrush_.Get());
        renderTarget_->DrawRoundedRectangle(body, borderBrush_.Get(), 1.0f);

        ComPtr<ID2D1PathGeometry> tailGeometry;
        CheckHResult(
            d2dFactory_->CreatePathGeometry(tailGeometry.GetAddressOf()),
            "ReplyBubbleWindow tail geometry creation");
        ComPtr<ID2D1GeometrySink> sink;
        CheckHResult(
            tailGeometry->Open(sink.GetAddressOf()),
            "ReplyBubbleWindow tail geometry sink");
        if (tailSide_ == TailSide::Left)
        {
            sink->BeginFigure(D2D1::Point2F(bodyLeft, tailCenter - TailHalfHeightDip), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(0.5f, tailCenter));
            sink->AddLine(D2D1::Point2F(bodyLeft, tailCenter + TailHalfHeightDip));
        }
        else
        {
            sink->BeginFigure(D2D1::Point2F(bodyRight, tailCenter - TailHalfHeightDip), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(widthDip - 0.5f, tailCenter));
            sink->AddLine(D2D1::Point2F(bodyRight, tailCenter + TailHalfHeightDip));
        }
        sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        CheckHResult(sink->Close(), "ReplyBubbleWindow tail geometry close");
        renderTarget_->FillGeometry(tailGeometry.Get(), backgroundBrush_.Get());
        if (tailSide_ == TailSide::Left)
        {
            const D2D1_POINT_2F tip = D2D1::Point2F(0.5f, tailCenter);
            renderTarget_->DrawLine(
                D2D1::Point2F(bodyLeft, tailCenter - TailHalfHeightDip),
                tip,
                borderBrush_.Get(),
                1.0f);
            renderTarget_->DrawLine(
                tip,
                D2D1::Point2F(bodyLeft, tailCenter + TailHalfHeightDip),
                borderBrush_.Get(),
                1.0f);
        }
        else
        {
            const D2D1_POINT_2F tip = D2D1::Point2F(widthDip - 0.5f, tailCenter);
            renderTarget_->DrawLine(
                D2D1::Point2F(bodyRight, tailCenter - TailHalfHeightDip),
                tip,
                borderBrush_.Get(),
                1.0f);
            renderTarget_->DrawLine(
                tip,
                D2D1::Point2F(bodyRight, tailCenter + TailHalfHeightDip),
                borderBrush_.Get(),
                1.0f);
        }

        textBrush_->SetColor(ToD2DColor(CompanionUiPalette::MutedText));
        const wchar_t* identity = bodyRight - bodyLeft >= 210.0f ? L"小棉  ·  点击继续聊" : L"小棉";
        renderTarget_->DrawText(identity, static_cast<UINT32>(std::wcslen(identity)), labelFormat_.Get(),
            D2D1::RectF(bodyLeft + HorizontalPaddingDip, VerticalPaddingDip - 2.0f,
                bodyRight - HorizontalPaddingDip, VerticalPaddingDip + IdentityHeightDip - 4.0f),
            textBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        textBrush_->SetColor(ToD2DColor(CompanionUiPalette::Text));
        if (avatarBitmap_)
        {
            const float avatarScale = AvatarSizeDip / static_cast<float>(std::max(avatarWidth_, avatarHeight_));
            const float avatarWidth = static_cast<float>(avatarWidth_) * avatarScale;
            const float avatarHeight = static_cast<float>(avatarHeight_) * avatarScale;
            const float left = bodyLeft + HorizontalPaddingDip + (AvatarSizeDip - avatarWidth) * 0.5f;
            const float top = VerticalPaddingDip + IdentityHeightDip + (AvatarSizeDip - avatarHeight) * 0.5f;
            renderTarget_->DrawBitmap(avatarBitmap_.Get(),
                D2D1::RectF(left, top, left + avatarWidth, top + avatarHeight),
                1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
        const float avatarColumn = avatarPixels_.empty() ? 0.0f : AvatarSizeDip + AvatarGapDip;
        const D2D1_POINT_2F textOrigin = D2D1::Point2F(
            bodyLeft + HorizontalPaddingDip + avatarColumn,
            VerticalPaddingDip + IdentityHeightDip);
        renderTarget_->DrawTextLayout(
            textOrigin,
            textLayout_.Get(),
            textBrush_.Get(),
            D2D1_DRAW_TEXT_OPTIONS_CLIP);
        const HRESULT endResult = renderTarget_->EndDraw();
        if (endResult == D2DERR_RECREATE_TARGET)
        {
            DiscardDeviceResources();
        }
        else
        {
            CheckHResult(endResult, "ReplyBubbleWindow drawing");
        }
    }
    catch (...)
    {
        DiscardDeviceResources();
        OutputDebugStringW(L"ReplyBubbleWindow paint failed.\n");
    }
    EndPaint(windowHandle_, &paint);
}

unsigned int ReplyBubbleWindow::CalculateDisplayDurationMs() const noexcept
{
    std::size_t displayCharacters = 0;
    for (std::size_t index = 0; index < text_.size(); ++index)
    {
        const wchar_t character = text_[index];
        if (character >= 0xD800 && character <= 0xDBFF
            && index + 1 < text_.size()
            && text_[index + 1] >= 0xDC00 && text_[index + 1] <= 0xDFFF)
        {
            ++index;
        }
        ++displayCharacters;
    }
    const std::size_t duration = 4'000 + (displayCharacters * 70);
    return static_cast<unsigned int>(std::clamp<std::size_t>(
        duration,
        MinimumDurationMs,
        MaximumDurationMs));
}

RECT ReplyBubbleWindow::GetCharacterScreenRectangle() const noexcept
{
    POINT topLeft{characterClientRectangle_.left, characterClientRectangle_.top};
    POINT bottomRight{characterClientRectangle_.right, characterClientRectangle_.bottom};
    if (characterWindow_ == nullptr
        || !ClientToScreen(characterWindow_, &topLeft)
        || !ClientToScreen(characterWindow_, &bottomRight))
    {
        return RECT{};
    }
    return RECT{topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};
}
