#pragma once

#include <Windows.h>
#include <algorithm>
#include <cmath>

namespace FloatingScaleGeometry
{
// Keep the bottom-center anchor where possible and fit proportionally. Used
// for explicit scaling and custom-size DPI changes, never Desktop placement.
inline RECT FitToWorkArea(const RECT& anchor, const RECT& work, double desiredWidth, double desiredHeight) noexcept
{
    if (work.right <= work.left || work.bottom <= work.top || !std::isfinite(desiredWidth)
        || !std::isfinite(desiredHeight) || desiredWidth <= 0 || desiredHeight <= 0) return anchor;
    const LONG workWidth = work.right - work.left, workHeight = work.bottom - work.top;
    const double fit = std::min({1.0, workWidth / desiredWidth, workHeight / desiredHeight});
    const LONG width = std::clamp(static_cast<LONG>(std::lround(desiredWidth * fit)), 1L, workWidth);
    const LONG height = std::clamp(static_cast<LONG>(std::lround(desiredHeight * fit)), 1L, workHeight);
    const LONG center = anchor.left + (anchor.right - anchor.left) / 2;
    const LONG left = std::clamp(center - width / 2, work.left, work.right - width);
    const LONG top = std::clamp(anchor.bottom - height, work.top, work.bottom - height);
    return {left, top, left + width, top + height};
}
}
