#pragma once

#include "renderer/CharacterRenderer.h"
#include "platform/windows/ProcessIsolationPolicy.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <vector>

// Reads only this isolated Host's completed DirectComposition draw surface.
// It never captures the desktop or another process's windows.
struct IsolatedDisplayCapture final
{
    struct Frame final { UINT width = 0, height = 0; std::vector<BYTE> pixels; };
    static void Check(HRESULT result)
    {
        if (FAILED(result)) throw std::runtime_error("Owned display surface capture failed.");
    }
    static Frame Read(CharacterRenderer& renderer, const std::function<void()>& render)
    {
        if (!aifriends::platform::IsProcessIsolated() || renderer.isolatedDrawObserver_)
            throw std::runtime_error("Display capture requires an isolated Host with no active observer.");
        Frame frame{renderer.viewportWidthPx_, renderer.viewportHeightPx_, {}};
        renderer.isolatedDrawObserver_ = [&](ID2D1DeviceContext& context)
        {
            using Microsoft::WRL::ComPtr;
            Check(context.Flush());
            ComPtr<ID2D1Image> image; context.GetTarget(image.GetAddressOf());
            ComPtr<ID2D1Bitmap1> bitmap; Check(image.As(&bitmap));
            ComPtr<IDXGISurface> surface; Check(bitmap->GetSurface(surface.GetAddressOf()));
            ComPtr<IDXGISurface2> surface2; Check(surface.As(&surface2));
            ComPtr<ID3D11Texture2D> source; UINT subresource = 0;
            Check(surface2->GetResource(__uuidof(ID3D11Texture2D),
                reinterpret_cast<void**>(source.GetAddressOf()), &subresource));
            D3D11_TEXTURE2D_DESC description{}; source->GetDesc(&description);
            description.Width = frame.width; description.Height = frame.height;
            description.MipLevels = 1; description.ArraySize = 1;
            description.Usage = D3D11_USAGE_STAGING; description.BindFlags = 0;
            description.CPUAccessFlags = D3D11_CPU_ACCESS_READ; description.MiscFlags = 0;
            ComPtr<ID3D11Texture2D> staging;
            Check(renderer.d3dDevice_->CreateTexture2D(&description, nullptr, staging.GetAddressOf()));
            D2D1_MATRIX_3X2_F transform{}; context.GetTransform(&transform);
            const auto left = static_cast<UINT>(std::lround(transform._31));
            const auto top = static_cast<UINT>(std::lround(transform._32));
            const D3D11_BOX region{left, top, 0, left + frame.width, top + frame.height, 1};
            renderer.d3dDeviceContext_->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, source.Get(), subresource, &region);
            D3D11_MAPPED_SUBRESOURCE mapped{};
            Check(renderer.d3dDeviceContext_->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped));
            frame.pixels.resize(static_cast<std::size_t>(frame.width) * frame.height * 4);
            for (UINT row = 0; row < frame.height; ++row)
                std::copy_n(static_cast<const BYTE*>(mapped.pData) + row * mapped.RowPitch,
                    frame.width * 4, frame.pixels.data() + row * frame.width * 4);
            renderer.d3dDeviceContext_->Unmap(staging.Get(), 0);
        };
        struct Clear final
        {
            CharacterRenderer& renderer;
            ~Clear() { renderer.isolatedDrawObserver_ = {}; }
        } clear{renderer};
        render();
        if (frame.pixels.empty()) throw std::runtime_error("Host did not render a display surface.");
        return frame;
    }
    static void SavePng(const Frame& frame, const std::filesystem::path& path)
    {
        if (!aifriends::platform::IsProcessIsolated()) throw std::runtime_error("PNG capture is isolated only.");
        using Microsoft::WRL::ComPtr;
        ComPtr<IWICImagingFactory> factory;
        Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(factory.GetAddressOf())));
        ComPtr<IStream> stream; Check(CreateStreamOnHGlobal(nullptr, TRUE, stream.GetAddressOf()));
        ComPtr<IWICBitmapEncoder> encoder;
        Check(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.GetAddressOf()));
        Check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache));
        ComPtr<IWICBitmapFrameEncode> output;
        Check(encoder->CreateNewFrame(output.GetAddressOf(), nullptr));
        Check(output->Initialize(nullptr)); Check(output->SetSize(frame.width, frame.height));
        WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA; Check(output->SetPixelFormat(&format));
        if (format != GUID_WICPixelFormat32bppBGRA) throw std::runtime_error("Unexpected PNG pixel format.");
        auto straight = frame.pixels;
        for (std::size_t i = 0; i < straight.size(); i += 4)
        {
            const unsigned alpha = straight[i + 3];
            if (alpha > 0 && alpha < 255)
                for (std::size_t c = 0; c < 3; ++c)
                    straight[i + c] = static_cast<BYTE>(std::min(255U, (straight[i + c] * 255U + alpha / 2) / alpha));
        }
        Check(output->WritePixels(frame.height, frame.width * 4, static_cast<UINT>(straight.size()), straight.data()));
        Check(output->Commit()); Check(encoder->Commit());
        STATSTG info{}; Check(stream->Stat(&info, STATFLAG_NONAME));
        HGLOBAL memory = nullptr; Check(GetHGlobalFromStream(stream.Get(), &memory));
        const void* bytes = GlobalLock(memory);
        if (!bytes || info.cbSize.HighPart != 0) throw std::runtime_error("PNG memory could not be read.");
        const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        DWORD count = 0;
        const bool written = file != INVALID_HANDLE_VALUE
            && WriteFile(file, bytes, info.cbSize.LowPart, &count, nullptr)
            && count == info.cbSize.LowPart && FlushFileBuffers(file);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
        GlobalUnlock(memory);
        if (!written) throw std::runtime_error("Owned PNG CreateNew failed.");
    }
};
