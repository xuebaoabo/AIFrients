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
namespace Colours
{
constexpr UINT Background = RuntimeUiTheme::Rgb(RuntimeUiTheme::Background);
constexpr UINT Surface = RuntimeUiTheme::Rgb(RuntimeUiTheme::Surface);
constexpr UINT Raised = RuntimeUiTheme::Rgb(RuntimeUiTheme::SurfaceRaised);
constexpr UINT Field = RuntimeUiTheme::Rgb(RuntimeUiTheme::Field);
constexpr UINT Disabled = RuntimeUiTheme::Rgb(RuntimeUiTheme::SurfaceDisabled);
constexpr UINT Border = RuntimeUiTheme::Rgb(RuntimeUiTheme::Border);
constexpr UINT Text = RuntimeUiTheme::Rgb(RuntimeUiTheme::Text);
constexpr UINT Muted = RuntimeUiTheme::Rgb(RuntimeUiTheme::MutedText);
constexpr UINT DisabledText = RuntimeUiTheme::Rgb(RuntimeUiTheme::DisabledText);
constexpr UINT Accent = RuntimeUiTheme::Rgb(RuntimeUiTheme::Accent);
constexpr UINT Hover = RuntimeUiTheme::Rgb(RuntimeUiTheme::AccentHover);
constexpr UINT Pressed = RuntimeUiTheme::Rgb(RuntimeUiTheme::AccentPressed);
constexpr UINT AccentText = RuntimeUiTheme::Rgb(RuntimeUiTheme::AccentText);
constexpr UINT Selection = RuntimeUiTheme::Rgb(RuntimeUiTheme::Selection);
constexpr UINT Focus = RuntimeUiTheme::Rgb(RuntimeUiTheme::Focus);
constexpr UINT Success = RuntimeUiTheme::Rgb(RuntimeUiTheme::Success);
constexpr UINT SuccessTint = RuntimeUiTheme::Rgb(RuntimeUiTheme::SuccessTint);
constexpr UINT Warning = RuntimeUiTheme::Rgb(RuntimeUiTheme::Warning);
constexpr UINT WarningTint = RuntimeUiTheme::Rgb(RuntimeUiTheme::WarningTint);
constexpr UINT Danger = RuntimeUiTheme::Rgb(RuntimeUiTheme::Danger);
constexpr UINT DangerTint = RuntimeUiTheme::Rgb(RuntimeUiTheme::DangerTint);
constexpr UINT Shadow = RuntimeUiTheme::Rgb(RuntimeUiTheme::Shadow);
}
constexpr auto Ink = Colours::Text;
constexpr auto Outline = Colours::Border;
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
    bool transparent = false;

    explicit Graphics(bool alpha = false) : transparent(alpha)
    {
        Check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()));
        Check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(write.GetAddressOf())));
        auto stroke = D2D1::StrokeStyleProperties();
        stroke.startCap = stroke.endCap = stroke.dashCap = D2D1_CAP_STYLE_ROUND;
        stroke.lineJoin = D2D1_LINE_JOIN_ROUND;
        Check(factory->CreateStrokeStyle(stroke, nullptr, 0, roundedStroke.GetAddressOf()));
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
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, transparent ? D2D1_ALPHA_MODE_PREMULTIPLIED : D2D1_ALPHA_MODE_IGNORE));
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

std::unique_ptr<Graphics>& GraphicsState(bool transparent = false) noexcept
{
    static thread_local std::unique_ptr<Graphics> graphics;
    static thread_local std::unique_ptr<Graphics> voiceGraphics;
    return transparent ? voiceGraphics : graphics;
}

class Canvas final
{
public:
    Graphics& g;
    float width, height;
    Canvas(HDC dc, const RECT& r, UINT dpi, bool transparent = false) : g(Resources(transparent)),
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
    static Graphics& Resources(bool transparent = false)
    {
        auto& graphics = GraphicsState(transparent);
        if (!graphics) graphics = std::make_unique<Graphics>(transparent);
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

template<class Fn> void Render(HDC dc, const RECT& r, UINT dpi, Fn draw, bool transparent = false) noexcept
{
    if (r.right <= r.left || r.bottom <= r.top || !dpi) return;
    try { Canvas canvas(dc, r, dpi, transparent); draw(canvas); }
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
    c.g.target->Clear(Color(Colours::Background));
    c.g.target->SetTransform(D2D1::Matrix3x2F::Translation(-origin.x, -origin.y));
    c.Round({.5f, .5f, layout.width - .5f, layout.height - .5f}, 16, Colours::Background, Outline);
    if (layout.header.bottom > layout.header.top)
    {
        c.g.target->FillRectangle(layout.header, c.Brush(Colours::Surface));
        c.Line({0, layout.header.bottom}, {layout.width, layout.header.bottom}, Outline, 1);
    }
    if (layout.footerSurface.bottom > layout.footerSurface.top)
    {
        c.g.target->FillRectangle(layout.footerSurface, c.Brush(Colours::Surface));
        c.Line({0, layout.footerSurface.top}, {layout.width, layout.footerSurface.top}, Outline, 1);
    }
    c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
}

void FocusSurface(Canvas& c, const V::FocusLayout& l, D2D1_POINT_2F origin = {})
{
    c.g.target->SetTransform(D2D1::Matrix3x2F::Translation(-origin.x, -origin.y));
    const auto r = D2D1::RectF(.5f, .5f, l.width - .5f, l.height - .5f);
    c.GradientRound(r, l.radius, Colours::Surface, Colours::Surface, Colours::Surface);
    c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, l.radius, l.radius), c.Brush(Colours::Border), .8f);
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
        c.g.target->FillGeometry(bell.Get(), c.Brush(ink == Colours::Accent ? Colours::Success : Colours::SuccessTint));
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
        c.g.target->FillGeometry(drop.Get(), c.Brush(Colours::Selection));
        c.g.target->DrawGeometry(drop.Get(), c.Brush(ink), 1.7f, c.g.roundedStroke.Get());
        c.Line({7, 15}, {7, 19}, Colours::Surface, 2.3f);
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
    else if (index == 13) // language
    {
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 12}, 10, 10), c.Brush(ink), 1.65f);
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 12}, 4.5f, 10), c.Brush(ink), 1.65f);
        c.Line({2, 12}, {22, 12}, ink, 1.65f);
    }
    else if (index == 14) // settings
    {
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 12}, 7, 7), c.Brush(ink), 1.65f);
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 12}, 2.5f, 2.5f), c.Brush(ink), 1.65f);
        for (int tooth = 0; tooth < 8; ++tooth)
        {
            const float angle = tooth * 3.14159265f / 4;
            c.Line({12 + 7 * std::cos(angle), 12 + 7 * std::sin(angle)},
                {12 + 10 * std::cos(angle), 12 + 10 * std::sin(angle)}, ink, 1.8f);
        }
    }
    else if (index == 15) // home
    {
        c.Line({2, 11}, {12, 3}, ink, 1.8f); c.Line({12, 3}, {22, 11}, ink, 1.8f);
        c.Line({5, 10}, {5, 22}, ink, 1.8f); c.Line({5, 22}, {19, 22}, ink, 1.8f);
        c.Line({19, 22}, {19, 10}, ink, 1.8f); c.Line({10, 22}, {10, 15}, ink, 1.8f);
        c.Line({10, 15}, {14, 15}, ink, 1.8f); c.Line({14, 15}, {14, 22}, ink, 1.8f);
    }
    else if (index == 16) // person
    {
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 7}, 5, 5), c.Brush(ink), 1.7f);
        const auto shoulders = c.Path([](ID2D1GeometrySink& p)
        {
            p.BeginFigure({3, 23}, D2D1_FIGURE_BEGIN_HOLLOW);
            p.AddBezier(D2D1::BezierSegment({4, 15}, {20, 15}, {21, 23}));
            p.EndFigure(D2D1_FIGURE_END_OPEN);
        });
        c.g.target->DrawGeometry(shoulders.Get(), c.Brush(ink), 1.7f, c.g.roundedStroke.Get());
    }
    else if (index == 17) // data
    {
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 5}, 9, 3), c.Brush(ink), 1.6f);
        c.Line({3, 5}, {3, 20}, ink, 1.6f); c.Line({21, 5}, {21, 20}, ink, 1.6f);
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 12}, 9, 3), c.Brush(ink), 1.3f);
        c.g.target->DrawEllipse(D2D1::Ellipse({12, 20}, 9, 3), c.Brush(ink), 1.6f);
    }
    else if (index == 18) // privacy
    {
        const auto shield = c.Path([](ID2D1GeometrySink& p)
        {
            p.BeginFigure({12, 2}, D2D1_FIGURE_BEGIN_HOLLOW);
            p.AddLine({21, 5}); p.AddLine({20, 14});
            p.AddBezier(D2D1::BezierSegment({19, 18}, {16, 21}, {12, 23}));
            p.AddBezier(D2D1::BezierSegment({8, 21}, {5, 18}, {4, 14}));
            p.AddLine({3, 5}); p.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->DrawGeometry(shield.Get(), c.Brush(ink), 1.7f, c.g.roundedStroke.Get());
        c.Line({9, 12}, {11, 15}, ink, 1.7f); c.Line({11, 15}, {16, 9}, ink, 1.7f);
    }
    else if (index == 19) // voice
    {
        constexpr float heights[]{8, 17, 23, 13, 20, 10};
        for (int bar = 0; bar < 6; ++bar)
        {
            const float barX = 2.0f + bar * 4.0f;
            c.Line({barX, 12.0f - heights[bar] / 2}, {barX, 12.0f + heights[bar] / 2}, ink, 2.1f);
        }
    }
    c.g.target->SetTransform(old);
}
}

