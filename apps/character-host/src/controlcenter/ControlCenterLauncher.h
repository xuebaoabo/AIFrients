#pragma once

#include "platform/windows/ApplicationPaths.h"

#include <string_view>

namespace ControlCenterLauncher
{
// Starts user settings only; developer tools have a separate, explicit launcher.
[[nodiscard]] bool Open(const ApplicationPaths& paths, std::wstring_view page) noexcept;
[[nodiscard]] bool OpenIsolatedCharacter(const ApplicationPaths& paths,
    const std::filesystem::path& dataRoot, std::wstring_view instanceKey, bool companionHub = false) noexcept;
[[nodiscard]] bool IsVisible() noexcept;
}
