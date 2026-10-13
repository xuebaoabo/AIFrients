#pragma once
#include "productivity/ProductivityService.h"

struct DesktopCardPlacement final
{
    ProductivityKey key;
    int x = 0, y = 0;
    unsigned dpi = 96;
    bool compact = false;
    int width = 280, height = 248; // Expanded dimensions in 96-DPI units.
    bool topmost = true;
    bool operator==(const DesktopCardPlacement&) const = default;
};

inline constexpr std::wstring_view DesktopSummaryId = L"$all";
[[nodiscard]] inline ProductivityKey DesktopSummaryKey(ProductivityKind kind)
{
    return {kind, std::wstring(DesktopSummaryId)};
}

namespace DesktopCardStore
{
inline constexpr std::size_t MaximumCards = 24;
[[nodiscard]] std::vector<DesktopCardPlacement> Load(const std::filesystem::path& path);
[[nodiscard]] bool Save(const std::filesystem::path& path, const std::vector<DesktopCardPlacement>& cards) noexcept;
}