namespace
{
void ControlSymbol(Canvas& c, V::ControlIcon icon, float x, float y, UINT ink, float size = 20)
{
    using I = V::ControlIcon;
    const float s = size / 20;
    const auto point = [&](float dx, float dy) { return D2D1::Point2F(x + dx * s, y + dy * s); };
    const auto line = [&](float x1, float y1, float x2, float y2) { c.Line(point(x1, y1), point(x2, y2), ink, 1.8f * s); };
    switch (icon)
    {
    case I::Close: line(-5, -5, 5, 5); line(5, -5, -5, 5); break;
    case I::Expand:
        line(-7, -2, -7, -7); line(-7, -7, -2, -7); line(-7, -7, -1, -1);
        line(2, 7, 7, 7); line(7, 7, 7, 2); line(7, 7, 1, 1); break;
    case I::Collapse:
        line(-7, -7, -1, -1); line(-1, -1, -5, -1); line(-1, -1, -1, -5);
        line(7, 7, 1, 1); line(1, 1, 5, 1); line(1, 1, 1, 5); break;
    case I::Previous: line(2, -6, -3, 0); line(-3, 0, 2, 6); break;
    case I::Next: line(-2, -6, 3, 0); line(3, 0, -2, 6); break;
    case I::Plus: line(-6, 0, 6, 0); line(0, -6, 0, 6); break;
    case I::Minus: line(-6, 0, 6, 0); break;
    case I::Check: line(-6, 0, -2, 4); line(-2, 4, 6, -5); break;
    case I::Pin:
        {
            const auto pin = c.Path([&](ID2D1GeometrySink& sink)
            {
                sink.BeginFigure(point(-4, -7), D2D1_FIGURE_BEGIN_HOLLOW);
                for (const auto p : {point(4, -7), point(3, -1), point(6, 3), point(-6, 3), point(-3, -1)}) sink.AddLine(p);
                sink.EndFigure(D2D1_FIGURE_END_CLOSED);
            });
            c.g.target->DrawGeometry(pin.Get(), c.Brush(ink), 1.8f * s, c.g.roundedStroke.Get());
            line(0, 3, 0, 8); break;
        }
    case I::Undo:
        {
            const auto arc = c.Path([&](ID2D1GeometrySink& sink)
            {
                sink.BeginFigure(point(-5, -3), D2D1_FIGURE_BEGIN_HOLLOW);
                sink.AddBezier(D2D1::BezierSegment(point(7, -11), point(12, 7), point(0, 7)));
                sink.EndFigure(D2D1_FIGURE_END_OPEN);
            });
            c.g.target->DrawGeometry(arc.Get(), c.Brush(ink), 1.8f * s, c.g.roundedStroke.Get());
            line(-5, -3, -5, -8); line(-5, -3, 0, -3); break;
        }
    case I::Notebook: Icon(c, 0, x - size / 2, y - size / 2, ink, size / 24); break;
    case I::Task: Icon(c, 1, x - size / 2, y - size / 2, ink, size / 24); break;
    case I::Bell: Icon(c, 3, x - size / 2, y - size / 2, ink, size / 24); break;
    case I::More: Icon(c, 5, x - size / 2, y - size / 2, ink, size / 24); break;
    case I::Edit: Icon(c, 6, x - size / 2, y - size / 2, ink, size / 24); break;
    case I::Trash: Icon(c, 11, x - size / 2, y - size / 2, ink, size / 24); break;
    case I::Settings: Icon(c, 14, x - size / 2, y - size / 2, ink, size / 24); break;
    case I::None: break;
    }
}
}

void V::ReleaseResources() noexcept { GraphicsState().reset(); GraphicsState(true).reset(); }

V::MemoLayout V::ArrangeMemo(float width, float height, bool, int statusLines, float scrollOffset,
    bool todoBatchToolbar, bool editorView) noexcept
{
    MemoLayout l;
    l.width = width; l.height = height;
    l.splitView = width >= 660;
    l.editorVisible = l.splitView || editorView;
    l.listVisible = l.splitView || !editorView;
    const float header = RuntimeUiTheme::HeaderHeight;
    const float footer = !l.splitView && statusLines >= 3 ? 120.0f : RuntimeUiTheme::FooterHeight;
    // A narrow notebook changes its visible pane, not the length of the page.
    // Retain a small scroll fallback only for genuinely short work areas.
    l.contentHeight = std::max(480.0f, height);
    const float left = 20, right = std::max(left + 1, width - 20);
    const float listRight = l.splitView ? left + std::clamp(width * .39f, 260.0f, 360.0f) : right;
    const float editorLeft = l.splitView ? listRight + 20 : left;
    const float end = l.contentHeight - footer;
    const float editorTop = 88;
    l.header = {0, 0, width, header};
    l.body = {0, header, width, std::max(header, height - footer)};
    l.footerSurface = {0, std::max(header, height - footer), width, height};
    l.title = {left, 14, right - 168, 43}; l.subtitle = {left, 46, right - 42, 70};
    l.close = {right - 30, 18, right, 48};
    l.newButton = {right - 156, 14, right - 46, 52};
    l.searchFrame = {left, 88, listRight, 128};
    l.search = {left + 12, 97, listRight - 12, 122};
    l.sort = {left, 138, listRight, 170};
    const float filterWidth = (listRight - left - 12) / 3;
    for (int i = 0; i < 3; ++i)
        l.filters[i] = {left + i * (filterWidth + 6), 180,
            left + i * (filterWidth + 6) + filterWidth, 212};
    l.batchComplete = {left, 220, listRight - 98, 252};
    l.batchUndo = {listRight - 90, 220, listRight, 252};
    l.list = {left, todoBatchToolbar ? 262.0f : 182.0f, listRight, end - 12};
    l.listRail = {listRight + 2, l.list.top + 5, listRight + 8, l.list.bottom - 5};
    l.mode = {editorLeft, editorTop, right, editorTop + 42};
    // Stable editor and action geometry: status text does not shift the caret.
    l.inputFrame = {editorLeft, editorTop + 48, right, end - 130};
    l.input = {editorLeft + 12, l.inputFrame.top + 12, right - 18, l.inputFrame.bottom - 12};
    l.inputRail = {right - 10, l.inputFrame.top + 8, right - 3, l.inputFrame.bottom - 8};
    const float half = (right - editorLeft - 8) / 2;
    l.todo = {editorLeft, end - 120, editorLeft + half, end - 88};
    l.reminder = {editorLeft + half + 8, l.todo.top, right, l.todo.bottom};
    l.pin = {editorLeft, end - 80, editorLeft + half, end - 48};
    l.showCard = {editorLeft + half + 8, l.pin.top, right, l.pin.bottom};
    l.attachments = {editorLeft, end - 40, editorLeft + half, end - 8};
    l.deleteButton = {editorLeft + half + 8, l.attachments.top, right, l.attachments.bottom};
    const float footerTop = std::max(header, height - footer);
    l.back = {left, 16, left + 100, 50};
    l.save = {right - 144, footerTop + 13, right, footerTop + 51};
    // Narrow pages keep a reversible pane switch beside the page title.
    if (!l.splitView) l.title = {left + 108, 14, right - 168, 43};
    l.status = {left, footerTop + 7, l.editorVisible ? right - 160 : right, height - 5};
    if (!l.splitView && statusLines >= 3)
        l.status = {left, footerTop + 58, right, height - 5};
    for (auto* r : {&l.searchFrame, &l.search, &l.sort, &l.filters[0], &l.filters[1], &l.filters[2],
            &l.batchComplete, &l.batchUndo, &l.list, &l.listRail, &l.mode, &l.inputFrame, &l.input,
            &l.inputRail, &l.todo, &l.reminder, &l.pin, &l.showCard, &l.attachments, &l.deleteButton})
    { r->top -= scrollOffset; r->bottom -= scrollOffset; }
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
    HRGN region = CreateRoundRectRgn(0, 0, r.right + 1, r.bottom + 1, radius, radius);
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

void V::PrepareMemoArt() { Canvas::Resources().EnsureTarget(); }
void V::PrepareFocusArt() { (void)Canvas::Resources().FocusAvatar(); }
void V::PrepareReminderToastArt() { Canvas::Resources().EnsureTarget(); }

namespace
{
LRESULT CALLBACK VisualButtonProcedure(HWND window, UINT message, WPARAM wParam,
    LPARAM lParam, UINT_PTR id, DWORD_PTR)
{
    if (message == WM_ERASEBKGND) return 1;
    if (message == BM_SETSTYLE)
    {
        // Dialog keyboard navigation may request BS_DEFPUSHBUTTON. Keep owner
        // drawing, otherwise Windows silently restores a stock button face.
        wParam = (wParam & ~static_cast<WPARAM>(BS_TYPEMASK)) | BS_OWNERDRAW;
    }
    if (message == WM_SETCURSOR && GetPropW(window, L"AIFriends.PaperAction") && IsWindowEnabled(window))
    {
        SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE;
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
        RemovePropW(window, L"AIFriends.PaperAction");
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
    c.Text(titleText, title, V::TitleFontSize, Ink, true);
    c.Text(subtitleText, subtitle, 12, Colours::Muted);
}

}

void V::PaintMemo(HDC dc, const RECT& bounds, UINT dpi, const MemoLayout& l, bool inputFocused) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        Paper(c, l);
        NotebookHeading(c, l.title, l.subtitle, l.todoPage ? L"待办" : L"备忘录", l.subtitleText);
        c.g.target->PushAxisAlignedClip(l.body, D2D1_ANTIALIAS_MODE_ALIASED);
        if (l.listVisible) c.Round(l.searchFrame, 9, Colours::Field, Colours::Border);
        if (l.editorVisible) c.Round(l.inputFrame, 10, Colours::Field, inputFocused ? Colours::Focus : Colours::Border);
        c.g.target->PopAxisAlignedClip();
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
            if (down || hover) c.Round(r, 8, Colours::Selection);
            c.Line({9, 9}, {21, 21}, Colours::Muted, 1.6f); c.Line({21, 9}, {9, 21}, Colours::Muted, 1.6f);
        }
        else if (button == Button::New || button == Button::Delete)
        {
            if (!disabled && (down || hover)) c.Round(r, 7, button == Button::Delete ? Colours::DangerTint : Colours::Selection);
            wchar_t caption[64]{}; GetWindowTextW(item.hwndItem, caption, 64);
            c.Text(*caption ? caption : button == Button::New ? L"新建" : L"删除", r, 13,
                disabled ? Colours::DisabledText : button == Button::Delete ? Colours::Danger : Colours::Accent, false, true);
        }
        else if (button == Button::Save)
        {
            c.Round(r, 9, disabled ? Colours::Disabled : down ? Colours::Pressed : hover ? Colours::Hover : Colours::Accent);
            wchar_t caption[64]{}; GetWindowTextW(item.hwndItem, caption, 64);
            c.Text(*caption ? caption : l.hasSelection ? L"保存修改" : l.todoPage ? L"添加待办" : L"保存", r, 15,
                disabled ? Colours::DisabledText : Colours::AccentText, true, true);
        }
        else
        {
            c.Round(r, 9, !disabled && (down || hover) ? Colours::Selection : Colours::Surface, Colours::Border);
            const wchar_t* label = button == Button::Reminder ? L"设提醒" : l.todoPage ? l.selectedCompleted ? L"恢复待办" : L"标记完成" : L"加入待办";
            c.Text(label, r, 14, disabled ? Colours::DisabledText : Colours::Accent, false, true);
        }
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 8, 8), c.Brush(button == Button::Save ? Colours::AccentText : Colours::Focus), 1);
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
            const float top = std::max(0.0f, (c.height - 48) / 2);
            c.Text(text, {16, top, c.width - 16, std::min(c.height, top + 48)},
                14, Colours::Muted, false, true, true);
        }
        else c.Text(text, {0, 0, c.width, c.height}, label == Label::Mode ? AuxiliaryFontSize : StatusFontSize,
            error && label == Label::Status ? Colours::Danger : Colours::Muted, false, false, true);
    });
}

