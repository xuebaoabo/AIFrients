#pragma once

#include <algorithm>
#include <cmath>

struct DesktopVideoLayout final
{
    float scale = 0.0f;
    float offsetX = 0.0f;
    float offsetY = 0.0f;
};

// Keep the video's proportions and fill the desktop. Rendering and interaction
// anchors must share this transform so cropped edges do not displace controls.
[[nodiscard]] inline DesktopVideoLayout CalculateDesktopVideoCoverLayout(
    float sourceWidth,
    float sourceHeight,
    float viewportWidth,
    float viewportHeight) noexcept
{
    if (!std::isfinite(sourceWidth) || !std::isfinite(sourceHeight)
        || !std::isfinite(viewportWidth) || !std::isfinite(viewportHeight)
        || sourceWidth <= 0.0f || sourceHeight <= 0.0f
        || viewportWidth <= 0.0f || viewportHeight <= 0.0f)
    {
        return {};
    }
    const float scale = std::max(viewportWidth / sourceWidth, viewportHeight / sourceHeight);
    return {scale, (viewportWidth - sourceWidth * scale) * 0.5f,
        (viewportHeight - sourceHeight * scale) * 0.5f};
}
