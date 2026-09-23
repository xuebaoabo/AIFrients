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
constexpr auto Ink = 0x20353B;
constexpr auto Outline = 0xD5E5E7;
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
    c.g.target->Clear(Color(0xEFF8F8));
    c.g.target->SetTransform(D2D1::Matrix3x2F::Translation(-origin.x, -origin.y));
    c.Round({.5f, .5f, layout.width - .5f, layout.height - .5f}, 16, 0xEFF8F8, Outline);
    c.g.target->SetTransform(D2D1::Matrix3x2F::Identity());
}

void FocusSurface(Canvas& c, const V::FocusLayout& l, D2D1_POINT_2F origin = {})
{
    c.g.target->SetTransform(D2D1::Matrix3x2F::Translation(-origin.x, -origin.y));
    const auto r = D2D1::RectF(.5f, .5f, l.width - .5f, l.height - .5f);
    c.GradientRound(r, l.radius, 0xFFFFFC, 0xFBFCF8, 0xF4F7EF);
    c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, l.radius, l.radius), c.Brush(0xD5E5E7), .8f);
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
        c.g.target->FillGeometry(drop.Get(), c.Brush(0xDDF1F2));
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
    else if (index == 13) // language
    {
        c.Text(L"文", {0, 0, 18, 22}, 18, ink);
        c.Text(L"A", {12, 7, 27, 27}, 14, ink, true);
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

void V::ReleaseResources() noexcept { GraphicsState().reset(); }

V::MemoLayout V::ArrangeMemo(float width, float height, bool expanded, int statusLines, float scrollOffset) noexcept
{
    MemoLayout l;
    l.width = width; l.height = height;
    const float statusHeight = statusLines ? statusLines * 18.0f + 8.0f : 0.0f;
    l.contentHeight = std::max(432.0f + (expanded ? 40.0f : 0.0f) + statusHeight, height);
    const float left = 20.0f, right = width - 20.0f;
    const float bottom = l.contentHeight - 20.0f - statusHeight;
    l.title = {left, 17, width - 64, 49};
    l.close = {width - 50, 18, width - 20, 48};
    l.save = {left, bottom - 40, left + (right - left - 10) / 2, bottom};
    l.todo = {l.save.right + 10, bottom - 40, right, bottom};
    l.inputFrame = {left, bottom - 52 - (expanded ? 120.0f : 80.0f), right, bottom - 52};
    l.input = {left + 12, l.inputFrame.top + 12, right - 16, l.inputFrame.bottom - 12};
    l.inputRail = {right - 10, l.inputFrame.top + 8, right - 3, l.inputFrame.bottom - 8};
    const float strip = l.inputFrame.top - 38.0f;
    l.mode = {left, strip, right - 132, strip + 30};
    l.newButton = {right - 120, strip, right - 64, strip + 30};
    l.deleteButton = {right - 56, strip, right, strip + 30};
    l.list = {left, 64, right, strip - 10};
    l.listRail = {right + 4, l.list.top + 5, right + 10, l.list.bottom - 5};
    l.status = {left, bottom + 8, right, bottom + 8 + statusLines * 18.0f};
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
void NotebookHeading(Canvas& c, D2D1_RECT_F title, D2D1_RECT_F,
    std::wstring_view titleText, std::wstring_view)
{
    c.Text(titleText, title, V::TitleFontSize, Ink, true);
}

}

void V::PaintMemo(HDC dc, const RECT& bounds, UINT dpi, const MemoLayout& l, bool inputFocused) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        Paper(c, l);
        NotebookHeading(c, l.title, l.subtitle, l.todoPage ? L"待办" : L"备忘录", {});
        c.Round(l.inputFrame, 10, 0xFFFFFF, inputFocused ? 0x267F8C : 0xD5E5E7);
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
            if (down || hover) c.Round(r, 8, 0xDDF1F2);
            c.Line({9, 9}, {21, 21}, 0x617A80, 1.6f); c.Line({21, 9}, {9, 21}, 0x617A80, 1.6f);
        }
        else if (button == Button::New || button == Button::Delete)
        {
            if (!disabled && (down || hover)) c.Round(r, 7, button == Button::Delete ? 0xF5E8E5 : 0xDDF1F2);
            c.Text(button == Button::New ? L"新建" : L"删除", r, 13,
                disabled ? 0x9AA69C : button == Button::Delete ? 0xA2554A : 0x267F8C, false, true);
        }
        else if (button == Button::Save)
        {
            c.Round(r, 9, disabled ? 0xA9BAAF : down ? 0x1F6D78 : hover ? 0x3599A6 : 0x267F8C);
            c.Text(l.hasSelection ? L"保存修改" : L"保存", r, ButtonFontSize, 0xFFFFFF, true, true);
        }
        else
        {
            c.Round(r, 9, !disabled && (down || hover) ? 0xDDF1F2 : 0xFFFFFF, 0xD5E5E7);
            const wchar_t* label = l.todoPage ? l.selectedCompleted ? L"恢复待办" : L"标记完成" : L"添加到待办";
            c.Text(label, r, ButtonFontSize, disabled ? 0x9AA69C : 0x267F8C, false, true);
        }
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 8, 8), c.Brush(button == Button::Save ? 0xFFFFFF : 0x267F8C), 1);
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
                14, 0x617A80, false, true, true);
        }
        else c.Text(text, {0, 0, c.width, c.height}, label == Label::Mode ? AuxiliaryFontSize : StatusFontSize,
            error ? 0xA2554A : 0x617A80, false, false, label == Label::Status);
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
        c.Round(r, 9, selected ? 0xDDF1F2 : 0xFFFFFF, selected ? 0x9BCCD2 : 0xD5E5E7);
        const auto marker = D2D1::Ellipse(RowMarkerCenter, RowMarkerRadius, RowMarkerRadius);
        if (l.todoPage && done)
        {
            c.g.target->FillEllipse(marker, c.Brush(0x267F8C));
            c.Line({18, 35}, {22, 39}, 0xFFFFFF, 1.7f);
            c.Line({22, 39}, {29, 30}, 0xFFFFFF, 1.7f);
        }
        if (l.todoPage) c.g.target->DrawEllipse(marker, c.Brush(done ? 0x267F8C : 0x97A696), 1.5f);
        const float textLeft = l.todoPage ? 45.0f : 14.0f;
        const float titleTop = summary.empty() ? 21.0f : 10.0f;
        c.Text(title, {textLeft, titleTop, c.width - 65, titleTop + 25}, RowTitleFontSize, done ? 0x879587 : 0x20353B,
            true, false, false, false, done);
        c.Text(time, {c.width - 61, titleTop, c.width - 12, titleTop + 25}, RowTimeFontSize, 0x617A80, false, true);
        c.Text(summary, {textLeft, 36, c.width - 14, 59}, RowSummaryFontSize, 0x617A80);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 8, 8), c.Brush(0x267F8C), 1);
    });
}