void V::PaintMemoRow(const DRAWITEMSTRUCT& item, UINT dpi, const MemoLayout& l,
    std::wstring_view title, std::wstring_view summary, std::wstring_view time, bool completed) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        Paper(c, l, ControlOrigin(item.hwndItem, dpi, item.rcItem));
        const auto r = D2D1::RectF(1, 3, c.width - 1, c.height - 3);
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const bool done = l.todoPage && completed;
        c.Round(r, 9, selected ? Colours::Selection : Colours::Surface, selected ? Colours::Focus : Colours::Border);
        const auto marker = D2D1::Ellipse(RowMarkerCenter, RowMarkerRadius, RowMarkerRadius);
        if (l.todoPage && done)
        {
            c.g.target->FillEllipse(marker, c.Brush(Colours::Accent));
            c.Line({18, 35}, {22, 39}, Colours::Surface, 1.7f);
            c.Line({22, 39}, {29, 30}, Colours::Surface, 1.7f);
        }
        if (l.todoPage) c.g.target->DrawEllipse(marker, c.Brush(done ? Colours::Accent : Colours::Muted), 1.5f);
        const float textLeft = l.todoPage ? 45.0f : 14.0f;
        const float titleTop = 9.0f;
        c.Text(title, {textLeft, titleTop, c.width - 14, titleTop + 25}, RowTitleFontSize, done ? Colours::Muted : Colours::Text,
            true, false, false, false, done);
        c.Text(summary.empty() ? time : summary, {textLeft, 36, c.width - 14, 59}, RowSummaryFontSize, Colours::Muted);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 8, 8), c.Brush(Colours::Accent), 1);
    });
}

void V::PaintMenu(HDC dc, const RECT& bounds, UINT dpi, bool arc) noexcept
{
    Render(dc, bounds, dpi, [arc](Canvas& c)
    {
        if (arc)
        {
            c.g.target->Clear(Color(Colours::Background));
            const float unit = std::min(c.width / V::ArcMenuWidth, c.height / V::ArcMenuHeight);
            const auto left = (c.width - V::ArcMenuWidth * unit) / 2;
            const auto top = (c.height - V::ArcMenuHeight * unit) / 2;
            constexpr D2D1_POINT_2F centers[]{{48, 42}, {120, 98}, {182, 176},
                {183, 276}, {124, 364}, {48, 440}};
            for (int index = 0; index < 6; ++index)
            {
                const float radius = (index == 1 ? 41.0f : 35.0f) * unit;
                c.g.target->FillEllipse(D2D1::Ellipse({left + centers[index].x * unit,
                    top + centers[index].y * unit + 2 * unit}, radius + 4 * unit, radius + 4 * unit),
                    c.Brush(Colours::Focus, .22f));
            }
            return;
        }
        c.Round({.5f, .5f, c.width - .5f, c.height - .5f}, 18, Colours::Background, Outline);
    });
}

void V::PaintMenuButton(const DRAWITEMSTRUCT& item, UINT dpi, int index, bool arc) noexcept
{
    if (index < 0 || index >= 7) return;
    Render(item.hDC, item.rcItem, dpi, [index, &item, arc](Canvas& c)
    {
        if (arc)
        {
            const bool disabled = (item.itemState & ODS_DISABLED) != 0;
            const bool down = (item.itemState & ODS_SELECTED) != 0;
            const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
            const bool featured = index == 1;
            c.g.target->Clear(Color(Colours::Background));
            const auto circle = D2D1::Ellipse({c.width / 2, c.height / 2}, c.width / 2 - 1, c.height / 2 - 1);
            const UINT fill = featured ? down ? Colours::Selection : hover ? Colours::Selection : Colours::Raised
                : down ? Colours::Raised : hover ? Colours::Raised : Colours::Surface;
            c.g.target->FillEllipse(circle, c.Brush(fill));
            c.g.target->DrawEllipse(circle, c.Brush(featured ? Colours::Focus : Colours::Border), 1);
            const UINT ink = disabled ? Colours::DisabledText : Colours::Accent;
            constexpr int icons[]{4, 15, 19, 16, 18, 5};
            wchar_t label[32]{};
            GetWindowTextW(item.hwndItem, label, static_cast<int>(std::size(label)));
            const float scale = featured ? 1.0f : .9f;
            Icon(c, icons[index], (c.width - 24 * scale) / 2, featured ? 13.0f : 10.0f, ink, scale);
            c.Text(label, {0, featured ? 50.0f : 42.0f, c.width, c.height - 6}, featured ? 14.0f : 12.0f, ink, featured, true);
            if (item.itemState & ODS_FOCUS)
                c.g.target->DrawEllipse(D2D1::Ellipse({c.width / 2, c.height / 2}, c.width / 2 - 3, c.height / 2 - 3), c.Brush(ink), 1);
            return;
        }
        c.g.target->Clear(Color(Colours::Surface));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        const auto r = D2D1::RectF(0, 1, c.width, c.height - 1);
        const bool focused = (item.itemState & ODS_FOCUS) != 0;
        const UINT background = index == 6 ? Colours::Raised : Colours::Surface;
        c.Round(r, 10, !disabled && down ? Colours::Selection : !disabled && (hover || focused) ? Colours::Raised : background);
        constexpr UINT iconColors[]{Colours::Warning, Colours::Focus, Colours::Warning, Colours::Warning,
            Colours::Success, Colours::Focus, Colours::Success};
        c.Round({7, 5, 39, 37}, 9, disabled ? Colours::Disabled : iconColors[index]);
        Icon(c, index == 5 ? 13 : index == 6 ? 14 : index, 12, 11, Colours::Surface, .75f);
        const UINT ink = disabled ? Colours::DisabledText : index == 6 ? Colours::Accent : Ink;
        wchar_t label[32]{};
        GetWindowTextW(item.hwndItem, label, static_cast<int>(std::size(label)));
        c.Text(label, {51, 0, c.width - 14, c.height}, 14, ink, index == 6);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 1, 1), 7, 7), c.Brush(Colours::Accent), 1);
    });
}

V::PracticeSentenceLayout V::ArrangePracticeSentence(const std::vector<std::wstring>& parts, D2D1_RECT_F area, float fontSize)
{
    PracticeSentenceLayout result;
    auto& graphics = Canvas::Resources();
    const float lineHeight = fontSize + 22;
    float x = area.left, y = area.top;
    const auto wrap = [&](float width)
    {
        if (x + width > area.right && x > area.left) { x = area.left; y += lineHeight; }
    };
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        const std::wstring_view part = parts[i];
        for (std::size_t offset = 0; offset < part.size();)
        {
            if (part[offset] == L'\r' || part[offset] == L'\n') { ++offset; x = area.left; y += lineHeight; continue; }
            auto end = part.find(L' ', offset);
            if (end == std::wstring_view::npos) end = part.size(); else ++end;
            const auto word = part.substr(offset, end - offset);
            ComPtr<IDWriteTextLayout> layout;
            Check(graphics.write->CreateTextLayout(word.data(), static_cast<UINT32>(word.size()),
                graphics.Font(fontSize, false, false).value.Get(), 4096, lineHeight, layout.GetAddressOf()));
            DWRITE_TEXT_METRICS metrics{}; Check(layout->GetMetrics(&metrics));
            const float width = metrics.widthIncludingTrailingWhitespace;
            wrap(width);
            result.runs.push_back({word, {x, y + 4, x + width + 1, y + lineHeight - 4}});
            x += width; offset = end;
        }
        if (i + 1 < parts.size() && i < 3)
        {
            const float width = std::min(148.0f, (area.right - area.left) * .38f);
            wrap(width);
            result.blanks[i] = {x + 5, y + 6, x + width - 5, y + lineHeight - 5};
            x += width + 4;
        }
    }
    result.bottom = y + lineHeight;
    return result;
}

V::PracticeLayout V::ArrangePractice(float width, float height, bool translation, std::size_t blankCount) noexcept
{
    PracticeLayout l;
    l.width = width; l.height = height; l.translation = translation;
    if (translation)
    {
        l.wideQuiz = width >= 800;
        const float scale = l.wideQuiz ? std::clamp((height - 200) / 520, .55f, 1.0f)
            : std::clamp((height - 280) / 520, .4f, .8f);
        const auto y = [&](float value) { return 104 + (value - 104) * scale; };
        const float mainRight = l.wideQuiz ? width - 340 : width - 24;
        l.lesson = {24, 108, mainRight, l.wideQuiz ? height - 100 : height - 126};
        l.explanation = l.wideQuiz ? D2D1_RECT_F{mainRight + 24, 108, width - 24, height - 100} : D2D1_RECT_F{};
        l.source = {48, y(144), mainRight - 28, y(222)};
        l.question = {48, y(264), mainRight - 28, y(342)};
        for (int i = 0; i < 3; ++i)
        {
            const float top = y(382.0f + 56.0f * i);
            l.blanks[i] = {88, top, mainRight - 120, top + std::max(28.0f, 40 * scale)};
            l.marks[i] = {mainRight - 108, top - 1, mainRight - 24, l.blanks[i].bottom + 1};
        }
        if (l.wideQuiz)
        {
            const auto last = std::clamp<std::size_t>(blankCount, 1, 3) - 1;
            const float checkTop = std::min(height - 152, l.blanks[last].bottom + 24);
            l.actions[0] = {48, checkTop, 244, checkTop + 48};
            const float side = l.explanation.left + 20;
            l.feedback = {side, 158, width - 44, height - 210};
            l.actions[1] = {side, height - 172, side + 110, height - 132};
            l.actions[2] = {side + 120, height - 172, width - 44, height - 132};
            l.actions[3] = {width - 220, height - 78, width - 24, height - 30};
        }
        else
        {
            const float buttonWidth = (width - 84) / 4;
            for (int i = 0; i < 4; ++i)
                l.actions[i] = {24 + i * (buttonWidth + 12), height - 112, 24 + i * (buttonWidth + 12) + buttonWidth, height - 64};
            const float top = l.blanks[std::clamp<std::size_t>(blankCount, 1, 3) - 1].bottom + 18;
            l.feedback = {48, top, width - 48, height - 138};
        }
        l.footer[0] = {24, height - 44, 132, height - 12};
    }
    else
    {
        l.player = {20, 100, width - 20, height - 264};
        const float buttonWidth = (width - 64) / 4;
        for (int i = 0; i < 4; ++i)
            l.actions[i] = {20 + i * (buttonWidth + 8), height - 250, 20 + i * (buttonWidth + 8) + buttonWidth, height - 216};
        l.input = {28, height - 192, width - 110, height - 136};
        l.send = {width - 86, height - 202, width - 20, height - 126};
        const float modeWidth = (width - 56) / 3;
        for (int i = 0; i < 3; ++i)
            l.modes[i] = {20 + i * (modeWidth + 8), height - 110, 20 + i * (modeWidth + 8) + modeWidth, height - 76};
        l.footer[0] = {20, height - 58, 110, height - 28};
        l.footer[1] = {118, height - 58, 222, height - 28};
        l.footer[2] = {230, height - 58, width - 88, height - 28};
        l.footer[3] = {width - 80, height - 58, width - 20, height - 28};
    }
    return l;
}

