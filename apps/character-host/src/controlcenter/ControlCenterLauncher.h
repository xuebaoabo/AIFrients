#pragma once

#include "platform/windows/ApplicationPaths.h"

#include <string_view>

namespace ControlCenterLauncher
{
// Starts the independent management process from the installed application layout.
[[nodiscard]] bool Open(const ApplicationPaths& paths, std::wstring_view page) noexcept;
[[nodiscard]] bool IsVisible() noexcept;
}
