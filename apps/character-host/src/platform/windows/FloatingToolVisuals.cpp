#include "platform/windows/FloatingToolVisuals.h"
#include "platform/windows/FloatingPaperArt.h"
#include "platform/windows/ApplicationPaths.h"

#include <CommCtrl.h>
#include <Windowsx.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace V = FloatingToolVisuals;

namespace
{
constexpr auto Ink = 0x244C46;
constexpr auto Outline = 0xDEDCD2;
constexpr UINT ShadowPadding = 18;

void Check(HRESULT hr)
{
    if (FAILED(hr)) throw std::runtime_error("Floating tool drawing unavailable");
}
D2D1_COLOR_F Color(UINT rgb, float opacity = 1.0f) noexcept
{
    return D2D1::ColorF(rgb, opacity);
}
D2D1_RECT_F Inset(D2D1_RECT_F r, float x, float y) noexcept
{
    return {r.left + x, r.top + y, r.right - x, r.bottom - y};
}

struct Graphics final
{
    ComPtr<ID2D1Factory> factory;
    ComPtr<IDWriteFactory> write;
    ComPtr<ID2D1DCRenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> brush;
    ComPtr<IWICBitmapSource> notebookSource;
    ComPtr<ID2D1Bitmap> notebook;
    ComPtr<IWICBitmapSource> focusAvatarSource;
    ComPtr<ID2D1Bitmap> focusAvatar;
    ComPtr<IWICBitmapSource> reminderAvatarSource;
    ComPtr<ID2D1Bitmap> reminderAvatar;
    ComPtr<ID2D1StrokeStyle> roundedStroke;
    struct Format
    {
        float size;
        bool bold, handwritten;
        ComPtr<IDWriteTextFormat> value;
        ComPtr<IDWriteInlineObject> ellipsis;
    };
    std::vector<Format> formats;
    const wchar_t* noteFont = L"Microsoft YaHei UI";

    Graphics()
    {
        Check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
        Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(write.GetAddressOf())));
        auto stroke = D2D1::StrokeStyleProperties();
        stroke.startCap = stroke.endCap = stroke.dashCap = D2D1_CAP_STYLE_ROUND;
        stroke.lineJoin = D2D1_LINE_JOIN_ROUND;
        Check(factory->CreateStrokeStyle(stroke, nullptr, 0, roundedStroke.GetAddressOf()));
        ComPtr<IDWriteFontCollection> fonts;
        if (SUCCEEDED(write->GetSystemFontCollection(fonts.GetAddressOf())))
        {
            UINT32 index = 0; BOOL found = FALSE;
            if (SUCCEEDED(fonts->FindFamilyName(L"KaiTi", &index, &found)) && found) noteFont = L"KaiTi";
        }
    }
    Format& Font(float size, bool bold, bool handwritten)
    {
        for (auto& format : formats)
            if (format.size == size && format.bold == bold && format.handwritten == handwritten)
                return format;
        Format format{size, bold, handwritten, {}, {}};
        Check(write->CreateTextFormat(handwritten ? noteFont : L"Microsoft YaHei UI", nullptr,
            bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
            DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN",
            format.value.GetAddressOf()));
        formats.push_back(std::move(format));
        return formats.back();
    }
    void EnsureTarget()
    {
        if (target && brush) return;
        notebook.Reset(); focusAvatar.Reset(); reminderAvatar.Reset(); brush.Reset(); target.Reset();
        const auto properties = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
        Check(factory->CreateDCRenderTarget(&properties, target.GetAddressOf()));
        Check(target->CreateSolidColorBrush(Color(Ink), brush.ReleaseAndGetAddressOf()));
    }
    ID2D1Bitmap* Notebook()
    {
        EnsureTarget();
        if (!notebookSource) notebookSource = FloatingPaperArt::Load();
        if (!notebook) Check(target->CreateBitmapFromWicBitmap(notebookSource.Get(), nullptr,
            notebook.GetAddressOf()));
        return notebook.Get();
    }
    ID2D1Bitmap* Avatar(const wchar_t* asset, ComPtr<IWICBitmapSource>& source, ComPtr<ID2D1Bitmap>& bitmap)
    {
        EnsureTarget();
        if (!source)
        {
            const auto path = GetApplicationExecutablePath().parent_path() / asset;
            ComPtr<IWICImagingFactory> imaging;
            Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(imaging.GetAddressOf())));
            ComPtr<IWICBitmapDecoder> decoder;
            Check(imaging->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()));
            ComPtr<IWICBitmapFrameDecode> frame;
            Check(decoder->GetFrame(0, frame.GetAddressOf()));
            ComPtr<IWICFormatConverter> converter;
            Check(imaging->CreateFormatConverter(converter.GetAddressOf()));
            Check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
            ComPtr<IWICBitmap> cached;
            Check(imaging->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, cached.GetAddressOf()));
            Check(cached.As(&source));
        }
        if (!bitmap) Check(target->CreateBitmapFromWicBitmap(source.Get(), nullptr, bitmap.GetAddressOf()));
        return bitmap.Get();
    }
    ID2D1Bitmap* FocusAvatar()
    {
        return Avatar(L"assets/ui/character_pack_v03/avatar.png", focusAvatarSource, focusAvatar);
    }
    ID2D1Bitmap* ReminderAvatar()
    {
        return Avatar(L"assets/ui/floating/reminder-avatar-v1.png", reminderAvatarSource, reminderAvatar);
    }
};

std::unique_ptr<Graphics>& GraphicsState() noexcept
{
    static thread_local std::unique_ptr<Graphics> graphics;
    return graphics;
}

