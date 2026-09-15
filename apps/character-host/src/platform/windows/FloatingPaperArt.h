#pragma once

#include <Windows.h>
#include <wincodec.h>
#include <wrl/client.h>

// The blank notebook asset and its silhouette are used by the live window.
// No text, cards, buttons, or user data are contained in the artwork.
namespace FloatingPaperArt
{
[[nodiscard]] Microsoft::WRL::ComPtr<IWICBitmapSource> Load();
[[nodiscard]] HRGN CreateRegion(int width, int height) noexcept;
}