void V::PaintMenu(HDC dc, const RECT& bounds, UINT dpi, bool arc) noexcept
{
    Render(dc, bounds, dpi, [arc](Canvas& c)
    {
        if (arc)
        {
            c.g.target->Clear(Color(0xEFF8F8));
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
                    c.Brush(0xA9D6DD, .22f));
            }
            return;
        }
        c.Round({.5f, .5f, c.width - .5f, c.height - .5f}, 18, 0xFFFFFF, Outline);
        c.Text(L"快速入口", {18, 10, c.width - 18, 40}, 17, 0x20353B, true);
        c.Line({16, 44}, {c.width - 16, 44}, 0xEEF0EA, 1);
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
            c.g.target->Clear(Color(0xEFF8F8));
            const auto circle = D2D1::Ellipse({c.width / 2, c.height / 2}, c.width / 2 - 1, c.height / 2 - 1);
            const UINT fill = featured ? down ? 0xC7E9ED : hover ? 0xD6F0F2 : 0xE4F5F6
                : down ? 0xE4F5F6 : hover ? 0xF0FAFA : 0xFFFFFF;
            c.g.target->FillEllipse(circle, c.Brush(fill));
            c.g.target->DrawEllipse(circle, c.Brush(featured ? 0x91CBD1 : 0xD0E9EB), 1);
            const UINT ink = disabled ? 0x96ACAE : 0x267F8C;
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
        c.g.target->Clear(Color(0xFFFFFF));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        const auto r = D2D1::RectF(0, 1, c.width, c.height - 1);
        const bool focused = (item.itemState & ODS_FOCUS) != 0;
        const UINT background = index == 6 ? 0xE8F5F6 : 0xFFFFFF;
        c.Round(r, 10, !disabled && down ? 0xD1EAED : !disabled && (hover || focused) ? 0xE8F5F6 : background);
        constexpr UINT iconColors[]{0xDEAD5A, 0x9299D0, 0xE4A966, 0xE6A475,
            0x81B6AA, 0x81ADD2, 0x74A68A};
        c.Round({7, 5, 39, 37}, 9, disabled ? 0xC7CFC6 : iconColors[index]);
        Icon(c, index == 5 ? 13 : index == 6 ? 14 : index, 12, 11, 0xFFFFFF, .75f);
        const UINT ink = disabled ? 0x9CAEB0 : index == 6 ? 0x267F8C : Ink;
        wchar_t label[32]{};
        GetWindowTextW(item.hwndItem, label, static_cast<int>(std::size(label)));
        c.Text(label, {51, 0, c.width - 14, c.height}, 14, ink, index == 6);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 1, 1), 7, 7), c.Brush(0x267F8C), 1);
    });
}