class Canvas final
{
public:
    Graphics& g;
    float width, height;
    Canvas(HDC dc, const RECT& r, UINT dpi) : g(Resources()),
        width((r.right - r.left) * 96.0f / dpi), height((r.bottom - r.top) * 96.0f / dpi)
    {
        g.EnsureTarget();
        Check(g.target->BindDC(dc, &r));
        g.target->SetDpi(static_cast<float>(dpi), static_cast<float>(dpi));
        g.target->SetTransform(D2D1::Matrix3x2F::Identity());
        g.target->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        g.target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        g.target->BeginDraw();
    }
    ~Canvas()
    {
        if (FAILED(g.target->EndDraw()))
        {
            g.notebook.Reset(); g.focusAvatar.Reset(); g.reminderAvatar.Reset(); g.brush.Reset(); g.target.Reset();
        }
    }
    static Graphics& Resources()
    {
        auto& graphics = GraphicsState();
        if (!graphics) graphics = std::make_unique<Graphics>();
        return *graphics;
    }
    ID2D1SolidColorBrush* Brush(UINT color, float alpha = 1.0f)
    {
        g.brush->SetColor(Color(color, alpha));
        return g.brush.Get();
    }
    void Round(D2D1_RECT_F r, float radius, UINT fill, UINT border = 0, float alpha = 1.0f)
    {
        g.target->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), Brush(fill, alpha));
        if (border) g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), Brush(border), 0.8f);
    }
    ComPtr<ID2D1LinearGradientBrush> Gradient(D2D1_POINT_2F from, D2D1_POINT_2F to,
        UINT top, UINT middle, UINT bottom)
    {
        const D2D1_GRADIENT_STOP stops[]{{0, Color(top)}, {0.47f, Color(middle)}, {1, Color(bottom)}};
        ComPtr<ID2D1GradientStopCollection> collection;
        Check(g.target->CreateGradientStopCollection(stops, 3, collection.GetAddressOf()));
        ComPtr<ID2D1LinearGradientBrush> brush;
        Check(g.target->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(from, to),
            collection.Get(), brush.GetAddressOf()));
        return brush;
    }
    void GradientRound(D2D1_RECT_F r, float radius, UINT top, UINT middle, UINT bottom)
    {
        const auto brush = Gradient({r.left, r.top}, {r.right, r.bottom}, top, middle, bottom);
        g.target->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush.Get());
    }
    void Line(D2D1_POINT_2F a, D2D1_POINT_2F b, UINT color, float stroke = 1.5f, float alpha = 1)
    {
        g.target->DrawLine(a, b, Brush(color, alpha), stroke, g.roundedStroke.Get());
    }
    template<class Fn> ComPtr<ID2D1PathGeometry> Path(Fn draw)
    {
        ComPtr<ID2D1PathGeometry> path;
        Check(g.factory->CreatePathGeometry(path.GetAddressOf()));
        ComPtr<ID2D1GeometrySink> sink;
        Check(path->Open(sink.GetAddressOf()));
        draw(*sink.Get());
        Check(sink->Close());
        return path;
    }
    void Text(std::wstring_view text, D2D1_RECT_F r, float size, UINT color,
        bool bold = false, bool centered = false, bool wrap = false, bool handwritten = false, bool strike = false)
    {
        if (text.empty() || r.right <= r.left || r.bottom <= r.top) return;
        ComPtr<IDWriteTextLayout> layout;
        auto& font = g.Font(size, bold, handwritten);
        Check(g.write->CreateTextLayout(text.data(), static_cast<UINT32>(text.size()), font.value.Get(),
            r.right - r.left, r.bottom - r.top, layout.GetAddressOf()));
        layout->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
        layout->SetTextAlignment(centered ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_LEADING);
        layout->SetParagraphAlignment(wrap ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (!font.ellipsis) Check(g.write->CreateEllipsisTrimmingSign(font.value.Get(), font.ellipsis.GetAddressOf()));
        const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        layout->SetTrimming(&trim, font.ellipsis.Get());
        if (strike) layout->SetStrikethrough(TRUE, {0, static_cast<UINT32>(text.size())});
        g.target->DrawTextLayout({r.left, r.top}, layout.Get(), Brush(color), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
};

template<class Fn> void Render(HDC dc, const RECT& r, UINT dpi, Fn draw) noexcept
{
    if (r.right <= r.left || r.bottom <= r.top || !dpi) return;
    try { Canvas canvas(dc, r, dpi); draw(canvas); }
    catch (...)
    {
        // Keep a local graphics failure out of business/lifecycle callbacks.
        const HBRUSH brush = CreateSolidBrush(V::PaperColor);
        FillRect(dc, &r, brush);
        DeleteObject(brush);
        SetTextColor(dc, V::InkColor);
        SetBkMode(dc, TRANSPARENT);
        RECT text = r;
        DrawTextW(dc, L"绘制暂不可用", -1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
}

void Paper(Canvas& c, const V::MemoLayout& layout, D2D1_POINT_2F origin = {})
{
    auto* bitmap = c.g.Notebook();
    c.g.target->SetTransform(D2D1::Matrix3x2F::Translation(-origin.x, -origin.y));
    c.g.target->DrawBitmap(bitmap, {0, 0, layout.width, layout.height}, 1,
        D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
}

void FocusSurface(Canvas& c, const V::FocusLayout& l, D2D1_POINT_2F origin = {})
{
    c.g.target->SetTransform(D2D1::Matrix3x2F::Translation(-origin.x, -origin.y));
    const auto r = D2D1::RectF(.5f, .5f, l.width - .5f, l.height - .5f);
    c.GradientRound(r, l.radius, 0xFFFFFC, 0xFAFCF4, 0xF5F7ED);
    c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, l.radius, l.radius), c.Brush(0xE0E6D9), .8f);
    c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
}

D2D1_POINT_2F ControlOrigin(HWND child, UINT dpi, const RECT& local = {})
{
    POINT origin{local.left, local.top};
    MapWindowPoints(child, GetParent(child), &origin, 1);
    return {origin.x * 96.0f / dpi, origin.y * 96.0f / dpi};
}

void Icon(Canvas& c, int index, float x, float y, UINT ink, float scale = 1)
{
    auto old = D2D1::Matrix3x2F::Identity();
    c.g.target->GetTransform(&old);
    c.g.target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale)
        * D2D1::Matrix3x2F::Translation(x, y) * old);
    const auto outline = [&](D2D1_RECT_F r, float radius)
    {
        c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), c.Brush(ink), 1.65f);
    };
    if (index == 0) // memo / folded lower corner
    {
        const auto path = c.Path([](ID2D1GeometrySink& p)
        {
            p.BeginFigure({6, 2}, D2D1_FIGURE_BEGIN_HOLLOW);
            p.AddBezier(D2D1::BezierSegment({3, 2}, {2, 3}, {2, 6}));
            p.AddLine({2, 19}); p.AddBezier(D2D1::BezierSegment({2, 22}, {3, 23}, {6, 23}));
            p.AddLine({14, 23}); p.AddLine({22, 16}); p.AddLine({22, 6});
            p.AddBezier(D2D1::BezierSegment({22, 3}, {21, 2}, {18, 2}));
            p.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->DrawGeometry(path.Get(), c.Brush(ink), 1.7f, c.g.roundedStroke.Get());
        c.Line({7, 8}, {17, 8}, ink); c.Line({7, 12}, {13, 12}, ink);
        c.Line({14, 22}, {14, 16}, ink); c.Line({14, 16}, {21, 16}, ink);
    }
    else if (index == 1) { outline({2, 2, 22, 22}, 3); c.Line({7, 12}, {11, 16}, ink, 1.9f); c.Line({11, 16}, {18, 8}, ink, 1.9f); }
    else if (index == 2)
    {
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 14}, 9, 9), c.Brush(ink), 1.7f);
        c.Line({9, 1}, {15, 1}, ink); c.Line({12, 2}, {12, 4}, ink);
        c.Line({12, 9}, {12, 14}, ink); c.Line({12, 14}, {16, 16}, ink);
    }
    else if (index == 3)
    {
        const auto bell = c.Path([](ID2D1GeometrySink& p)
        {
            p.BeginFigure({3, 19}, D2D1_FIGURE_BEGIN_FILLED);
            p.AddBezier(D2D1::BezierSegment({7, 15}, {3, 4}, {12, 3}));
            p.AddBezier(D2D1::BezierSegment({21, 4}, {17, 15}, {21, 19}));
            p.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->FillGeometry(bell.Get(), c.Brush(ink == 0x206C62 ? 0x64C2AD : 0xCDEDDD));
        c.g.target->DrawGeometry(bell.Get(), c.Brush(ink), 1.7f, c.g.roundedStroke.Get());
        c.Line({12, 1}, {12, 3}, ink); c.Line({10, 22}, {14, 22}, ink);
    }
    else if (index == 4)
    {
        const auto bubble = c.Path([](ID2D1GeometrySink& p)
        {
            p.BeginFigure({4, 17}, D2D1_FIGURE_BEGIN_HOLLOW);
            p.AddBezier(D2D1::BezierSegment({-4, 5}, {6, -2}, {16, 3}));
            p.AddBezier(D2D1::BezierSegment({27, 7}, {22, 21}, {11, 20}));
            p.AddLine({3, 23}); p.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->DrawGeometry(bubble.Get(), c.Brush(ink), 1.7f, c.g.roundedStroke.Get());
        for (float at : {7.0f, 12.0f, 17.0f}) c.g.target->FillEllipse(D2D1::Ellipse({at, 11}, 1, 1), c.Brush(ink));
    }
    else if (index == 5)
        for (float at : {4.0f, 12.0f, 20.0f}) c.g.target->FillEllipse(D2D1::Ellipse({at, 12}, 1.6f, 1.6f), c.Brush(ink));
    else if (index == 6) // input pencil
    {
        const auto pencil = c.Path([](ID2D1GeometrySink& p)
        {
            p.BeginFigure({4, 18}, D2D1_FIGURE_BEGIN_HOLLOW); p.AddLine({5, 13});
            p.AddLine({17, 2}); p.AddLine({22, 7}); p.AddLine({10, 18});
            p.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->DrawGeometry(pencil.Get(), c.Brush(ink), 1.6f, c.g.roundedStroke.Get());
        c.Line({4, 23}, {21, 23}, ink); c.Line({14, 5}, {19, 10}, ink);
    }
    else if (index == 7) // envelope
    {
        outline({1, 4, 23, 22}, 2);
        c.Line({2, 5}, {12, 14}, ink); c.Line({12, 14}, {22, 5}, ink);
    }
    else if (index == 8) // phone
    {
        const auto phone = c.Path([](ID2D1GeometrySink& p)
        {
            p.BeginFigure({5, 2}, D2D1_FIGURE_BEGIN_HOLLOW);
            p.AddBezier(D2D1::BezierSegment({-3, 5}, {4, 20}, {17, 24}));
            p.AddBezier(D2D1::BezierSegment({21, 25}, {24, 19}, {22, 18}));
            p.AddLine({17, 15}); p.AddLine({14, 18});
            p.AddBezier(D2D1::BezierSegment({10, 16}, {7, 12}, {7, 9}));
            p.AddLine({10, 7}); p.AddLine({7, 2}); p.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->DrawGeometry(phone.Get(), c.Brush(ink), 1.7f, c.g.roundedStroke.Get());
    }
    else if (index == 9) // water drop
    {
        const auto drop = c.Path([](ID2D1GeometrySink& p)
        {
            p.BeginFigure({12, 0}, D2D1_FIGURE_BEGIN_FILLED);
            p.AddBezier(D2D1::BezierSegment({8, 5}, {3, 13}, {3, 17}));
            p.AddBezier(D2D1::BezierSegment({3, 28}, {22, 28}, {22, 17}));
            p.AddBezier(D2D1::BezierSegment({22, 12}, {16, 4}, {12, 0}));
            p.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->FillGeometry(drop.Get(), c.Brush(0xD6EEF8));
        c.g.target->DrawGeometry(drop.Get(), c.Brush(ink), 1.7f, c.g.roundedStroke.Get());
        c.Line({7, 15}, {7, 19}, 0xFFFFFF, 2.3f);
    }
    else if (index == 10) // calendar
    {
        outline({3, 5, 22, 24}, 2);
        c.Line({3, 11}, {22, 11}, ink); c.Line({8, 2}, {8, 8}, ink);
        c.Line({17, 2}, {17, 8}, ink); c.Line({9, 17}, {12, 20}, ink);
        c.Line({12, 20}, {17, 14}, ink);
    }
    else if (index == 11) // bin
    {
        outline({6, 7, 20, 24}, 1.3f); c.Line({3, 6}, {23, 6}, ink);
        c.Line({10, 2}, {16, 2}, ink); c.Line({10, 2}, {10, 5}, ink);
        c.Line({16, 2}, {16, 5}, ink); c.Line({10, 11}, {10, 20}, ink);
        c.Line({16, 11}, {16, 20}, ink);
    }
    else if (index == 12) // clock
    {
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 12}, 10, 10), c.Brush(ink), 1.8f);
        c.Line({12, 6}, {12, 12}, ink); c.Line({12, 12}, {17, 15}, ink);
    }
    c.g.target->SetTransform(old);
}
}

void V::ReleaseResources() noexcept { GraphicsState().reset(); }

V::MemoLayout V::ArrangeMemo(float width, float height, bool expanded, int statusLines, float scrollOffset) noexcept
{
    MemoLayout l;
    l.width = width; l.height = height;
    const float statusHeight = statusLines ? statusLines * 18.0f + 7.0f : 0.0f;
    l.contentHeight = std::max(424.0f + (expanded ? 52.0f : 0.0f) + statusHeight, height);
    // Measured against the reference's paper crop, normalized to 432 DIP wide:
    // three 80-DIP rows, a 14-DIP list/input gap and a 12-DIP input/button gap.
    const float left = 52.0f, right = width - 42.0f;
    const float bottom = l.contentHeight - 42.0f - statusHeight;
    l.title = {88, 43, 207, 87}; l.subtitle = {width - 196, 44, width - 66, 72};
    if (width < 390) l.subtitle = {}; // Decoration yields space before real controls do.
    l.close = {width - 69, 12, width - 39, 42};
    l.save = {left, bottom - 48, left + (right - left - 12) / 2, bottom};
    l.todo = {l.save.right + 12, bottom - 48, right, bottom};
    l.inputFrame = {left, bottom - 60 - (expanded ? 104.0f : 52.0f), right, bottom - 60};
    l.input = {left + 48, l.inputFrame.top + 11, right - 16, l.inputFrame.bottom - 11};
    l.inputRail = {right - 10, l.inputFrame.top + 8, right - 3, l.inputFrame.bottom - 8};
    // Keep editing commands reachable, below the primary controls. They must
    // not create a toolbar-sized gap above the reference's quick input field.
    const float strip = l.contentHeight - 30.0f;
    const float commandRight = right - 44.0f;
    l.mode = {left, strip, commandRight - 104, strip + 20};
    l.newButton = {commandRight - 98, strip, commandRight - 52, strip + 20};
    l.deleteButton = {commandRight - 46, strip, commandRight, strip + 20};
    l.list = {left - 1, 96, right + 1, l.inputFrame.top - 14};
    l.listRail = {right + 4, l.list.top + 5, right + 10, l.list.bottom - 5};
    l.status = {left, bottom + 7, right - 8, bottom + 7 + statusLines * 18.0f};
    for (auto* r : {&l.title, &l.subtitle, &l.close, &l.list, &l.mode, &l.newButton,
            &l.deleteButton, &l.inputFrame, &l.input, &l.inputRail, &l.listRail, &l.save, &l.todo, &l.status})
    {
        r->top -= scrollOffset; r->bottom -= scrollOffset;
    }
    return l;
}

RECT V::Pixels(D2D1_RECT_F r, UINT dpi) noexcept
{
    const float scale = dpi / 96.0f;
    return {static_cast<LONG>(std::lround(r.left * scale)), static_cast<LONG>(std::lround(r.top * scale)),
        static_cast<LONG>(std::lround(r.right * scale)), static_cast<LONG>(std::lround(r.bottom * scale))};
}

void V::ShapeWindow(HWND window, UINT dpi, bool notebook, float radiusDip) noexcept
{
    RECT r{}; GetClientRect(window, &r);
    RECT outer{}; GetWindowRect(window, &outer);
    const float scale = dpi / 96.0f;
    const int radius = static_cast<int>(radiusDip * 2.0f * scale);
    HRGN region = notebook ? FloatingPaperArt::CreateRegion(r.right, r.bottom)
        : CreateRoundRectRgn(0, 0, r.right + 1, r.bottom + 1, radius, radius);
    if (!region) return;
    const LONG outerWidth = outer.right - outer.left;
    if (notebook && outerWidth > r.right)
    {
        // Keep the existing whole-page scroll fallback reachable on short screens.
        HRGN scroll = CreateRectRgn(r.right, 0, outerWidth, r.bottom);
        if (scroll) { CombineRgn(region, region, scroll, RGN_OR); DeleteObject(scroll); }
    }
    if (!SetWindowRgn(window, region, TRUE)) DeleteObject(region);
}

void V::PrepareMemoArt() { (void)Canvas::Resources().Notebook(); }
void V::PrepareFocusArt() { (void)Canvas::Resources().FocusAvatar(); }
void V::PrepareReminderToastArt() { (void)Canvas::Resources().ReminderAvatar(); }

namespace
{
LRESULT CALLBACK VisualButtonProcedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    if (message == BM_SETSTYLE)
    {
        // Dialog keyboard navigation may request BS_DEFPUSHBUTTON. Keep owner
        // drawing, otherwise Windows silently restores a stock button face.
        wParam = (wParam & ~static_cast<WPARAM>(BS_TYPEMASK)) | BS_OWNERDRAW;
    }
    if (message == WM_MOUSEMOVE && IsWindowEnabled(window))
    {
        if (!GetPropW(window, L"AIFriends.F1.Hover"))
        {
            SetPropW(window, L"AIFriends.F1.Hover", reinterpret_cast<HANDLE>(1));
            TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, window, 0};
            TrackMouseEvent(&track);
            InvalidateRect(window, nullptr, FALSE);
        }
    }
    if (message == WM_MOUSELEAVE || message == WM_ENABLE)
    {
        RemovePropW(window, L"AIFriends.F1.Hover");
        InvalidateRect(window, nullptr, FALSE);
    }
    if (message == WM_NCDESTROY)
    {
        RemovePropW(window, L"AIFriends.F1.Hover");
        RemoveWindowSubclass(window, VisualButtonProcedure, id);
    }
    return DefSubclassProc(window, message, wParam, lParam);
}
}

void V::StyleButton(HWND button)
{
    if (!SetWindowSubclass(button, VisualButtonProcedure, 1, 0))
        throw std::runtime_error("Floating tool button style unavailable");
}

namespace
{
// All three notebook pages use these same surfaces and heading treatment.
void NotebookHeading(Canvas& c, D2D1_RECT_F title, D2D1_RECT_F subtitle,
    std::wstring_view titleText, std::wstring_view subtitleText)
{
    c.g.target->SetTransform(D2D1::Matrix3x2F::Rotation(-2, {title.left, title.top + 20}));
    c.Text(titleText, title, V::TitleFontSize, Ink, true);
    c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
    if (subtitle.right <= subtitle.left) return;
    // Longer copy grows toward the title, retaining the shared right margin.
    subtitle.left = std::min(subtitle.left, subtitle.right - static_cast<float>(subtitleText.size()) * V::SubtitleFontSize);
    c.g.target->SetTransform(D2D1::Matrix3x2F::Rotation(-4, {subtitle.left, subtitle.top + 16}));
    c.Text(subtitleText, subtitle, V::SubtitleFontSize, 0x718986, false, false, false, true);
    c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
    const float hx = subtitle.right + 6, hy = subtitle.bottom - 7;
    const auto heart = c.Path([hx, hy](ID2D1GeometrySink& p)
    {
        p.BeginFigure({hx, hy + 8}, D2D1_FIGURE_BEGIN_HOLLOW);
        p.AddBezier(D2D1::BezierSegment({hx - 9, hy}, {hx - 3, hy - 4}, {hx, hy}));
        p.AddBezier(D2D1::BezierSegment({hx + 3, hy - 4}, {hx + 7, hy}, {hx, hy + 8}));
        p.EndFigure(D2D1_FIGURE_END_CLOSED);
    });
    c.g.target->DrawGeometry(heart.Get(), c.Brush(0x6D8E82), 1.1f);
}

void NotebookInput(Canvas& c, D2D1_RECT_F frame, bool focused, float iconTop = 14, float iconScale = .9f)
{
    c.Round(frame, 14, 0xFCFAF6, focused ? 0xB8C9BC : 0xDEDAD2);
    Icon(c, 6, frame.left + 15, frame.top + iconTop, 0x78878A, iconScale);
}

void NotebookActionSurface(Canvas& c, D2D1_RECT_F r, bool primary, bool disabled,
    bool down, bool hover, bool active = false)
{
    if (primary)
    {
        c.Round({r.left + .5f, r.top + 2, r.right + .5f, r.bottom + 1}, 13, 0xC6CDBC, 0, .22f);
        c.GradientRound(r, 13, disabled ? 0x95BAA5 : down ? 0x68A38A : 0x88B99E,
            disabled ? 0x8CB69F : 0x7BB296, disabled ? 0x83AE98 : 0x69A98C);
    }
    else if (active) c.Round(r, 13, 0xDCEEE3, 0x9AC6AE);
    else
    {
        c.GradientRound(r, 13, 0xFFFDFA, !disabled && (down || hover) ? 0xE9F1E7 : 0xFAF8F2, 0xF7F4ED);
        c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, 13, 13), c.Brush(Outline), .9f);
    }
}

void NotebookRowSurface(Canvas& c, D2D1_RECT_F r)
{
    c.Round(r, 13, 0xFFFDFA, 0, .68f);
    c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, 13, 13), c.Brush(0xE8E0D8), .8f);
}
}