void V::PaintPractice(HDC dc, const RECT& bounds, UINT dpi, PracticeView view,
    const PracticePresentation& p) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        const UINT activityColor = p.paused ? Colours::DisabledText : p.speaking ? Colours::Warning : Colours::Accent;
        const auto audioOrb = [&](D2D1_POINT_2F center, float radius)
        {
            const bool active = !p.paused && (p.speaking || p.listening || p.hearing);
            const float level = std::clamp(p.speechLevel, 0.0f, 1.0f);
            if (active)
            {
                for (int i = 0; i < 2; ++i)
                {
                    const float phase = std::fmod(p.animation + i * .5f, 1.0f);
                    const float waveRadius = radius + 4 + phase * (10 + level * 12);
                    c.g.target->DrawEllipse(D2D1::Ellipse(center, waveRadius, waveRadius),
                        c.Brush(activityColor, (1 - phase) * (.16f + level * .24f)), 1.8f);
                }
            }
            c.g.target->FillEllipse(D2D1::Ellipse(center, radius, radius),
                c.Brush(p.paused ? Colours::Raised : p.speaking ? Colours::Selection : Colours::Selection));
            c.g.target->DrawEllipse(D2D1::Ellipse(center, radius - 4, radius - 4), c.Brush(activityColor, .18f), 1);
            const float s = radius / 32;
            const auto point = [&](float x, float y) { return D2D1::Point2F(center.x + x * s, center.y + y * s); };
            if (p.paused)
            {
                c.Line(point(-6, -10), point(-6, 10), activityColor, 4 * s);
                c.Line(point(6, -10), point(6, 10), activityColor, 4 * s);
            }
            else if (p.speaking)
            {
                const auto speaker = c.Path([&](ID2D1GeometrySink& sink)
                {
                    sink.BeginFigure(point(-14, -5), D2D1_FIGURE_BEGIN_FILLED);
                    for (const auto v : {point(-7, -5), point(2, -13), point(2, 13), point(-7, 5), point(-14, 5)}) sink.AddLine(v);
                    sink.EndFigure(D2D1_FIGURE_END_CLOSED);
                });
                c.g.target->FillGeometry(speaker.Get(), c.Brush(activityColor));
                for (int i = 0; i < 2; ++i)
                {
                    const float x = 7.0f + i * 6, y = 6.0f + i * 5;
                    const auto arc = c.Path([&](ID2D1GeometrySink& sink)
                    {
                        sink.BeginFigure(point(x, -y), D2D1_FIGURE_BEGIN_HOLLOW);
                        sink.AddBezier(D2D1::BezierSegment(point(x + 6, -y / 2), point(x + 6, y / 2), point(x, y)));
                        sink.EndFigure(D2D1_FIGURE_END_OPEN);
                    });
                    c.g.target->DrawGeometry(arc.Get(), c.Brush(activityColor), 2 * s);
                }
            }
            else if (p.listening || p.hearing)
            {
                const auto mic = D2D1::RectF(center.x - 5 * s, center.y - 14 * s, center.x + 5 * s, center.y + 4 * s);
                c.Round(mic, 5 * s, activityColor);
                const auto stand = c.Path([&](ID2D1GeometrySink& sink)
                {
                    sink.BeginFigure(point(-10, -1), D2D1_FIGURE_BEGIN_HOLLOW);
                    sink.AddBezier(D2D1::BezierSegment(point(-10, 13), point(10, 13), point(10, -1)));
                    sink.EndFigure(D2D1_FIGURE_END_OPEN);
                });
                c.g.target->DrawGeometry(stand.Get(), c.Brush(activityColor), 2 * s);
                c.Line(point(0, 10), point(0, 16), activityColor, 2 * s);
                c.Line(point(-6, 16), point(6, 16), activityColor, 2 * s);
            }
            else
            {
                for (int i = -1; i <= 1; ++i)
                    c.g.target->FillEllipse(D2D1::Ellipse(point(i * 9.0f, 0), 2.5f * s, 2.5f * s), c.Brush(activityColor));
            }
        };
        if (view == PracticeView::Voice)
        {
            c.g.target->Clear(D2D1::ColorF(0, 0.0f));
            const D2D1_POINT_2F center{c.width / 2, 70};
            c.g.target->FillEllipse(D2D1::Ellipse(center, 47, 47), c.Brush(Colours::Surface, .88f));
            audioOrb(center, 35);
            if ((p.voiceLoading || p.inputPreparing || p.transcribing || p.replyPreparing || p.thinking)
                && !p.paused && !p.speaking && !p.listening && !p.hearing)
                for (int i = 0; i < 12; ++i)
                {
                    const float angle = (i / 12.0f + p.animation) * 6.2831853f;
                    c.g.target->FillEllipse(D2D1::Ellipse({center.x + std::cos(angle) * 44, center.y + std::sin(angle) * 44}, 2, 2),
                        c.Brush(Colours::Accent, .2f + i / 15.0f));
                }
            const auto label = p.paused ? L"已暂停" : p.speaking ? L"小棉正在说话" : p.hearing ? L"正在听你说"
                : p.listening ? L"正在收音" : p.voiceLoading && p.voiceNeedsStart ? L"语音启动中" : p.voiceNeedsStart ? L"语音待启动"
                : p.thinking ? L"小棉正在想" : p.replyPreparing ? L"正在准备语音" : p.keyboardInput ? L"键盘输入中"
                : p.inputFailed ? L"收音不可用" : p.inputPreparing ? L"正在准备收音" : p.transcribing ? L"正在转写" : L"等待接话";
            c.Round({16, 126, c.width - 16, 186}, 18, Colours::Surface, 0, .94f);
            c.Text(label, {20, 129, c.width - 20, 158}, 16, activityColor, true, true);
            if (!p.status.empty())
            {
                c.Text(p.title, {20, 2, c.width - 20, 21}, 10, Colours::Muted, false, true);
                c.Text(p.status, {20, 156, c.width - 20, 183}, 10, Colours::Muted, false, true, true);
            }
            else c.Text(p.title, {20, 160, c.width - 20, 181}, 11, Colours::Muted, false, true);
            for (int i = 0; i < 3; ++i)
            {
                const auto r = D2D1::RectF(12 + i * 74.0f, 198, 80 + i * 74.0f, 230);
                c.Round(r, 16, i == 0 ? Colours::Raised : Colours::Surface, 0, .97f);
                const auto text = i == 0 ? p.voiceNeedsStart ? p.voiceLoading ? L"启动中" : L"启动语音"
                    : p.paused ? L"继续" : L"暂停" : i == 1 ? L"字幕" : L"结束";
                c.Text(text, r, 12, i == 2 ? Colours::Muted : Colours::Text, i == 0, true);
            }
            return;
        }
        const auto frame = D2D1::RectF(.5f, .5f, c.width - .5f, c.height - .5f);
        c.GradientRound(frame, 22, Colours::Surface, Colours::Surface, Colours::Surface);
        c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(frame, 22, 22), c.Brush(Colours::Border), .8f);
        if (view == PracticeView::Compact)
        {
            c.Text(p.title, {24, 14, c.width - 148, 38}, 16, Colours::Text, true);
            c.Text(p.status, {24, 39, c.width - 148, 65}, 11, Colours::Muted);
            if (p.captions) c.Text(p.current.empty() ? L"等待下一句…" : p.current,
                {22, 78, c.width - 22, 120}, 14, Colours::Accent, true, false, true);
            c.Round({22, c.height - 18, c.width - 56, c.height - 15}, 1.5f, Colours::Border);
            if (p.progress > 0) c.Round({22, c.height - 18, 22 + (c.width - 78) * p.progress, c.height - 15}, 1.5f, Colours::Accent);
        }
        else if (view == PracticeView::Setup)
        {
            const float scale = std::clamp((c.height - 110) / (p.advanced ? 470 : 350), .65f, 1.0f);
            const auto y = [&](float value) { return 96 + (value - 96) * scale; };
            c.Text(L"外语练习", {24, 17, c.width - 72, 51}, 22, Colours::Text, true);
            c.Text(L"填空练表达，开口练对话", {24, 53, c.width - 24, 80}, 13, Colours::Muted);
            c.Text(L"学习语言", {24, y(158), c.width - 24, y(180)}, 14, Colours::Text, true);
            c.Text(L"难度", {24, y(242), c.width / 2 - 6, y(264)}, 14, Colours::Text, true);
            c.Text(L"话题", {c.width / 2 + 6, y(242), c.width - 24, y(264)}, 14, Colours::Text, true);
            if (p.advanced) c.Text(p.translation ? L"填空使用键盘作答，答完后可听完整译文" : L"对话输入方式",
                {24, y(346), c.width - 24, y(364)}, 12, Colours::Muted);
        }
        else
        {
            c.Text(p.title, {p.translation ? 32.0f : 20.0f, p.translation ? 20.0f : 10.0f, c.width - (p.translation ? 368 : 148), p.translation ? 54.0f : 42.0f},
                p.translation ? 24.0f : 20.0f, Colours::Text, true);
            c.Text(p.status, {p.translation ? 32.0f : 20.0f, p.translation ? 60.0f : 48.0f, c.width - 32, 92}, 12, Colours::Muted, false, false, true);
            const auto l = ArrangePractice(c.width, c.height, p.translation, std::max<std::size_t>(1, p.blankCount));
            if (p.translation)
            {
                c.Round(l.lesson, 18, Colours::Surface, Colours::Border);
                if (l.wideQuiz)
                {
                    c.Round(l.explanation, 18, Colours::Surface, Colours::Border);
                    c.Text(p.readingMode ? L"朗读反馈" : L"提示与讲解", {l.feedback.left, 122, l.feedback.right, 149}, 16, Colours::Text, true);
                }
                c.Text(p.readingMode ? L"中文意思" : L"中文题目", {l.source.left, l.source.top - 26, l.source.right, l.source.top - 4}, 13, Colours::Muted);
                c.Text(p.readingMode ? L"请朗读这句话" : L"补全译文", {l.question.left, l.question.top - 26, l.question.right, l.question.top - 4}, 13, Colours::Muted);
                c.Line({l.source.left, l.source.bottom + 14}, {l.source.right, l.source.bottom + 14}, Colours::Border, 1);
                if (p.sentenceParts)
                {
                    const float size = l.wideQuiz ? 22.0f : 18.0f;
                    const auto sentence = ArrangePracticeSentence(*p.sentenceParts, l.question, size);
                    for (const auto& run : sentence.runs) c.Text(run.text, run.bounds, size, Colours::Text);
                    for (std::size_t i = 0; i < p.blankCount && i < 3; ++i)
                    {
                        const auto& r = sentence.blanks[i];
                        const bool checked = !p.marks[i].empty();
                        const UINT fill = checked ? p.correct[i] ? Colours::SuccessTint : Colours::DangerTint : Colours::Surface;
                        const UINT border = checked ? p.correct[i] ? Colours::Success : Colours::Danger : Colours::Border;
                        c.Round(Inset(r, -4, -4), 8, fill, border);
                    }
                }
                if (!l.wideQuiz) c.Line({l.feedback.left, l.feedback.top - 8}, {l.feedback.right, l.feedback.top - 8}, Colours::Border, 1);
            }
            else
            {
                if (l.player.bottom > l.player.top)
                {
                    c.Round(l.player, 16, Colours::Surface, Outline);
                }
                c.Round({20, c.height - 202, c.width - 100, c.height - 126}, 12, Colours::Surface, Outline);
            }
        }
    }, view == PracticeView::Voice);
}