void V::PaintPractice(HDC dc, const RECT& bounds, UINT dpi, PracticeView view,
    std::wstring_view title, std::wstring_view status, float speechLevel, bool captions) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        const auto frame = D2D1::RectF(.5f, .5f, c.width - .5f, c.height - .5f);
        c.Round(frame, 20, 0xEFF8F8, 0xD5E5E7);
        if (view == PracticeView::Compact)
        {
            c.Text(title, {20, 12, c.width - 138, 36}, 16, 0x20353B, true);
            // Only actual input/output PCM telemetry moves this meter. No simulated listening.
            for (int i = 0; i < 5; ++i)
            {
                const float height = 3 + std::clamp(speechLevel, 0.0f, 1.0f) * (i % 2 ? 17 : 11);
                const float x = 22.0f + static_cast<float>(i) * 4.0f;
                c.Line({x, 53 - height / 2}, {x, 53 + height / 2},
                    speechLevel > 0 ? 0x267F8C : 0xC1CBBD, 2);
            }
            c.Text(status, {48, 40, c.width - 138, 70}, 12, 0x617A80, false, false, true);
        }
        else if (view == PracticeView::Setup)
        {
            const float gap = std::clamp((c.height - 406.0f) / 92.0f, 0.0f, 1.0f);
            const float levelLabel = 148 + 22 * gap;
            const float modeLabel = 199 + 47 * gap;
            c.Text(L"外语练习", {24, 17, c.width - 72, 51}, 22, 0x20353B, true);
            c.Line({24, 64}, {c.width - 24, 64}, 0xD5E5E7, 1);
            c.Text(L"语言", {24, 80, c.width - 24, 101}, 14, 0x20353B, true);
            c.Text(L"难度", {24, levelLabel, c.width / 2 - 6, levelLabel + 21}, 14, 0x20353B, true);
            c.Text(L"话题", {c.width / 2 + 6, levelLabel, c.width - 24, levelLabel + 21}, 14, 0x20353B, true);
            c.Text(L"练习方式", {24, modeLabel, c.width - 24, modeLabel + 21}, 14, 0x20353B, true);
        }
        else
        {
            c.Text(title, {20, 10, c.width - 132, 42}, 16, 0x20353B, true);
            c.Text(status, {20, 48, c.width - 20, 87}, 12, 0x617A80, false, false, true);
            if (captions) c.Round({16, 96, c.width - 16, c.height - 248}, 12, 0xFFFFFF, 0xD5E5E7);
            c.Round({16, c.height - 196, c.width - 92, c.height - 122}, 12, 0xFFFFFF, 0xD5E5E7);
            c.Line({20, c.height - 75}, {c.width - 20, c.height - 75}, 0xD5E5E7, 1);
        }
    });
}