void V::PaintMemo(HDC dc, const RECT& bounds, UINT dpi, const MemoLayout& l, bool inputFocused) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        Paper(c, l);
        NotebookHeading(c, l.title, l.subtitle, l.todoPage ? L"待办" : L"备忘录",
            l.todoPage ? L"一件件，慢慢来" : L"小事也值得被记住");
        NotebookInput(c, l.inputFrame, inputFocused);
    });
}

void V::PaintPaperControl(HWND child, HDC dc, const RECT& bounds, UINT dpi, const MemoLayout& layout) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c) { Paper(c, layout, ControlOrigin(child, dpi, bounds)); });
}

void V::PaintMemoButton(const DRAWITEMSTRUCT& item, UINT dpi, const MemoLayout& l, Button button) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        Paper(c, l, ControlOrigin(item.hwndItem, dpi));
        auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        if (button == Button::Close)
        {
            if (down || hover) c.Round(r, 8, 0xE8EEE4);
            c.Line({9, 9}, {21, 21}, Ink, 1.6f); c.Line({21, 9}, {9, 21}, Ink, 1.6f);
        }
        else if (button == Button::New || button == Button::Delete)
        {
            if (down || hover) c.Round(r, 6, 0xE4EDE1);
            c.Text(button == Button::New ? L"新建" : L"删除", r, AuxiliaryFontSize,
                disabled ? 0xADB3A8 : 0x778B7D, false, true);
        }
        else if (button == Button::Save)
        {
            NotebookActionSurface(c, r, true, disabled, down, hover);
            c.Text(L"保存", r, ButtonFontSize, 0xFFFFFF, false, true);
        }
        else
        {
            NotebookActionSurface(c, r, false, disabled, down, hover);
            const wchar_t* label = l.todoPage ? l.selectedCompleted ? L"恢复待办" : L"标记完成" : L"存成待办";
            const UINT ink = disabled ? 0x91A097 : 0x3C5660;
            const float groupLeft = std::max(4.0f, (c.width - (24.0f + 10.0f + ButtonFontSize * 4.0f)) / 2.0f);
            Icon(c, 1, groupLeft, (c.height - 24.0f) / 2.0f, ink);
            c.Text(label, {groupLeft + 34, r.top, c.width - groupLeft, r.bottom},
                ButtonFontSize, ink, false, true);
        }
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 8, 8), c.Brush(0x4D8D70, .6f), 1);
    });
}