void V::PaintPracticeVoice(HDC dc, const RECT& bounds, UINT dpi, const PracticePresentation& presentation) noexcept
{
    PaintPractice(dc, bounds, dpi, PracticeView::Voice, presentation);
}

void V::PaintPracticeButton(const DRAWITEMSTRUCT& item, UINT dpi,
    std::wstring_view text, bool primary, bool danger, ControlIcon icon) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(Colours::Surface));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const UINT fill = disabled ? (primary ? Colours::Selection : Colours::Selection)
            : primary ? (down ? Colours::Pressed : hover ? Colours::Hover : Colours::Accent)
            : danger && hover ? Colours::DangerTint : down ? Colours::Selection : hover ? Colours::Selection : Colours::Surface;
        c.Round(r, 12, fill, !disabled && primary ? Colours::Accent : Colours::Border);
        const UINT ink = disabled ? Colours::DisabledText : primary ? Colours::AccentText : danger ? Colours::Danger : Colours::Text;
        if (icon != ControlIcon::None) ControlSymbol(c, icon, c.width / 2, c.height / 2, ink);
        else c.Text(text, r, c.height >= 42 ? 16.0f : c.height >= 38 ? 15.0f : 13.0f, ink, primary, true);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 3, 3), 6, 6),
                c.Brush(primary ? Colours::AccentText : Colours::Focus), 1);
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
    SetTextColor(dc, RuntimeUiTheme::MutedText);
    DrawTextW(dc, todoPage ? L"要做什么？\n可在下一行补充细节" : L"写下想记住的事…\n第一行会作为列表标题", -1, &r,
        DT_LEFT | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
    RestoreDC(dc, saved);
}

void V::PaintUtilityButton(const DRAWITEMSTRUCT& item, UINT dpi, bool active) noexcept
{
    (void)dpi;
    RuntimeUiTheme::DrawButton(item, RuntimeUiTheme::GetButtonRole(item.hwndItem,
        active ? RuntimeUiTheme::ButtonRole::Segment : RuntimeUiTheme::ButtonRole::Secondary), active);
}

V::ReminderLayout V::ArrangeReminder(float width, float height, float scrollOffset) noexcept
{
    ReminderLayout l;
    l.width = width; l.height = height;
    const bool wide = width >= 700;
    const float header = RuntimeUiTheme::HeaderHeight;
    const float footer = RuntimeUiTheme::FooterHeight + 32.0f;
    l.contentHeight = std::max(header + (wide ? 440.0f : 820.0f) + footer, height);
    const float left = 20, right = std::max(left + 1, width - 20);
    const float listRight = wide ? left + std::clamp(width * .30f, 220.0f, 280.0f) : right;
    const float editorLeft = wide ? listRight + 20 : left;
    const float modeTop = wide ? 88.0f : 430.0f, inputTop = modeTop + 34;
    const float end = l.contentHeight - footer;
    l.header = {0, 0, width, header};
    l.body = {0, header, width, std::max(header, height - footer)};
    l.footerSurface = {0, std::max(header, height - footer), width, height};
    l.title = {left, 14, right - 42, 43}; l.subtitle = {left, 46, right - 42, 70};
    l.close = {right - 30, 18, right, 48};
    l.searchFrame = {left, 88, listRight, 128}; l.search = {left + 12, 97, listRight - 12, 122};
    const float filterWidth = (listRight - left - 12) / 3;
    for (int i = 0; i < 3; ++i)
        l.listFilters[i] = {left + i * (filterWidth + 6), 140,
            left + i * (filterWidth + 6) + filterWidth, 172};
    l.listHint = {left, 178, listRight, 202};
    l.list = {left, 210, listRight, wide ? end - 12 : 414};
    l.listRail = {listRight + 2, l.list.top + 5, listRight + 8, l.list.bottom - 5};
    l.mode = {editorLeft, modeTop, right, modeTop + 26};
    l.inputFrame = {editorLeft, inputTop, right, inputTop + 100};
    l.input = {editorLeft + 12, inputTop + 12, right - 12, inputTop + 88};
    const float presetWidth = (right - editorLeft - 16) / 3;
    for (int i = 0; i < 3; ++i)
        l.presets[i] = {editorLeft + i * (presetWidth + 8), inputTop + 112,
            editorLeft + i * (presetWidth + 8) + presetWidth, inputTop + 150};
    l.dateLabel = {editorLeft, inputTop + 162, right, inputTop + 184};
    l.date = {editorLeft, inputTop + 188, editorLeft + (right - editorLeft) * .54f, inputTop + 226};
    l.presets[3] = {l.date.right + 8, l.date.top, l.date.right + 66, l.date.bottom};
    l.presets[4] = {l.presets[3].right + 6, l.date.top, right, l.date.bottom};
    l.timeLabel = {editorLeft, inputTop + 238, editorLeft + 54, inputTop + 276};
    l.timeFrame = {editorLeft + 60, inputTop + 238, right, inputTop + 276};
    l.timeInput = {l.timeFrame.left + 12, l.timeFrame.top + 9, right - 42, l.timeFrame.bottom - 8};
    l.dropdown = {right - 36, l.timeFrame.top + 3, right - 6, l.timeFrame.bottom - 3};
    l.preview = {editorLeft, inputTop + 284, right, inputTop + 318};
    const float half = (right - editorLeft - 8) / 2;
    l.pin = {editorLeft, inputTop + 330, editorLeft + half, inputTop + 368};
    l.showCard = {editorLeft + half + 8, l.pin.top, right, l.pin.bottom};
    const float footerTop = std::max(header, height - footer);
    l.newButton = {left, footerTop + 12, left + 92, footerTop + 50};
    l.cancel = {left + 100, footerTop + 12, left + 192, footerTop + 50};
    l.create = {std::max(left + 200, right - 190), footerTop + 12, right, footerTop + 50};
    l.reschedule = l.create;
    l.footer = {left, footerTop + 58, right, height - 8};
    for (auto* r : {&l.searchFrame, &l.search, &l.listFilters[0], &l.listFilters[1], &l.listFilters[2],
            &l.listHint, &l.list, &l.listRail, &l.mode, &l.inputFrame, &l.input, &l.dateLabel, &l.date,
            &l.timeLabel, &l.timeFrame, &l.timeInput, &l.dropdown, &l.preview, &l.pin, &l.showCard,
            &l.presets[0], &l.presets[1], &l.presets[2], &l.presets[3], &l.presets[4]})
    { r->top -= scrollOffset; r->bottom -= scrollOffset; }
    return l;
}