void V::PaintPracticeButton(const DRAWITEMSTRUCT& item, UINT dpi,
    std::wstring_view text, bool primary, bool danger) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(0xEFF8F8));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const UINT fill = disabled ? (primary ? 0xD1EAED : 0xE8F2F3)
            : primary ? (down ? 0x1F6D78 : hover ? 0x3599A6 : 0x267F8C)
            : danger && hover ? 0xF9EDE9 : down ? 0xD1EAED : hover ? 0xE8F2F3 : 0xFFFFFF;
        c.Round(r, 9, fill, !disabled && primary ? 0x267F8C : 0xD5E5E7);
        c.Text(text, r, c.height >= 38 ? 15.0f : 13.0f,
            disabled ? (primary ? 0x617A80 : 0x929D8E) : primary ? 0xFFFFFF : danger ? 0xA14E46 : 0x20353B,
            primary, true);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 3, 3), 6, 6),
                c.Brush(primary ? 0xFFFFFF : 0x267F8C), 1);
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
    SetTextColor(dc, RGB(109, 121, 111));
    DrawTextW(dc, todoPage ? L"待办内容" : L"备忘录内容", -1, &r,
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
    const float inputTop = height - 242;
    l.list = {notebook.list.left, notebook.list.top, notebook.list.right, inputTop - 14};
    l.listRail = {notebook.listRail.left, l.list.top + 5, notebook.listRail.right, l.list.bottom - 5};
    l.inputFrame = {left, inputTop, right, inputTop + 40};
    l.input = {left + 12, inputTop + 10, right - 12, inputTop + 30};
    const float presetWidth = (right - left - 16) / 3;
    for (int i = 0; i < 3; ++i)
    {
        const float x = left + i * (presetWidth + 8);
        l.presets[i] = {x, inputTop + 50, x + presetWidth, inputTop + 82};
    }
    l.presets[3] = {left, inputTop + 90, left + 56, inputTop + 126};
    l.presets[4] = {left + 64, inputTop + 90, left + 120, inputTop + 126};
    l.timeFrame = {left + 130, inputTop + 90, right, inputTop + 126};
    l.timeInput = {l.timeFrame.left + 12, inputTop + 99, right - 42, inputTop + 119};
    l.dropdown = {right - 36, inputTop + 93, right - 6, inputTop + 123};
    const float actionWidth = (right - left - 20) / 3;
    l.create = {left, inputTop + 138, left + actionWidth, inputTop + 178};
    l.reschedule = {l.create.right + 10, l.create.top, l.create.right + 10 + actionWidth, l.create.bottom};
    l.cancel = {l.reschedule.right + 10, l.create.top, right, l.create.bottom};
    l.footer = {left, l.create.bottom + 8, right, height - 16};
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
        NotebookHeading(c, l.title, l.subtitle, L"提醒", {});
        c.Round(l.inputFrame, 10, 0xFFFFFF, inputFocused ? 0x267F8C : 0xD5E5E7);
        c.Round(l.timeFrame, 9, 0xFFFFFF, timeFocused ? 0x267F8C : 0xD5E5E7);
        if (!status.empty()) c.Text(status, l.footer, StatusFontSize,
            error ? 0xA2554A : 0x617A80, false, false, true);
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
        if (dropdown) c.g.target->Clear(Color(0xFFFFFF));
        else Paper(c, ReminderPaper(l), ControlOrigin(item.hwndItem, dpi));
        const bool disabled = (item.itemState & ODS_DISABLED) != 0;
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = !disabled && GetPropW(item.hwndItem, L"AIFriends.F1.Hover");
        const bool primary = button == ReminderButton::Create;
        const bool preset = button >= ReminderButton::TenMinutes && button <= ReminderButton::Tomorrow;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const UINT ink = disabled ? 0x9AA69C : primary ? 0xFFFFFF
            : button == ReminderButton::Cancel ? 0xA2554A : active ? 0x267F8C : 0x20353B;
        if (dropdown)
        {
            if (hover || down) c.Round(r, 7, 0xDDF1F2);
            const float x = c.width / 2, y = c.height / 2;
            c.Line({x - 5, y - 2}, {x, y + 3}, 0x617A80);
            c.Line({x, y + 3}, {x + 5, y - 2}, 0x617A80);
        }
        else
        {
            if (primary) c.Round(r, 9, disabled ? 0xA9BAAF : down ? 0x1F6D78 : hover ? 0x3599A6 : 0x267F8C);
            else c.Round(r, 8, active || (!disabled && (hover || down)) ? 0xDDF1F2 : 0xFFFFFF,
                active ? 0x9BCCD2 : 0xD5E5E7);
            constexpr const wchar_t* labels[]{L"", L"创建提醒", L"改期", L"取消提醒",
                L"10分钟后", L"30分钟后", L"1小时后", L"今天", L"明天"};
            const int index = static_cast<int>(button);
            c.Text(labels[index], r, preset ? 13.0f : 14.0f, ink, primary, true);
        }
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 7, 7), c.Brush(primary ? 0xFFFFFF : 0x267F8C), 1);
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
        c.Round(r, 9, selected ? 0xDDF1F2 : 0xFFFFFF, selected ? 0x9BCCD2 : 0xD5E5E7);
        c.Text(text, {14, 8, c.width - 14, 32}, 15, 0x20353B, true);
        c.Text(due, {14, 32, c.width - 14, 52}, 12, 0x617A80);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 8, 8), c.Brush(0x267F8C), 1);
    });
}