void V::PaintLabel(const DRAWITEMSTRUCT& item, UINT dpi, const MemoLayout& l,
    Label label, std::wstring_view text, bool error) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        Paper(c, l, ControlOrigin(item.hwndItem, dpi));
        if (label == Label::Empty)
        {
            Icon(c, 0, (c.width - 24) / 2, 23, 0xA2B7A2);
            c.Text(text, {8, 64, c.width - 8, c.height - 8}, RowSummaryFontSize, 0x8A9C8B, false, true, true);
        }
        else c.Text(text, {0, 0, c.width, c.height}, label == Label::Mode ? AuxiliaryFontSize : StatusFontSize,
            error ? 0xA25F4A : 0x82917E, false, false, label == Label::Status);
    });
}

void V::PaintMemoRow(const DRAWITEMSTRUCT& item, UINT dpi, const MemoLayout& l,
    std::wstring_view title, std::wstring_view summary, std::wstring_view time, bool completed) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        Paper(c, l, ControlOrigin(item.hwndItem, dpi, item.rcItem));
        // The reference's cards gently rise to the right. Keep this transform
        // local to display-only rows; the native Chinese editor stays upright.
        c.g.target->SetTransform(D2D1::Matrix3x2F::Skew(0, CardTilt));
        const auto r = D2D1::RectF(1, 13, c.width - 1, c.height - 2);
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const bool done = l.todoPage && completed;
        NotebookRowSurface(c, r);
        // Both pages use the reference's hollow circle. Only a todo binds it
        // to completion; clicking a memo marker still selects the memo body.
        const auto marker = D2D1::Ellipse(RowMarkerCenter, RowMarkerRadius, RowMarkerRadius);
        if (done)
        {
            c.g.target->FillEllipse(marker, c.Brush(0x7CAE8F));
            c.Line({18, 35}, {22, 39}, 0xFFFFFF, 1.7f);
            c.Line({22, 39}, {29, 30}, 0xFFFFFF, 1.7f);
        }
        c.g.target->DrawEllipse(marker, c.Brush(done ? 0x7CAE8F : selected ? 0x8FB49A : 0x9FBCA5), 1.6f);
        c.Text(title, {45, 19, c.width - 66, 48}, RowTitleFontSize, done ? 0x8B9990 : 0x28383F,
            true, false, false, false, done);
        c.Text(time, {c.width - 63, 19, c.width - 12, 44}, RowTimeFontSize, 0xA3A5A0, false, true);
        c.Text(summary, {45, 46, c.width - 15, 70}, RowSummaryFontSize, 0x7C8788);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 9, 9), c.Brush(0xA8C4AD), .8f);
        c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
    });
}

void V::PaintMenu(HDC dc, const RECT& bounds, UINT dpi) noexcept
{
    Render(dc, bounds, dpi, [](Canvas& c)
    {
        c.GradientRound({0, 0, c.width, c.height}, 22, 0xFFFFFF, 0xFBFCF6, 0xF5F6ED);
        c.g.target->DrawRoundedRectangle(D2D1::RoundedRect({.5f, .5f, c.width - .5f, c.height - .5f}, 22, 22),
            c.Brush(0xE3E9DD), 1);
    });
}

void V::PaintMenuButton(const DRAWITEMSTRUCT& item, UINT dpi, int index, bool active) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [index, active, &item](Canvas& c)
    {
        c.g.target->Clear(Color(0xFBFCF6));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        const auto r = D2D1::RectF(0, 1, c.width, c.height - 2);
        if (active || (!disabled && (down || hover)))
            c.GradientRound(r, 13, 0xE2F3E9, down ? 0xC4E6D4 : 0xD7EEE0, 0xCEE7D6);
        else c.GradientRound(r, 13, 0xFFFEFC, 0xFCFCF8, 0xFAFAF4);
        const UINT ink = disabled ? 0x728982 : active ? 0x206C62 : 0x304E59;
        Icon(c, index == 5 ? 4 : index == 6 ? 5 : index, 18, (c.height - 24) / 2, ink, .95f);
        constexpr const wchar_t* labels[]{L"备忘录", L"待办", L"专注", L"提醒", L"聊天", L"外语练习", L"更多"};
        c.Text(labels[index], {58, disabled ? 3.0f : 0, c.width - 7, disabled ? 33.0f : c.height},
            19, ink, active);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 11, 11), c.Brush(0x9ABBA6), .8f);
    });
}