namespace
{
UINT LetterPaper(ProductivityKind kind) noexcept
{
    return kind == ProductivityKind::Memo ? Colours::Surface : kind == ProductivityKind::Todo ? Colours::Surface : Colours::Surface;
}
UINT LetterInk(ProductivityKind kind) noexcept
{
    return kind == ProductivityKind::Memo ? Colours::Text : kind == ProductivityKind::Todo ? Colours::Success : Colours::Warning;
}
void PencilStroke(Canvas& c, D2D1_POINT_2F from, D2D1_POINT_2F to, UINT ink, float width = 1.3f, float alpha = 1)
{
    const auto curve = c.Path([&](ID2D1GeometrySink& sink)
    {
        sink.BeginFigure(from, D2D1_FIGURE_BEGIN_HOLLOW);
        sink.AddBezier({{from.x + (to.x - from.x) * .32f, from.y + (to.y - from.y) * .24f + .8f},
            {from.x + (to.x - from.x) * .71f, from.y + (to.y - from.y) * .82f - .7f}, to});
        sink.EndFigure(D2D1_FIGURE_END_OPEN);
    });
    c.g.target->DrawGeometry(curve.Get(), c.Brush(ink, alpha), width, c.g.roundedStroke.Get());
}
void CottonDoodle(Canvas& c, float x, float y, UINT ink, float scale = 1)
{
    const auto old = D2D1::Matrix3x2F::Translation(x, y);
    D2D1_MATRIX_3X2_F previous{}; c.g.target->GetTransform(&previous);
    c.g.target->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale) * old * previous);
    const auto cotton = c.Path([](ID2D1GeometrySink& sink)
    {
        sink.BeginFigure({4, 17}, D2D1_FIGURE_BEGIN_FILLED);
        sink.AddBezier({{-4, 15}, {-2, 6}, {5, 6}});
        sink.AddBezier({{5, -3}, {17, -3}, {17, 5}});
        sink.AddBezier({{27, 2}, {28, 15}, {20, 17}});
        sink.AddBezier({{17, 23}, {7, 23}, {4, 17}});
        sink.EndFigure(D2D1_FIGURE_END_CLOSED);
    });
    c.g.target->FillGeometry(cotton.Get(), c.Brush(Colours::Surface, .64f));
    c.g.target->DrawGeometry(cotton.Get(), c.Brush(ink, .75f), 1.2f, c.g.roundedStroke.Get());
    PencilStroke(c, {12, 20}, {12, 31}, ink);
    PencilStroke(c, {12, 29}, {4, 25}, ink);
    PencilStroke(c, {12, 27}, {21, 23}, ink);
    c.g.target->SetTransform(previous);
}
void LetterSurface(Canvas& c, const V::ProductivityCardLayout& l, D2D1_POINT_2F origin = {})
{
    const UINT paper = LetterPaper(l.kind);
    c.g.target->Clear(Color(paper));
    c.g.target->SetTransform(D2D1::Matrix3x2F::Translation(-origin.x, -origin.y));
    c.Round({.5f, .5f, l.width - .5f, l.height - .5f}, 8, paper, Colours::Border);
    // Deterministic paper fibres at the margins; editable text stays crisp.
    for (int i = 0; i < 37; ++i)
    {
        const float x = i % 2 ? l.width - 8 - static_cast<float>(i % 13) : 5 + static_cast<float>(i % 15);
        const float y = 16 + static_cast<float>((i * 47) % std::max(1, static_cast<int>(l.height - 26)));
        c.Line({x, y}, {x + 1.8f, y + .35f}, Colours::Warning, .55f, .18f);
    }
    if (!l.compact)
    {
        const auto tape = c.Path([&](ID2D1GeometrySink& sink)
        {
            const float x = l.width * .50f;
            sink.BeginFigure({x - 31, 3}, D2D1_FIGURE_BEGIN_FILLED);
            sink.AddLine({x + 35, 1}); sink.AddLine({x + 31, 18}); sink.AddLine({x - 35, 21});
            sink.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->FillGeometry(tape.Get(), c.Brush(l.kind == ProductivityKind::Todo ? Colours::SuccessTint : Colours::WarningTint, .72f));
        for (int i = 0; i < 8; ++i) c.Line({l.width * .50f - 28 + i * 8.0f, 5}, {l.width * .50f - 31 + i * 8.0f, 17}, Colours::Surface, .55f, .4f);
        const auto fold = c.Path([&](ID2D1GeometrySink& sink)
        {
            sink.BeginFigure({l.width - 22, l.height - 2}, D2D1_FIGURE_BEGIN_FILLED);
            sink.AddLine({l.width - 2, l.height - 22}); sink.AddLine({l.width - 2, l.height - 2});
            sink.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->FillGeometry(fold.Get(), c.Brush(Colours::WarningTint, .65f));
        PencilStroke(c, {l.width - 23, l.height - 2}, {l.width - 2, l.height - 23}, Colours::Warning, .75f, .5f);
    }
    c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
}
}

COLORREF V::ProductivityPaperColor(ProductivityKind kind) noexcept
{
    const auto rgb = LetterPaper(kind);
    return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
}
COLORREF V::ProductivityWritingColor(ProductivityKind kind, bool completed) noexcept
{
    if (completed) return RuntimeUiTheme::Success;
    return kind == ProductivityKind::Reminder ? RuntimeUiTheme::Warning : RuntimeUiTheme::Text;
}
HFONT V::ProductivityHandwritingFont(UINT dpi, int size) noexcept
{
    try
    {
        return CreateFontW(-MulDiv(size, dpi, 96), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, Canvas::Resources().noteFont);
    }
    catch (...) { return nullptr; }
}

V::ProductivityCardLayout V::ArrangeProductivityCard(float width, float height, bool desktop,
    bool compact, bool reminderCapture, float offset) noexcept
{
    ProductivityCardLayout l; l.width = width; l.height = height; l.desktop = desktop; l.compact = compact;
    l.contentHeight = compact ? height : std::max(height, desktop ? 248.0f : 384.0f);
    if (desktop)
    {
        const float footer = height - 40;
        l.paper = {1, 1, width - 1, height - 1};
        l.close = {width - 34, 10, width - 10, 34};
        l.fold = {width - 64, 10, width - 40, 34};
        l.body = {16, 46, width - 20, footer - 34};
        l.meta = {16, footer - 28, width - 16, footer - 8};
        l.bubble = {12, footer - 34, width - 12, footer - 4};
        l.primary = {14, footer, 94, footer + 28};
        l.secondary = {104, footer, 180, footer + 28};
        l.manage = {150, footer, 186, footer + 28};
        l.more = {width - 42, footer, width - 14, footer + 28};
        for (int i = 0; i < 3; ++i)
        {
            const float x = 14 + i * 50.0f;
            l.auxiliary[i] = {x, footer - 38, x + 36, footer - 2};
            l.presets[i] = {14 + i * 78.0f, footer - 38, 86 + i * 78.0f, footer - 10};
        }
        return l;
    }
    l.bubble = {62, 6, width - 16, 100};
    l.avatar = {7, 24, 55, 72};
    l.sayingArea = {78, 39, width - 38, 90};
    l.paper = desktop ? D2D1::RectF(8, 8, width - 16, compact ? height - 8 : 126)
        : D2D1::RectF(54, 126, width - 18, 232);
    l.body = {l.paper.left + 14, l.paper.top + (desktop ? 36 : 16), l.paper.right - 14, l.paper.bottom - 14};
    const float metaTop = l.paper.bottom + (reminderCapture ? 40 : 7);
    l.meta = {l.paper.left + 25, metaTop, l.paper.right - 25, metaTop + 22};
    l.previous = {l.paper.left, metaTop, l.paper.left + 24, metaTop + 22};
    l.next = {l.paper.right - 24, metaTop, l.paper.right, metaTop + 22};
    const float dockTop = l.paper.bottom + (reminderCapture ? 67 : 38);
    const float dockLeft = desktop ? 20.0f : 61.0f;
    l.primary = {dockLeft, dockTop, dockLeft + 40, dockTop + 40};
    l.secondary = {dockLeft + 56, dockTop, dockLeft + 96, dockTop + 40};
    l.more = {dockLeft + 112, dockTop, dockLeft + 152, dockTop + 40};
    l.manage = {dockLeft + 168, dockTop, dockLeft + 208, dockTop + 40};
    l.close = desktop ? D2D1::RectF(width - 43, 13, width - 19, 37) : D2D1::RectF(width - 40, 12, width - 16, 36);
    l.fold = {width - 74, 13, width - 50, 37};
    if (compact) l.paper.right = width - 82;
    if (desktop) l.bubble = {14, 213, width - 16, 246};
    for (int i = 0; i < 3; ++i)
    {
        l.tabs[i] = {5, 132 + i * 46.0f, 39, 166 + i * 46.0f};
        const float x = l.paper.left + 12 + i * (desktop ? 70.0f : 78.0f);
        l.presets[i] = {x, l.paper.bottom + 5, x + 64, l.paper.bottom + 35};
        const float actionX = dockLeft + 16 + i * 56;
        const float extraTop = desktop && reminderCapture ? l.paper.bottom + 6 : dockTop + 47;
        l.auxiliary[i] = {actionX, extraTop, actionX + 36, extraTop + 36};
    }
    for (auto* r : {&l.close, &l.fold, &l.bubble, &l.avatar, &l.sayingArea, &l.meta, &l.previous, &l.next, &l.paper, &l.body,
        &l.primary, &l.secondary, &l.manage, &l.more, &l.tabs[0], &l.tabs[1], &l.tabs[2], &l.auxiliary[0], &l.auxiliary[1], &l.auxiliary[2],
        &l.presets[0], &l.presets[1], &l.presets[2]}) { r->top -= offset; r->bottom -= offset; }
    return l;
}

void V::ShapeProductivityComponents(HWND window, UINT dpi, const ProductivityCardLayout& l) noexcept
{
    if (!window || l.width <= 0 || l.height <= 0) return;
    const auto pixels = [dpi](D2D1_RECT_F r) { return V::Pixels(r, dpi); };
    HRGN region = CreateRectRgn(0, 0, 0, 0);
    const auto add = [&](D2D1_RECT_F bounds, bool circle, int radius)
    {
        const auto r = pixels(bounds);
        HRGN part = circle ? CreateEllipticRgn(r.left, r.top, r.right + 1, r.bottom + 1)
            : CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, MulDiv(radius * 2, dpi, 96), MulDiv(radius * 2, dpi, 96));
        if (part) { CombineRgn(region, region, part, RGN_OR); DeleteObject(part); }
    };
    add(l.paper, false, 10);
    if (!l.desktop) { add(l.bubble, false, 18); add(l.avatar, true, 0); }
    else if (l.error && !l.compact) add(l.bubble, false, 10);
    if (!l.compact) add(l.meta, false, 4);
    struct ButtonRegions { HWND parent; HRGN region; } buttons{window, region};
    EnumChildWindows(window, [](HWND child, LPARAM data) -> BOOL
    {
        auto& owner = *reinterpret_cast<ButtonRegions*>(data);
        if (!(GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE)) return TRUE;
        wchar_t name[32]{}; GetClassNameW(child, name, 32);
        if (std::wstring_view(name) != L"Button") return TRUE;
        RECT r{}; GetWindowRect(child, &r); MapWindowPoints(nullptr, owner.parent, reinterpret_cast<POINT*>(&r), 2);
        const int round = std::min(r.right - r.left, r.bottom - r.top);
        HRGN part = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, round, round);
        if (part) { CombineRgn(owner.region, owner.region, part, RGN_OR); DeleteObject(part); }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&buttons));
    HRGN previous = CreateRectRgn(0, 0, 0, 0);
    const bool same = GetWindowRgn(window, previous) != ERROR && EqualRgn(previous, region);
    DeleteObject(previous);
    if (same || !SetWindowRgn(window, region, TRUE)) DeleteObject(region);
}

void V::PaintProductivityCard(HDC dc, const RECT& bounds, UINT dpi, const ProductivityCardLayout& l) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(Colours::Surface));
        const UINT ink = LetterInk(l.kind);
        if (!l.desktop)
        {
            c.Round(l.bubble, 18, Colours::Surface, Colours::Border);
            c.g.target->DrawBitmap(c.g.FocusAvatar(), l.avatar, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            c.Text(L"小棉", {l.sayingArea.left, l.bubble.top + 8, l.sayingArea.right, l.bubble.top + 31}, 13, ink, true);
            c.Text(l.saying, l.sayingArea, 14, l.error ? Colours::Danger : Colours::Text, false, false, true);
        }
        c.Round(l.paper, 10, LetterPaper(l.kind), l.capture ? Colours::Warning : Colours::Border);
        if (l.compact)
        {
            if (l.desktop) c.Text(l.compactText, {16, 36, l.width - 16, 58}, 13, Colours::Text);
            else c.Text(l.compactText, Inset(l.paper, 10, 4), 13, Colours::Text);
            return;
        }
        if (l.desktop)
        {
            c.Text(l.kind == ProductivityKind::Memo ? L"便签" : l.kind == ProductivityKind::Todo ? L"待办" : L"提醒", {16, 10, l.width - 140, 34}, 12, ink, true);
            c.Line({14, 40}, {l.width - 14, 40}, Colours::Border, .6f, .5f);
            if (l.error)
            {
                c.Round(l.bubble, 6, Colours::DangerTint, Colours::DangerTint);
                c.Text(l.saying, Inset(l.bubble, 6, 3), 11, Colours::Danger, false, false, true);
            }
            else if (!l.reverse && !(l.capture && l.kind == ProductivityKind::Reminder))
                c.Text(l.metaText, l.meta, 11, Colours::Muted);
            return;
        }
        const auto tape = c.Path([&](ID2D1GeometrySink& sink)
        {
            const float x = (l.paper.left + l.paper.right) / 2;
            sink.BeginFigure({x - 23, l.paper.top - 1}, D2D1_FIGURE_BEGIN_FILLED);
            sink.AddLine({x + 25, l.paper.top - 2}); sink.AddLine({x + 23, l.paper.top + 8}); sink.AddLine({x - 25, l.paper.top + 9});
            sink.EndFigure(D2D1_FIGURE_END_CLOSED);
        });
        c.g.target->FillGeometry(tape.Get(), c.Brush(Colours::WarningTint, .65f));
        if (l.desktop && l.error)
        {
            c.Round(l.bubble, 10, Colours::DangerTint, Colours::DangerTint);
            c.Text(l.saying, Inset(l.bubble, 7, 5), 11, Colours::Danger, false, false, true);
        }
        else c.Text(l.metaText, l.meta, 11, Colours::Muted, false, true);
        if (l.completed && !l.capture)
        {
            c.g.target->FillEllipse(D2D1::Ellipse({l.paper.right - 13, l.paper.top + 13}, 8, 8), c.Brush(Colours::Success));
            c.Line({l.paper.right - 17, l.paper.top + 13}, {l.paper.right - 14, l.paper.top + 16}, Colours::Surface, 1.3f);
            c.Line({l.paper.right - 14, l.paper.top + 16}, {l.paper.right - 9, l.paper.top + 10}, Colours::Surface, 1.3f);
        }
    });
}