void V::PaintReminderTimePicker(HDC dc, const RECT& bounds, UINT dpi) noexcept
{
    Render(dc, bounds, dpi, [](Canvas& c)
    {
        c.g.target->Clear(Color(0xEFF8F8));
        c.Round({.5f, .5f, c.width - .5f, c.height - .5f}, 14, 0xEFF8F8, Outline);
        c.Text(L"时", {16, 8, 88, 29}, 12, 0x617A80, false, true);
        c.Text(L"分", {108, 8, 180, 29}, 12, 0x617A80, false, true);
        c.Round({13, 30, 91, 175}, 9, 0xFFFFFF, Outline);
        c.Round({105, 30, 183, 175}, 9, 0xFFFFFF, Outline);
        c.Text(L":", {91, 87, 105, 115}, 17, 0x617A80, false, true);
    });
}

void V::PaintReminderTimePickerItem(const DRAWITEMSTRUCT& item, UINT dpi, int value) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(0xFFFFFF));
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        if (selected) c.Round(r, 7, 0xDDF1F2);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(r, 7, 7), c.Brush(0x9BCCD2), .8f);
        wchar_t text[4]{}; swprintf_s(text, L"%02d", value);
        c.Text(text, r, 15, selected ? 0x267F8C : 0x617A80, selected, true);
    });
}

void V::PaintReminderTimePickerConfirm(const DRAWITEMSTRUCT& item, UINT dpi) noexcept
{
    Render(item.hDC, item.rcItem, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(0xEFF8F8));
        const auto r = D2D1::RectF(1, 1, c.width - 1, c.height - 1);
        const bool down = (item.itemState & ODS_SELECTED) != 0;
        const bool hover = GetPropW(item.hwndItem, L"AIFriends.F1.Hover") != nullptr;
        c.Round(r, 9, down ? 0x1F6D78 : hover ? 0x3599A6 : 0x267F8C);
        c.Text(L"确定", r, 13, 0xFFFFFF, true, true);
        if (item.itemState & ODS_FOCUS)
            c.g.target->DrawRoundedRectangle(D2D1::RoundedRect(Inset(r, 2, 2), 7, 7), c.Brush(0x267F8C), .8f);
    });
}

void V::PaintReminderToast(HDC dc, const RECT& bounds, UINT dpi, std::wstring_view text,
    std::wstring_view due) noexcept
{
    Render(dc, bounds, dpi, [&](Canvas& c)
    {
        c.g.target->Clear(Color(0xFFFFFF));
        c.Round({.5f, .5f, c.width - .5f, c.height - .5f}, 16, 0xFFFFFF, Outline);
        Icon(c, 3, 18, 17, 0x267F8C, .7f);
        c.Text(due, {44, 14, c.width - 48, 36}, 12, 0x617A80);
        c.Text(text, {20, 46, c.width - 20, c.height - 14}, 16, Ink, true, false, true);
        const float x = c.width - 26, y = 24;
        c.Line({x - 4, y - 4}, {x + 4, y + 4}, 0x617A80);
        c.Line({x + 4, y - 4}, {x - 4, y + 4}, 0x617A80);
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
        c.Text(title, l.title, 20.0f, 0x20353B, true);
        c.Text(time, l.time, 24.0f, state == FocusSessionState::Completed ? 0x629D7F : 0x20353B, true);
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
        const UINT ink = disabled ? 0xAAB4AC : 0x267F8C;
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
        c.Text(time, {6, center.y - 18, c.width - 6, center.y + 5}, 16.0f, 0x267F8C, true, true);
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
                if (self->edit_) c.g.target->Clear(Color(0xFFFFFF));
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