void V::PaintPractice(HDC dc, const RECT& bounds, UINT dpi, PracticeView view,
    std::wstring_view title, std::wstring_view status, float speechLevel) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        const auto frame = D2D1::RectF(.5f, .5f, c.width - .5f, c.height - .5f);
        c.GradientRound(frame, 20, 0xFFFDFA, 0xFBF8F1, 0xF6F1E7);
        c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(frame, 20, 20), c.Brush(0xDDD6CA), 1);
        if (view == PracticeView::Compact)
        {
            c.g.target->DrawBitmap(c.g.ReminderAvatar(), {10, 8, 74, 72}, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            c.Text(title, {84, 10, c.width - 138, 37}, 16, 0x343831, true);
            // Only actual input/output PCM telemetry moves this meter. No simulated listening.
            for (int i = 0; i < 5; ++i)
            {
                const float height = 3 + std::clamp(speechLevel, 0.0f, 1.0f) * (i % 2 ? 17 : 11);
                const float x = 86.0f + static_cast<float>(i) * 4.0f;
                c.Line({x, 53 - height / 2}, {x, 53 + height / 2},
                    speechLevel > 0 ? 0x4B98B6 : 0xC3C4BA, 2);
            }
            c.Text(status, {112, 39, c.width - 138, 67}, 12, 0x7A7C73);
        }
        else if (view == PracticeView::Setup)
        {
            c.Text(L"和小棉练外语", {24, 17, c.width - 58, 51}, 22, 0x343831, true);
            c.Text(L"一点点开口，就很好。", {24, 53, c.width - 24, 77}, 13, 0x7A7C73);
            c.Line({0, 91}, {c.width, 91}, 0xE7E0D4, 1);
            c.Text(L"语言", {24, 103, c.width - 24, 124}, 14, 0x343831);
            c.Text(L"难度", {24, 179, c.width - 24, 200}, 14, 0x343831);
            c.Text(L"话题", {24, 251, c.width - 24, 272}, 14, 0x343831);
        }
        else
        {
            c.Text(title, {20, 10, c.width - 132, 42}, 16, 0x343831, true);
            c.Text(status, {20, 46, c.width - 20, 82}, 12, 0x7A7C73, false, false, true);
            c.Line({18, 87}, {c.width - 18, 87}, 0xE7E0D4, 1);
            c.Round({14, 92, c.width - 14, 242}, 14, 0xFCFAF6, 0xE5DECF);
            c.Round({14, 282, c.width - 87, 350}, 14, 0xFCFAF6, 0xD9DACF);
        }
    });
}

void V::PaintPracticeButton(const DRAWITEMSTRUCT& item, UINT dpi,
    std::wstring_view text, bool primary, bool danger) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(0xFBF8F1));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const UINT fill = disabled ? 0xEFEEE8 : danger ? 0xE67463
            : primary ? (down ? 0x578563 : 0x77A580) : hover ? 0xE9F0E5 : 0xFFFDFA;
        c.Round(r, 12, fill);
        c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, 12, 12), c.Brush(0xDCD9CE), .8f);
        c.Text(text, r, c.height > 45 ? 18.0f : c.height >= 38 ? 16.0f : 13.0f,
            disabled ? 0xA2A69A : primary || danger ? 0xFFFFFF : 0x454B41, primary, true);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 3, 3), 9, 9), c.Brush(0x3D7360), 1);
    });
}

void V::PaintInputPlaceholder(HWND input, HDC dc, UINT, bool todoPage) noexcept
{
    // Use the EDIT's actual font and formatting rectangle so the first typed
    // Chinese character does not jump away from a separately laid-out hint.
    const int saved = SaveDC(dc);
    if (!saved) return;
    RECT r{}; GetClientRect(input, &r);
    SetDCBrushColor(dc, InputColor);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    const HFONT font = reinterpret_cast<HFONT>(SendMessageW(input, WM_GETFONT, 0, 0));
    if (font) SelectObject(dc, font);
    SendMessageW(input, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&r));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(161, 167, 161));
    DrawTextW(dc, todoPage ? L"写下要做的事……" : L"写点什么……", -1, &r,
        DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    RestoreDC(dc, saved);
}

V::ReminderLayout V::ArrangeReminder(float width, float height) noexcept
{
    ReminderLayout l;
    l.width = width; l.height = height;
    const auto notebook = ArrangeMemo(width, height, false, 0, 0);
    const float left = notebook.inputFrame.left, right = notebook.inputFrame.right;
    l.title = notebook.title;
    l.subtitle = notebook.subtitle;
    l.close = notebook.close;
    const float inputTop = height - 210;
    l.list = {notebook.list.left, notebook.list.top, notebook.list.right, inputTop - 14};
    l.listRail = {notebook.listRail.left, l.list.top + 5, notebook.listRail.right, l.list.bottom - 5};
    l.inputFrame = {left, inputTop, right, inputTop + 40};
    l.input = {notebook.input.left, inputTop + 9, notebook.input.right, inputTop + 31};
    constexpr float widths[]{82, 84, 78, 57, 57};
    const float ratio = (right - left - 24) / 358;
    float x = left;
    for (int i = 0; i < 5; ++i)
    {
        const float w = widths[i] * ratio;
        l.presets[i] = {x, inputTop + 48, x + w, inputTop + 76};
        x += w + 6;
    }
    l.timeFrame = {left, inputTop + 84, left + 172, inputTop + 120};
    l.timeInput = {left + 39, inputTop + 91, left + 132, inputTop + 113};
    l.dropdown = {left + 136, inputTop + 87, left + 166, inputTop + 117};
    const float primaryWidth = (right - left) * .37f;
    l.create = {left, notebook.save.bottom - 40, left + primaryWidth, notebook.save.bottom};
    l.reschedule = {l.create.right + 10, l.create.top, right - 118, l.create.bottom};
    l.cancel = {right - 108, l.create.top, right, l.create.bottom};
    l.footer = {left + 27, l.create.bottom + 5, right - 20, height - 17};
    return l;
}

namespace
{
V::MemoLayout ReminderPaper(const V::ReminderLayout& l)
{
    V::MemoLayout paper;
    paper.width = l.width; paper.height = l.height;
    return paper;
}
}

void V::PaintReminder(HDC dc, const RECT& bounds, UINT dpi, const ReminderLayout& l,
    std::wstring_view status, bool error, bool inputFocused, bool timeFocused) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        Paper(c, ReminderPaper(l));
        NotebookHeading(c, l.title, l.subtitle, L"提醒", L"把重要的事按时记住");
        NotebookInput(c, l.inputFrame, inputFocused, 10, .8f);
        c.Round(l.timeFrame, 14, 0xFCFAF6, timeFocused ? 0xB8C9BC : 0xDEDAD2);
        Icon(c, 12, l.timeFrame.left + 12, l.timeFrame.top + 9, 0x3C5660, .7f);
        c.Text(status.empty() ? L"直接创建，不需要先聊天 ♡" : status,
            l.footer, AuxiliaryFontSize, error ? 0xA25F4A : 0x82917E,
            false, false, false, status.empty());
        // The small footer leaf occupies the same space as the reference.
        const float x = l.footer.left - 20, y = l.footer.top + 6;
        const auto leaf = c.Path([x, y](ID2D1GeometrySink& p)
        {
            p.BeginFigure({x, y + 10}, D2D1_FIGURE_BEGIN_FILLED);
            p.AddBezier(D2D1::BezierSegment({x - 9, y}, {x, y - 6}, {x + 12, y - 7}));
            p.AddBezier(D2D1::BezierSegment({x + 10, y + 4}, {x + 8, y + 12}, {x, y + 10}));
            p.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->FillGeometry(leaf.Get(), c.Brush(0xA5BD95));
        c.Line({x - 4, y + 15}, {x + 6, y + 1}, 0x91AC87, 1);
    });
}

void V::PaintReminderPaper(HWND child, HDC dc, const RECT& bounds, UINT dpi, const ReminderLayout& l) noexcept
{
    PaintPaperControl(child, dc, bounds, dpi, ReminderPaper(l));
}