void V::PaintProductivityButton(const DRAWITEMSTRUCT& item, UINT dpi, const ProductivityCardLayout& l,
    ProductivityButtonRole role, bool active) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(Colours::Surface));
        const bool disabled = item.itemState & ODS_DISABLED, down = item.itemState & ODS_SELECTED;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        const bool primary = role == ProductivityButtonRole::Primary;
        const UINT ink = disabled ? Colours::DisabledText : primary ? Colours::AccentText : LetterInk(l.kind);
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        c.Round(r, RuntimeUiTheme::ControlRadius,
            disabled ? Colours::Disabled : primary ? down ? Colours::Pressed : hover ? Colours::Hover : Colours::Accent
                : active ? Colours::Selection : down || hover ? Colours::Raised : Colours::Surface,
            primary ? Colours::Accent : active ? Colours::Focus : Colours::Border);
        wchar_t value[64]{}; GetWindowTextW(item.hwndItem, value, 64); const std::wstring_view text(value);
        const float x = c.width / 2, y = c.height / 2;
        if (l.desktop && (role == ProductivityButtonRole::Primary || (role == ProductivityButtonRole::Secondary && l.capture)))
            c.Text(text, r, 12, ink, primary, true);
        else if (role == ProductivityButtonRole::Close)
        { c.Line({x-4,y-4},{x+4,y+4},ink,1.3f); c.Line({x+4,y-4},{x-4,y+4},ink,1.3f); }
        else if (role == ProductivityButtonRole::Pin) ControlSymbol(c, ControlIcon::Pin, x, y, active ? Colours::Focus : ink);
        else if (role == ProductivityButtonRole::More)
            for (int i = -1; i <= 1; ++i) c.g.target->FillEllipse(D2D1::Ellipse({x+i*6.0f,y},1.3f,1.3f),c.Brush(ink));
        else if (role == ProductivityButtonRole::Fold) ControlSymbol(c, text == L"展开" ? ControlIcon::Expand : ControlIcon::Collapse, x, y, ink);
        else if (role == ProductivityButtonRole::Bookmark)
        {
            const int icon = text == L"记一下" ? 0 : text == L"一起做" ? 1 : 3;
            Icon(c, icon, (c.width - 19) / 2, (c.height - 19) / 2, ink, .79f);
        }
        else if (role == ProductivityButtonRole::Manage) ControlSymbol(c, ControlIcon::Notebook, x, y, ink);
        else if (role == ProductivityButtonRole::Page || role == ProductivityButtonRole::Secondary)
        {
            const auto icon = text == L"知道了" ? ControlIcon::Check : role == ProductivityButtonRole::Page
                ? text == L"下一项" ? ControlIcon::Next : ControlIcon::Previous
                : text.find(L"桌面") != std::wstring_view::npos ? ControlIcon::Pin
                : text.find(L"修改") != std::wstring_view::npos || text == L"改一下" ? ControlIcon::Edit
                : text.find(L"提醒") != std::wstring_view::npos ? ControlIcon::Bell : ControlIcon::Next;
            ControlSymbol(c, icon, x, y, ink);
        }
        else if (role == ProductivityButtonRole::Preset)
            c.Text(text.starts_with(L"10") ? L"10分" : text.starts_with(L"30") ? L"30分" : L"1时",r,12,ink,active,true);
        else if (role == ProductivityButtonRole::BackAction)
        {
            const auto icon = text.find(L"桌面") != std::wstring_view::npos ? ControlIcon::Pin
                : text.find(L"清空") != std::wstring_view::npos || text.find(L"取消") != std::wstring_view::npos ? ControlIcon::Trash
                : text.find(L"时间") != std::wstring_view::npos || text.find(L"明天") != std::wstring_view::npos || text.find(L"提醒") != std::wstring_view::npos ? ControlIcon::Bell
                : text.find(L"待办") != std::wstring_view::npos ? ControlIcon::Task : text.find(L"新") != std::wstring_view::npos ? ControlIcon::Plus : ControlIcon::Edit;
            ControlSymbol(c, icon, x, y, ink);
        }
        else
        {
            if (text.find(L"恢复") != std::wstring_view::npos) ControlSymbol(c, ControlIcon::Undo, x, y, ink);
            else if (!l.capture && l.kind == ProductivityKind::Memo && !l.desktop) ControlSymbol(c, ControlIcon::Plus, x, y, ink);
            else if (!l.capture && l.kind == ProductivityKind::Memo && l.desktop) ControlSymbol(c, ControlIcon::Edit, x, y, ink);
            else if (!l.capture && l.kind == ProductivityKind::Reminder) c.Text(L"10",r,14,ink,true,true);
            else { c.Line({x-7,y},{x-2,y+5},ink,2); c.Line({x-2,y+5},{x+7,y-6},ink,2); }
        }
        if (item.itemState & ODS_FOCUS) c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r,2,2),std::min(c.width,c.height)/2,std::min(c.width,c.height)/2),c.Brush(ink),1);
    });
}

namespace
{
V::MemoLayout ReminderPaper(const V::ReminderLayout& l)
{
    V::MemoLayout paper;
    paper.width = l.width; paper.height = l.height;
    paper.header = l.header; paper.body = l.body; paper.footerSurface = l.footerSurface;
    return paper;
}
}

void V::PaintReminder(HDC dc, const RECT& bounds, UINT dpi, const ReminderLayout& l,
    std::wstring_view status, bool error, bool inputFocused, bool timeFocused) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        Paper(c, ReminderPaper(l));
        NotebookHeading(c, l.title, l.subtitle, L"提醒", l.subtitleText);
        c.g.target->PushAxisAlignedClip(l.body, D2D1_ANTIALIAS_MODE_ALIASED);
        c.Round(l.searchFrame, 9, Colours::Field, Colours::Border);
        c.Text(l.listHintText, l.listHint, 12, Colours::Muted);
        c.Text(l.modeText, l.mode, 14, Ink, true);
        c.Text(L"提醒日期", l.dateLabel, 12, Colours::Muted);
        c.Text(L"时间", l.timeLabel, 12, Colours::Muted);
        c.Text(l.previewText, l.preview, 12, Colours::Accent);
        c.Round(l.inputFrame, 10, Colours::Field, inputFocused ? Colours::Focus : Colours::Border);
        c.Round(l.timeFrame, 9, Colours::Field, timeFocused ? Colours::Focus : Colours::Border);
        c.g.target->PopAxisAlignedClip();
        c.Text(status.empty() ? L"Enter 保存 · Ctrl+N 新建 · Ctrl+F 搜索" : status, l.footer, StatusFontSize,
            error ? Colours::Danger : Colours::Muted, false, false, true);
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
        if (dropdown) c.g.target->Clear(Color(Colours::Surface));
        else Paper(c, ReminderPaper(l), ControlOrigin(item.hwndItem, dpi));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = !disabled && GetPropW(item.hwndItem, L"AIFriends.F1.Hover");
        const bool primary = button == ReminderButton::Create || button == ReminderButton::Reschedule;
        const bool preset = button >= ReminderButton::TenMinutes && button <= ReminderButton::Tomorrow;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const UINT ink = disabled ? Colours::DisabledText : primary ? Colours::AccentText
            : button == ReminderButton::Cancel ? Colours::Danger : active ? Colours::Accent : Colours::Text;
        if (dropdown)
        {
            if (hover || down) c.Round(r, 7, Colours::Selection);
            const float x = c.width / 2, y = c.height / 2;
            c.Line({x - 5, y - 2}, {x, y + 3}, Colours::Muted);
            c.Line({x, y + 3}, {x + 5, y - 2}, Colours::Muted);
        }
        else
        {
            if (primary) c.Round(r, 9, disabled ? Colours::Disabled : down ? Colours::Pressed : hover ? Colours::Hover : Colours::Accent);
            else c.Round(r, 8, active || (!disabled && (hover || down)) ? Colours::Selection : Colours::Surface,
                active ? Colours::Focus : Colours::Border);
            constexpr const wchar_t* labels[]{L"", L"创建提醒", L"保存修改", L"取消提醒",
                L"10分钟后", L"30分钟后", L"1小时后", L"今天", L"明天"};
            const int index = static_cast<int>(button);
            c.Text(labels[index], r, preset ? 13.0f : 14.0f, ink, primary || button == ReminderButton::Reschedule, true);
        }
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 7, 7), c.Brush(primary ? Colours::AccentText : Colours::Focus), 1);
    });
}

void V::PaintReminderRow(const DRAWITEMSTRUCT& item, UINT dpi, const ReminderLayout& l,
    std::wstring_view text, std::wstring_view due) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        Paper(c, ReminderPaper(l), ControlOrigin(item.hwndItem, dpi, item.rcItem));
        const auto r = D2D1::RectF(1, 3, c.width - 1, c.height - 3);
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        c.Round(r, 9, selected ? Colours::Selection : Colours::Surface, selected ? Colours::Focus : Colours::Border);
        c.Text(text, {14, 8, c.width - 14, 32}, 15, Colours::Text, true);
        c.Text(due, {14, 32, c.width - 14, 52}, 12, Colours::Muted);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 8, 8), c.Brush(Colours::Accent), 1);
    });
}

