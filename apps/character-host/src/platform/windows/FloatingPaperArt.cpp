#include "platform/windows/FloatingPaperArt.h"
#include "platform/windows/ApplicationPaths.h"

#include <cmath>
#include <initializer_list>
#include <stdexcept>

using Microsoft::WRL::ComPtr;

namespace
{
void Check(HRESULT result)
{
    if (FAILED(result)) throw std::runtime_error("Memo paper asset unavailable");
}

// Traced in the actual memo-paper-v2.png's 1137 x 1383 source coordinates.
// The image has a white exterior; the native region removes it, including the
// spaces inside the binding loops. Never color-key the warm white paper itself.
class Outline final
{
public:
    Outline(HDC dc, int width, int height) noexcept
        : dc_(dc), sx_(width / 1137.0f), sy_(height / 1383.0f) {}
    POINT Point(float x, float y) const noexcept
    {
        return {static_cast<LONG>(std::lround(x * sx_)), static_cast<LONG>(std::lround(y * sy_))};
    }
    void Move(float x, float y) const noexcept
    {
        const auto p = Point(x, y); MoveToEx(dc_, p.x, p.y, nullptr);
    }
    void Line(float x, float y) const noexcept
    {
        const auto p = Point(x, y); LineTo(dc_, p.x, p.y);
    }
    void Curve(float x1, float y1, float x2, float y2, float x3, float y3) const noexcept
    {
        const POINT p[]{Point(x1, y1), Point(x2, y2), Point(x3, y3)};
        PolyBezierTo(dc_, p, 3);
    }
private:
    HDC dc_;
    float sx_, sy_;
};
}

ComPtr<IWICBitmapSource> FloatingPaperArt::Load()
{
    const auto path = GetApplicationExecutablePath().parent_path()
        / L"assets" / L"ui" / L"floating" / L"memo-paper-v2.png";
    ComPtr<IWICImagingFactory> factory;
    Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(factory.GetAddressOf())));
    ComPtr<IWICBitmapDecoder> decoder;
    Check(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
        WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()));
    ComPtr<IWICBitmapFrameDecode> frame;
    Check(decoder->GetFrame(0, frame.GetAddressOf()));
    UINT width = 0, height = 0;
    Check(frame->GetSize(&width, &height));
    // A different image must bring its own matching silhouette, not silently
    // inherit this clipping mask and expose a rectangular background.
    if (width != 1137 || height != 1383) throw std::runtime_error("Memo paper asset dimensions differ");
    ComPtr<IWICFormatConverter> converter;
    Check(factory->CreateFormatConverter(converter.GetAddressOf()));
    Check(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
        WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    ComPtr<IWICBitmap> bitmap;
    Check(factory->CreateBitmapFromSource(converter.Get(), WICBitmapCacheOnLoad, bitmap.GetAddressOf()));
    ComPtr<IWICBitmapSource> source;
    Check(bitmap.As(&source));
    return source;
}

HRGN FloatingPaperArt::CreateRegion(int width, int height) noexcept
{
    if (width <= 0 || height <= 0) return nullptr;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return nullptr;
    SetPolyFillMode(dc, WINDING);
    const Outline p(dc, width, height);
    BeginPath(dc);
    p.Move(127, 81); p.Line(1024, 17);
    p.Curve(1068, 15, 1101, 48, 1103, 104);
    p.Line(1131, 1270);
    p.Curve(1134, 1324, 1101, 1358, 1031, 1358);
    p.Line(123, 1349);
    p.Curve(80, 1349, 51, 1317, 53, 1272);
    p.Line(64, 145);
    p.Curve(65, 111, 87, 83, 127, 81);
    CloseFigure(dc);
    EndPath(dc);
    HRGN region = PathToRegion(dc);
    if (region)
    {
        for (const float y : {217.0f, 407.0f, 617.0f, 829.0f})
        {
            BeginPath(dc);
            p.Move(64, y);
            p.Curve(43, y - 1, 28, y + 11, 28, y + 29);
            p.Curve(28, y + 44, 45, y + 55, 63, y + 57);
            p.Line(63, y + 36);
            p.Curve(48, y + 34, 43, y + 30, 51, y + 24);
            p.Curve(54, y + 22, 60, y + 21, 64, y + 21);
            CloseFigure(dc);
            EndPath(dc);
            HRGN loop = PathToRegion(dc);
            if (loop) { CombineRgn(region, region, loop, RGN_OR); DeleteObject(loop); }
        }
    }
    DeleteDC(dc);
    return region;
}