void V::PaintReminderButton(const DRAWITEMSTRUCT& item, UINT dpi, const ReminderLayout& l,
    ReminderButton button, bool active) noexcept
{
    if (button == ReminderButton::Close)
    {
        PaintMemoButton(item, dpi, ReminderPaper(l), Button::Close);
        return;
    }
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        const bool dropdown = button == ReminderButton::TimeDropdown;
        if (dropdown) c.g.target->Clear(Color(0xFCFAF6));
        else Paper(c, ReminderPaper(l), ControlOrigin(item.hwndItem, dpi));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = !disabled && GetPropW(item.hwndItem, L"AIFriends.F1.Hover");
        const bool primary = button == ReminderButton::Create;
        const bool preset = button >= ReminderButton::TenMinutes && button <= ReminderButton::Tomorrow;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const UINT ink = disabled ? 0x91A097 : primary ? 0xFFFFFF : active ? 0x24675B : 0x3C5660;
        if (dropdown)
        {
            if (hover || down) c.Round(r, 9, 0xE7EFE5);
            const float x = c.width / 2, y = c.height / 2;
            c.Line({x - 5, y - 2}, {x, y + 3}, 0x667C88);
            c.Line({x, y + 3}, {x + 5, y - 2}, 0x667C88);
        }
        else
        {
            NotebookActionSurface(c, r, primary, disabled, down, hover, active);
            constexpr const wchar_t* labels[]{L"", L"创建提醒", L"改期", L"取消提醒",
                L"10分钟后", L"30分钟后", L"1小时后", L"今天", L"明天"};
            const int index = static_cast<int>(button);
            D2D1_RECT_F label = r;
            if (button == ReminderButton::Reschedule || button == ReminderButton::Cancel)
            {
                Icon(c, button == ReminderButton::Reschedule ? 10 : 11,
                    button == ReminderButton::Reschedule ? 13.0f : 11.0f, (c.height - 18) / 2, ink, .68f);
                label.left += 23;
            }
            c.Text(labels[index], label, preset ? 12.5f : primary ? 15.0f : 14.0f, ink, false, true);
        }
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 9, 9), c.Brush(0xA1C2AD), .8f);
    });
}

void V::PaintReminderRow(const DRAWITEMSTRUCT& item, UINT dpi, const ReminderLayout& l,
    std::wstring_view text, std::wstring_view due) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        Paper(c, ReminderPaper(l), ControlOrigin(item.hwndItem, dpi, item.rcItem));
        c.g.target->SetTransform(D2D1::Matrix3x2F::Skew(0, CardTilt));
        const auto r = D2D1::RectF(1, 13, c.width - 1, c.height - 2);
        NotebookRowSurface(c, r);
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const int icon = text.find(L"邮件") != text.npos || text.find(L"邮箱") != text.npos ? 7
            : text.find(L"电话") != text.npos ? 8 : text.find(L"喝水") != text.npos ? 9 : 3;
        Icon(c, icon, 15, 25, selected ? 0x7CAE8F : 0x3C5660, .8f);
        const auto split = text.find_first_of(L"，；。\n");
        const auto title = split == text.npos ? text : text.substr(0, split);
        const auto summary = split == text.npos ? std::wstring_view{} : text.substr(split + 1);
        const float titleTop = summary.empty() ? 22.0f : 15.0f;
        c.Text(title, {45, titleTop, c.width - 103, titleTop + 22}, 16, 0x28383F, true);
        c.Text(due, {c.width - 101, titleTop, c.width - 13, titleTop + 22}, 13.5f, 0xA3A5A0, false, true);
        c.Text(summary, {45, 34, c.width - 15, 55}, 13.5f, 0x7C8788);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 9, 9), c.Brush(0xA8C4AD), .8f);
        c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
    });
}

void V::PaintReminderTimePicker(HDC dc, const RECT& bounds, UINT dpi) noexcept
{
    Render(dc, bounds, dpi, [](Canvas& c)
    {
        c.g.target->Clear(Color(0xFCFAF6));
        c.Round({.5f, .5f, c.width - .5f, c.height - .5f}, 14, 0xFCFAF6, 0xDADFD3);
        c.Text(L"时", {16, 8, 88, 29}, 12, 0x7B8982, false, true);
        c.Text(L"分", {108, 8, 180, 29}, 12, 0x7B8982, false, true);
        c.Round({13, 30, 91, 175}, 9, 0xFAFBF6, 0xE4E8DE);
        c.Round({105, 30, 183, 175}, 9, 0xFAFBF6, 0xE4E8DE);
        c.Text(L":", {91, 87, 105, 115}, 17, 0x8B9A91, false, true);
    });
}

void V::PaintReminderTimePickerItem(const DRAWITEMSTRUCT& item, UINT dpi, int value) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(0xFAFBF6));
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        if (selected) c.Round(r, 7, 0xDCEDE1);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, 7, 7), c.Brush(0xA4C5AD), .8f);
        wchar_t text[4]{}; swprintf_s(text, L"%02d", value);
        c.Text(text, r, 15, selected ? 0x286852 : 0x77857E, selected, true);
    });
}

void V::PaintReminderTimePickerConfirm(const DRAWITEMSTRUCT& item, UINT dpi) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(0xFCFAF6));
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        c.Round(r, 9, down ? 0xC7E1CF : hover ? 0xD8EADD : 0xE3EEE2, 0xBED4BF);
        c.Text(L"确定", r, 13, 0x346B54, true, true);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 7, 7), c.Brush(0x7AA987), .8f);
    });
}

void V::PaintReminderToast(HDC dc, const RECT& bounds, UINT dpi, std::wstring_view text,
    std::wstring_view due) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(0xF9FCF2));
        c.Round({.5f, 12, c.width - .5f, 111}, 48, 0xF9FCF2);
        c.g.target->DrawBitmap(c.g.ReminderAvatar(), {12, 0, 112, 100}, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        Icon(c, 3, 125, 36, 0x192F3C, 1.0f);
        c.Text(std::wstring(L"提醒：") + std::wstring(text), {164, 28, c.width - 45, 59}, 20, 0x152B3B, true);
        c.Text(due, {166, 61, c.width - 44, 87}, 18, 0x657D87);
        c.Round({177, 93, c.width - 29, 131}, 19, 0xFCFDF6, 0xE8EADF);
        c.Text(L"重要的事，别忘了呀～ ♡", {185, 98, c.width - 32, 127}, 16, 0x7D9193,
            false, true, false, true);
        const float x = c.width - 32, y = 40;
        c.Line({x - 5, y - 5}, {x + 5, y + 5}, 0x576A78);
        c.Line({x + 5, y - 5}, {x - 5, y + 5}, 0x576A78);
    });
}

V::FocusLayout V::ArrangeFocus(float width, float height) noexcept
{
    FocusLayout l;
    l.width = width; l.height = height;
    if (width >= FocusWideMinimum)
    {
        l.avatar = {12, 9, 82, 79};
        l.title = {98, 17, 179, 46}; l.time = {181, 17, width - 258, 46};
        l.subtitle = {98, 47, width - 250, 73};
        l.primary = {width - 236, 23, width - 164, 65};
        l.end = {width - 156, 23, width - 84, 65};
        l.compact = {width - 76, 29, width - 46, 59};
        l.close = {width - 40, 29, width - 10, 59};
    }
    else
    {
        l.radius = 28.0f;
        l.avatar = {12, 8, 70, 66};
        l.title = {82, 7, width - 95, 36}; l.time = {width - 93, 7, width - 12, 36};
        l.subtitle = {82, 36, width - 12, 63};
        const float buttonWidth = std::min(72.0f, std::max(40.0f, (width - 118.0f) / 2.0f));
        const float top = std::max(68.0f, height - 54.0f);
        l.primary = {18, top, 18 + buttonWidth, top + 40};
        l.end = {28 + buttonWidth, top, 28 + buttonWidth * 2, top + 40};
        l.compact = {width - 78, top + 5, width - 48, top + 35};
        l.close = {width - 42, top + 5, width - 12, top + 35};
    }
    return l;
}

void V::PaintFocus(HDC dc, const RECT& bounds, UINT dpi, const FocusLayout& l,
    FocusSessionState state, int remainingSeconds) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        FocusSurface(c, l);
        c.g.target->DrawBitmap(c.g.FocusAvatar(), l.avatar, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        const wchar_t* title = state == FocusSessionState::Running ? L"专注中"
            : state == FocusSessionState::Paused ? L"已暂停"
            : state == FocusSessionState::Completed ? L"已完成" : L"准备好";
        wchar_t time[16]{};
        swprintf_s(time, L"%02d:%02d", remainingSeconds / 60, remainingSeconds % 60);
        c.Text(title, l.title, 20.0f, 0x263F46, true);
        c.Text(time, l.time, 24.0f, state == FocusSessionState::Completed ? 0x629D7F : 0x263F46, true);
        c.Text(state == FocusSessionState::Paused ? L"慢慢来，我在这里 ♡"
            : state == FocusSessionState::Completed ? L"辛苦啦，休息一下 ♡" : L"和更好的自己相遇 ♡",
            l.subtitle, 15.0f, 0x84938D);
    });
}