void V::PaintReminderTimePicker(HDC dc, const RECT& bounds, UINT dpi) noexcept
{
    Render(dc, bounds, dpi, [](Canvas& c)
    {
        c.g.target->Clear(Color(Colours::Background));
        c.Round({.5f, .5f, c.width - .5f, c.height - .5f}, 14, Colours::Background, Outline);
        c.Text(L"时", {16, 8, 88, 29}, 12, Colours::Muted, false, true);
        c.Text(L"分", {108, 8, 180, 29}, 12, Colours::Muted, false, true);
        c.Round({13, 30, 91, 175}, 9, Colours::Surface, Outline);
        c.Round({105, 30, 183, 175}, 9, Colours::Surface, Outline);
        c.Text(L":", {91, 87, 105, 115}, 17, Colours::Muted, false, true);
    });
}

void V::PaintReminderDate(HDC dc, const RECT& bounds, UINT dpi, const SYSTEMTIME& date, bool focused) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(Colours::Background));
        c.Round({1, 1, c.width - 1, c.height - 1}, 8, Colours::Field, focused ? Colours::Focus : Colours::Border);
        wchar_t text[32]{}; swprintf_s(text, L"%u年%u月%u日", date.wYear, date.wMonth, date.wDay);
        c.Text(text, {10, 1, c.width - 22, c.height - 1}, 13, Ink, false, false);
        const float x = c.width - 15, y = c.height / 2;
        c.Line({x - 4, y - 2}, {x, y + 2}, Colours::Muted);
        c.Line({x, y + 2}, {x + 4, y - 2}, Colours::Muted);
    });
}

void V::PaintReminderTimePickerItem(const DRAWITEMSTRUCT& item, UINT dpi, int value) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(Colours::Surface));
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        if (selected) c.Round(r, 7, Colours::Selection);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, 7, 7), c.Brush(Colours::Focus), .8f);
        wchar_t text[4]{}; swprintf_s(text, L"%02d", value);
        c.Text(text, r, 15, selected ? Colours::Accent : Colours::Muted, selected, true);
    });
}

void V::PaintReminderTimePickerConfirm(const DRAWITEMSTRUCT& item, UINT dpi) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(Colours::Background));
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        c.Round(r, 9, down ? Colours::Pressed : hover ? Colours::Hover : Colours::Accent);
        c.Text(L"确定", r, 15, Colours::AccentText, true, true);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 7, 7), c.Brush(Colours::Accent), .8f);
    });
}

void V::PaintReminderToast(HDC dc, const RECT& bounds, UINT dpi, std::wstring_view text,
    std::wstring_view due) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        ProductivityCardLayout letter; letter.width = c.width; letter.height = c.height;
        letter.kind = ProductivityKind::Reminder; letter.desktop = true;
        LetterSurface(c, letter);
        c.g.target->SetTransform(D2D1::Matrix3x2F::Rotation(-5, {35, 33}));
        c.g.target->DrawBitmap(c.g.FocusAvatar(), {14, 10, 57, 53}, 1, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
        c.Text(L"小棉来敲敲你啦", {68, 11, c.width - 42, 37}, 19, Colours::Danger, false, false, false, true);
        c.Text(due, {71, 38, c.width - 44, 58}, 12, Colours::Muted, false, false, false, true);
        PencilStroke(c, {22, 64}, {c.width - 24, 63}, Colours::Muted, .8f, .25f);
        c.Text(text, {24, 73, c.width - 24, c.height - 76}, 17, Colours::Muted, false, false, true, true);
        const float x = c.width - 26, y = 25;
        PencilStroke(c, {x - 4, y - 4}, {x + 4, y + 4}, Colours::Muted);
        PencilStroke(c, {x + 4, y - 4}, {x - 4, y + 4}, Colours::Muted);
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
        c.Text(title, l.title, 20.0f, Colours::Text, true);
        c.Text(time, l.time, 24.0f, state == FocusSessionState::Completed ? Colours::Success : Colours::Text, true);
        c.Text(state == FocusSessionState::Paused ? L"慢慢来，我在这里 ♡"
            : state == FocusSessionState::Completed ? L"辛苦啦，休息一下 ♡" : L"和更好的自己相遇 ♡",
            l.subtitle, 15.0f, Colours::Muted);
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
        const UINT ink = disabled ? Colours::DisabledText : Colours::Accent;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 2);
        if (button == FocusButton::Close || button == FocusButton::Compact)
        {
            if (down || hover) c.Round(r, 12, Colours::Raised);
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
            c.Round({r.left, r.top + 2, r.right, r.bottom + 2}, 20, Colours::Shadow, 0, .18f);
            c.GradientRound(r, 20, Colours::Surface, !disabled && (down || hover) ? Colours::Raised : Colours::Surface, Colours::Surface);
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, 20, 20), c.Brush(Colours::Border), .8f);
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
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 3, 3), 12, 12), c.Brush(Colours::Success), .8f);
    });
}

void V::PaintFocusOrb(HDC dc, const RECT& bounds, UINT dpi, FocusSessionState state,
    int remainingSeconds, bool focused) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        // The native circular region clips this fill. Cover its entire edge so
        // a shape switch cannot leave old bar pixels behind the antialiasing.
        c.g.target->Clear(Color(Colours::Surface));
        const auto center = D2D1::Point2F(c.width / 2.0f, c.height / 2.0f);
        const float radius = std::max(1.0f, std::min(c.width, c.height) / 2.0f - 1.0f);
        const auto surface = c.Gradient({0, 0}, {c.width, c.height}, Colours::Surface, Colours::Surface, Colours::Surface);
        c.g.target->FillEllipse(D2D1::Ellipse(center, radius, radius), surface.Get());
        c.g.target->DrawEllipse(D2D1::Ellipse(center, radius, radius), c.Brush(Colours::SuccessTint), .9f);
        const float trackRadius = std::max(1.0f, radius - 4.0f);
        const auto track = D2D1::Ellipse(center, trackRadius, trackRadius);
        c.g.target->DrawEllipse(track, c.Brush(Colours::Border), 2.5f);
        constexpr float totalSeconds = static_cast<float>(
            std::chrono::duration_cast<std::chrono::seconds>(FocusSession::Duration).count());
        const float remaining = std::clamp(static_cast<float>(remainingSeconds) / totalSeconds, 0.0f, 1.0f);
        const UINT ink = state == FocusSessionState::Paused ? Colours::DisabledText : Colours::Success;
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
        c.Text(time, {6, center.y - 18, c.width - 6, center.y + 5}, 16.0f, Colours::Accent, true, true);
        c.Text(state == FocusSessionState::Running ? L"专注" : state == FocusSessionState::Paused ? L"暂停"
            : state == FocusSessionState::Completed ? L"完成" : L"待开始",
            {8, center.y + 5, c.width - 8, center.y + 21}, 10.5f, Colours::Muted, false, true);
        if (focused)
            c.g.target->DrawEllipse(D2D1::Ellipse(center, radius - 1.5f, radius - 1.5f), c.Brush(Colours::Success, .6f), .8f);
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

void V::Shadow::Update(HWND tool, UINT dpi, bool, float radiusDip) noexcept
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
        HRGN silhouette = CreateRoundRectRgn(0, 0, client.right, client.bottom, diameter, diameter);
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

void V::Shadow::UpdateArc(HWND tool, UINT dpi) noexcept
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
    const int width = rectangle.right - rectangle.left;
    const int height = rectangle.bottom - rectangle.top;
    if (width <= 0 || height <= 0) return;
    POINT position{rectangle.left, rectangle.top};
    if (width_ != width || height_ != height || dpi_ != dpi || radius_ != -1.0f)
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
        HBITMAP bitmap = dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
        if (!dc || !bitmap || !bits)
        {
            if (bitmap) DeleteObject(bitmap);
            if (dc) DeleteDC(dc);
            return;
        }
        const HGDIOBJ previous = SelectObject(dc, bitmap);
        auto* pixels = static_cast<std::uint32_t*>(bits);
        std::fill_n(pixels, static_cast<std::size_t>(width) * height, 0);
        const float unit = std::min(width / static_cast<float>(V::ArcMenuWidth),
            height / static_cast<float>(V::ArcMenuHeight));
        const float radius = 25.0f * unit;
        for (int sample = 0; sample <= 180; ++sample)
        {
            const float t = sample / 180.0f;
            const float x = (48.0f + 140.0f * std::sin(3.14159265f * t)) * unit;
            const float y = (42.0f + 398.0f * t) * unit;
            for (int py = std::max(0, static_cast<int>(y - radius)); py < std::min(height, static_cast<int>(y + radius + 1)); ++py)
                for (int px = std::max(0, static_cast<int>(x - radius)); px < std::min(width, static_cast<int>(x + radius + 1)); ++px)
                {
                    const float distance = std::hypot(px + .5f - x, py + .5f - y);
                    if (distance >= radius) continue;
                    const int alpha = static_cast<int>(std::lround(50.0f * (1.0f - distance / radius)));
                    auto& pixel = pixels[static_cast<std::size_t>(py) * width + px];
                    if (alpha <= static_cast<int>(pixel >> 24)) continue;
                    pixel = (static_cast<std::uint32_t>(alpha) << 24)
                        | (static_cast<std::uint32_t>(236 * alpha / 255) << 16)
                        | (static_cast<std::uint32_t>(250 * alpha / 255) << 8)
                        | static_cast<std::uint32_t>(251 * alpha / 255);
                }
        }
        SIZE size{width, height};
        POINT source{};
        BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
        const bool published = UpdateLayeredWindow(window_, nullptr, &position, &size,
            dc, &source, 0, &blend, ULW_ALPHA) != FALSE;
        if (published)
        {
            width_ = width; height_ = height; clientWidth_ = width;
            dpi_ = dpi; radius_ = -1.0f;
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
    if (window_)
    {
        SetWindowRgn(window_, nullptr, FALSE);
        MoveWindow(window_, bounds.left, bounds.top,
            std::max(1L, bounds.right - bounds.left), std::max(1L, bounds.bottom - bounds.top), TRUE);
    }
    Refresh();
}
void V::ScrollRail::ClipTo(const RECT& viewport) noexcept
{
    if (!window_) return;
    RECT bounds{}; GetWindowRect(window_, &bounds);
    MapWindowPoints(nullptr, GetParent(window_), reinterpret_cast<POINT*>(&bounds), 2);
    RECT visible{}; IntersectRect(&visible, &bounds, &viewport);
    HRGN region = CreateRectRgn(std::max(0L, visible.left - bounds.left),
        std::max(0L, visible.top - bounds.top),
        std::max(0L, visible.right - bounds.left), std::max(0L, visible.bottom - bounds.top));
    if (region && !SetWindowRgn(window_, region, TRUE)) DeleteObject(region);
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
                if (self->edit_) c.g.target->Clear(Color(Colours::Surface));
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
                c.Round({c.width / 2 - 1, 0, c.width / 2 + 1, c.height}, 1, Colours::Border, 0, .55f);
                c.Round({c.width / 2 - 1.5f, y, c.width / 2 + 1.5f, y + thumb}, 1.5f,
                    self->dragging_ ? Colours::Success : Colours::Disabled);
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