void V::PaintFocusButton(const DRAWITEMSTRUCT& item, UINT dpi, const FocusLayout& l,
    FocusSessionState state, FocusButton button) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        FocusSurface(c, l, ControlOrigin(item.hwndItem, dpi));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        const UINT ink = disabled ? 0xAAB4AC : 0x2F4C55;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 2);
        if (button == FocusButton::Close || button == FocusButton::Compact)
        {
            if (down || hover) c.Round(r, 12, 0xE8EFE3);
            if (button == FocusButton::Close)
            {
                c.Line({9, 9}, {21, 21}, ink, 1.5f); c.Line({21, 9}, {9, 21}, ink, 1.5f);
            }
            else
            {
                c.Line({7, 7}, {13, 13}, ink, 1.5f);
                c.Line({9, 13}, {13, 13}, ink, 1.5f); c.Line({13, 9}, {13, 13}, ink, 1.5f);
                c.g.target->DrawEllipse(D2D1::Ellipse({20, 20}, 4.5f, 4.5f), c.Brush(ink), 1.5f);
            }
        }
        else
        {
            c.Round({r.left, r.top + 2, r.right, r.bottom + 2}, 20, 0xC8D0C0, 0, .18f);
            c.GradientRound(r, 20, 0xFFFFFD, !disabled && (down || hover) ? 0xE8F0E3 : 0xF9FAF3, 0xF1F3E9);
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, 20, 20), c.Brush(0xE1E6DA), .8f);
            const float y = c.height / 2.0f;
            const bool pause = button == FocusButton::Primary && state == FocusSessionState::Running;
            if (button == FocusButton::End) c.Round({14, y - 6, 26, y + 6}, 2, ink);
            else if (pause)
            {
                c.Line({16, y - 6}, {16, y + 6}, ink, 3.0f);
                c.Line({23, y - 6}, {23, y + 6}, ink, 3.0f);
            }
            else
            {
                const auto triangle = c.Path([y](ID2D1GeometrySink& p)
                {
                    p.BeginFigure({15, y - 7}, D2D1_FIGURE_BEGIN_FILLED);
                    p.AddLine({26, y}); p.AddLine({15, y + 7});
                    p.EndFigure(D2D1_FIGURE_END_CLOSED);
                });
                c.g.target->FillGeometry(triangle.Get(), c.Brush(ink));
            }
            c.Text(button == FocusButton::End ? L"结束" : pause ? L"暂停"
                : state == FocusSessionState::Paused ? L"继续" : L"开始",
                {30, 0, c.width - 5, c.height}, 16.0f, ink, false, true);
        }
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 3, 3), 12, 12), c.Brush(0x89B298), .8f);
    });
}

void V::PaintFocusOrb(HDC dc, const RECT& bounds, UINT dpi, FocusSessionState state,
    int remainingSeconds, bool focused) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        // The native circular region clips this fill. Cover its entire edge so
        // a shape switch cannot leave old bar pixels behind the antialiasing.
        c.g.target->Clear(Color(0xEEF3E8));
        const auto center = D2D1::Point2F(c.width / 2.0f, c.height / 2.0f);
        const float radius = std::max(1.0f, std::min(c.width, c.height) / 2.0f - 1.0f);
        const auto surface = c.Gradient({0, 0}, {c.width, c.height}, 0xFFFFFC, 0xEFF6EB, 0xDDEADB);
        c.g.target->FillEllipse(D2D1::Ellipse(center, radius, radius), surface.Get());
        c.g.target->DrawEllipse(D2D1::Ellipse(center, radius, radius), c.Brush(0xBDCFBB), .9f);
        const float trackRadius = std::max(1.0f, radius - 4.0f);
        const auto track = D2D1::Ellipse(center, trackRadius, trackRadius);
        c.g.target->DrawEllipse(track, c.Brush(0xDAE4D5), 2.5f);
        constexpr float totalSeconds = static_cast<float>(
            std::chrono::duration_cast<std::chrono::seconds>(FocusSession::Duration).count());
        const float remaining = std::clamp(static_cast<float>(remainingSeconds) / totalSeconds, 0.0f, 1.0f);
        const UINT ink = state == FocusSessionState::Paused ? 0x9CA995 : 0x72A98C;
        if (remaining >= 1.0f || state == FocusSessionState::Completed)
            c.g.target->DrawEllipse(track, c.Brush(ink), 2.5f);
        else if (remaining > 0.0f)
        {
            const float angle = remaining * 6.2831853f;
            const auto arc = c.Path([&](ID2D1GeometrySink& p)
            {
                p.BeginFigure({center.x, center.y - trackRadius}, D2D1_FIGURE_BEGIN_HOLLOW);
                p.AddArc(D2D1::ArcSegment(
                    {center.x + std::sin(angle) * trackRadius, center.y - std::cos(angle) * trackRadius},
                    {trackRadius, trackRadius}, 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE,
                    remaining > .5f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL));
                p.EndFigure(D2D1_FIGURE_END_OPEN);
            });
            c.g.target->DrawGeometry(arc.Get(), c.Brush(ink), 2.5f, c.g.roundedStroke.Get());
        }
        wchar_t time[16]{};
        swprintf_s(time, L"%02d:%02d", remainingSeconds / 60, remainingSeconds % 60);
        c.Text(time, {6, center.y - 18, c.width - 6, center.y + 5}, 16.0f, 0x31574C, true, true);
        c.Text(state == FocusSessionState::Running ? L"专注" : state == FocusSessionState::Paused ? L"暂停"
            : state == FocusSessionState::Completed ? L"完成" : L"待开始",
            {8, center.y + 5, c.width - 8, center.y + 21}, 10.5f, 0x7B9380, false, true);
        if (focused)
            c.g.target->DrawEllipse(D2D1::Ellipse(center, radius - 1.5f, radius - 1.5f), c.Brush(0x8DB198, .6f), .8f);
    });
}

namespace
{
// Three small box passes approximate a soft Gaussian shadow of the SAME native
// outline, including the slanted top and the empty space between the rings.
// Work is bounded to a tool resize/DPI change; it never runs on a frame timer.
bool BlurShadow(std::uint32_t* pixels, int width, int height, int radius) noexcept
{
    try
    {
        const auto count = static_cast<std::size_t>(width) * height;
        std::vector<float> alpha(count), scratch(count);
        for (std::size_t i = 0; i < count; ++i) alpha[i] = (pixels[i] & 0xFF) / 255.0f;
        const float divisor = static_cast<float>(radius * 2 + 1);
        for (int pass = 0; pass < 3; ++pass)
        {
            for (int y = 0; y < height; ++y)
            {
                const auto row = static_cast<std::size_t>(y) * width;
                float sum = 0;
                for (int x = 0; x <= radius && x < width; ++x) sum += alpha[row + x];
                for (int x = 0; x < width; ++x)
                {
                    scratch[row + x] = sum / divisor;
                    if (x - radius >= 0) sum -= alpha[row + x - radius];
                    if (x + radius + 1 < width) sum += alpha[row + x + radius + 1];
                }
            }
            for (int x = 0; x < width; ++x)
            {
                float sum = 0;
                for (int y = 0; y <= radius && y < height; ++y)
                    sum += scratch[static_cast<std::size_t>(y) * width + x];
                for (int y = 0; y < height; ++y)
                {
                    alpha[static_cast<std::size_t>(y) * width + x] = sum / divisor;
                    if (y - radius >= 0) sum -= scratch[static_cast<std::size_t>(y - radius) * width + x];
                    if (y + radius + 1 < height)
                        sum += scratch[static_cast<std::size_t>(y + radius + 1) * width + x];
                }
            }
        }
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto a = static_cast<UINT>(std::clamp(alpha[i] * 34, 0.0f, 34.0f));
            pixels[i] = (a << 24) | ((89 * a / 255) << 16) | ((79 * a / 255) << 8) | (60 * a / 255);
        }
        return true;
    }
    catch (...) { return false; }
}
}

V::Shadow::~Shadow() { Destroy(); }

void V::Shadow::Destroy() noexcept
{
    if (window_ && IsWindow(window_)) DestroyWindow(window_);
    window_ = nullptr;
    width_ = height_ = clientWidth_ = 0;
    dpi_ = 0;
    radius_ = 0;
}

void V::Shadow::Update(HWND tool, UINT dpi, bool notebook, float radiusDip) noexcept
{
    if (!tool || !IsWindowVisible(tool))
    {
        if (window_) ShowWindow(window_, SW_HIDE);
        return;
    }
    if (!window_)
    {
        WNDCLASSW type{};
        type.hInstance = GetModuleHandleW(nullptr);
        type.lpszClassName = L"AIFriends.F1.SoftShadow";
        type.lpfnWndProc = [](HWND w, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT
        {
            if (msg == WM_NCHITTEST) return HTTRANSPARENT;
            if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
            return DefWindowProcW(w, msg, wp, lp);
        };
        if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;
        window_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            type.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, GetWindow(tool, GW_OWNER),
            nullptr, type.hInstance, nullptr);
        if (!window_) return;
    }
    RECT rectangle{};
    GetWindowRect(tool, &rectangle);
    RECT client{};
    GetClientRect(tool, &client);
    const int pad = MulDiv(ShadowPadding, dpi, 96);
    const int width = rectangle.right - rectangle.left + pad * 2;
    const int height = rectangle.bottom - rectangle.top + pad * 2;
    POINT position{rectangle.left - pad, rectangle.top - pad};
    if (width <= 0 || height <= 0) return;
    if (width_ != width || height_ != height || dpi_ != dpi || clientWidth_ != client.right || radius_ != radiusDip)
    {
        HDC dc = CreateCompatibleDC(nullptr);
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dc || !bitmap || !bits)
        {
            if (bitmap) DeleteObject(bitmap);
            if (dc) DeleteDC(dc);
            return;
        }
        const HGDIOBJ previous = SelectObject(dc, bitmap);
        auto* pixels = static_cast<std::uint32_t*>(bits);
        std::fill_n(pixels, static_cast<std::size_t>(width) * height, 0);
        const int diameter = static_cast<int>(std::lround(radiusDip * 2.0f * dpi / 96.0f));
        HRGN silhouette = notebook ? FloatingPaperArt::CreateRegion(client.right, client.bottom)
            : CreateRoundRectRgn(0, 0, client.right, client.bottom, diameter, diameter);
        bool ready = false;
        if (silhouette)
        {
            OffsetRgn(silhouette, pad, pad + MulDiv(3, dpi, 96));
            FillRgn(dc, silhouette, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
            GdiFlush(); // Finish GDI writes before reading the DIB's pixels.
            DeleteObject(silhouette);
            ready = BlurShadow(pixels, width, height, std::max(1, MulDiv(3, dpi, 96)));
        }
        SIZE size{width, height};
        POINT source{};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        const bool published = ready && UpdateLayeredWindow(window_, nullptr, &position, &size, dc, &source, 0, &blend, ULW_ALPHA);
        if (published)
        {
            width_ = width; height_ = height; dpi_ = dpi; clientWidth_ = client.right;
            radius_ = radiusDip;
        }
        SelectObject(dc, previous);
        DeleteObject(bitmap);
        DeleteDC(dc);
        if (!published) { ShowWindow(window_, SW_HIDE); return; }
    }
    const bool topmost = (GetWindowLongPtrW(tool, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    SetWindowPos(window_, topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
        SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
    SetWindowPos(window_, tool, position.x, position.y, width, height,
        SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void V::ScrollRail::Create(HWND parent, HWND target, bool edit)
{
    target_ = target;
    edit_ = edit;
    window_ = CreateWindowExW(0, L"STATIC", L"滚动", WS_CHILD | SS_NOTIFY,
        0, 0, 1, 1, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window_ || !SetWindowSubclass(window_, Procedure, 1, reinterpret_cast<DWORD_PTR>(this)))
    {
        Destroy();
        throw std::runtime_error("Memo scroll rail creation failed");
    }
}
void V::ScrollRail::Destroy() noexcept
{
    if (window_ && IsWindow(window_)) DestroyWindow(window_);
    window_ = target_ = nullptr;
    dragging_ = false;
}
void V::ScrollRail::Place(const RECT& bounds, UINT dpi) noexcept
{
    dpi_ = dpi;
    if (window_) MoveWindow(window_, bounds.left, bounds.top,
        std::max(1L, bounds.right - bounds.left), std::max(1L, bounds.bottom - bounds.top), TRUE);
    Refresh();
}
void V::ScrollRail::Metrics(int& total, int& page, int& first) const noexcept
{
    total = page = first = 0;
    if (!target_ || !IsWindow(target_)) return;
    RECT bounds{}; GetClientRect(target_, &bounds);
    if (edit_)
    {
        total = static_cast<int>(SendMessageW(target_, EM_GETLINECOUNT, 0, 0));
        first = static_cast<int>(SendMessageW(target_, EM_GETFIRSTVISIBLELINE, 0, 0));
        HDC dc = GetDC(target_);
        if (!dc) { page = 1; return; }
        const HFONT font = reinterpret_cast<HFONT>(SendMessageW(target_, WM_GETFONT, 0, 0));
        const auto previous = SelectObject(dc, font);
        TEXTMETRICW metric{}; GetTextMetricsW(dc, &metric);
        SelectObject(dc, previous); ReleaseDC(target_, dc);
        page = std::max(1, static_cast<int>(bounds.bottom / std::max(1L, metric.tmHeight)));
    }
    else
    {
        total = static_cast<int>(SendMessageW(target_, LB_GETCOUNT, 0, 0));
        first = static_cast<int>(SendMessageW(target_, LB_GETTOPINDEX, 0, 0));
        const int row = static_cast<int>(SendMessageW(target_, LB_GETITEMHEIGHT, 0, 0));
        page = std::max(1, static_cast<int>(bounds.bottom) / std::max(1, row));
    }
}
void V::ScrollRail::Refresh() noexcept
{
    if (!window_) return;
    int total, page, first;
    Metrics(total, page, first);
    ShowWindow(window_, total > page ? SW_SHOWNA : SW_HIDE);
    InvalidateRect(window_, nullptr, FALSE);
}
void V::ScrollRail::ScrollTo(int y) noexcept
{
    int total, page, first;
    Metrics(total, page, first);
    RECT r{}; GetClientRect(window_, &r);
    if (total <= page || r.bottom <= 0) return;
    const int thumb = std::min(static_cast<int>(r.bottom),
        std::max(MulDiv(18, dpi_, 96), static_cast<int>(r.bottom) * page / total));
    const int destination = std::clamp(
        MulDiv(y - thumb / 2, total - page, std::max(1L, r.bottom - thumb)), 0, total - page);
    if (edit_) SendMessageW(target_, EM_LINESCROLL, 0, destination - first);
    else SendMessageW(target_, LB_SETTOPINDEX, destination, 0);
    InvalidateRect(target_, nullptr, FALSE);
    Refresh();
}
LRESULT CALLBACK V::ScrollRail::Procedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR id, DWORD_PTR data)
{
    auto* self = reinterpret_cast<ScrollRail*>(data);
    switch (message)
    {
    case WM_ERASEBKGND: return 1;
    case WM_LBUTTONDOWN:
        self->dragging_ = true; SetCapture(window); self->ScrollTo(GET_Y_LPARAM(lParam)); return 0;
    case WM_MOUSEMOVE:
        if (self->dragging_) self->ScrollTo(GET_Y_LPARAM(lParam));
        return 0;
    case WM_LBUTTONUP:
        self->dragging_ = false;
        if (GetCapture() == window) ReleaseCapture();
        return 0;
    case WM_CAPTURECHANGED: self->dragging_ = false; return 0;
    case WM_MOUSEWHEEL: return SendMessageW(self->target_, message, wParam, lParam);
    case WM_PRINTCLIENT:
    case WM_PAINT:
        {
            PAINTSTRUCT paint{};
            HDC dc = message == WM_PRINTCLIENT ? reinterpret_cast<HDC>(wParam) : BeginPaint(window, &paint);
            RECT bounds{}; GetClientRect(window, &bounds);
            int total, page, first;
            self->Metrics(total, page, first);
            Render(dc, bounds, self->dpi_, [&](Canvas& c)
            {
                if (self->edit_) c.g.target->Clear(Color(0xFCFAF6));
                else
                {
                    RECT parent{}; GetClientRect(GetParent(window), &parent);
                    MemoLayout l;
                    l.width = parent.right * 96.0f / self->dpi_;
                    l.height = parent.bottom * 96.0f / self->dpi_;
                    Paper(c, l, ControlOrigin(window, self->dpi_));
                }
                if (total <= page) return;
                const float thumb = std::min(c.height, std::max(18.0f, c.height * page / total));
                const float y = (c.height - thumb) * std::clamp(first, 0, total - page) / (total - page);
                c.Round({c.width / 2 - 1, 0, c.width / 2 + 1, c.height}, 1, 0xD5DDD0, 0, .55f);
                c.Round({c.width / 2 - 1.5f, y, c.width / 2 + 1.5f, y + thumb}, 1.5f,
                    self->dragging_ ? 0x7DA087 : 0xACBCA9);
            });
            if (message != WM_PRINTCLIENT) EndPaint(window, &paint);
        }
        return 0;
    case WM_NCDESTROY:
        RemoveWindowSubclass(window, Procedure, id);
        self->window_ = nullptr;
        self->dragging_ = false;
        break;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}
