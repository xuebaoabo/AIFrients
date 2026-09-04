#pragma once

#include <Windows.h>

namespace FloatingZOrderPolicy
{
[[nodiscard]] inline HWND Resolve(bool alwaysOnTop) noexcept
{
    return alwaysOnTop ? HWND_TOPMOST : HWND_NOTOPMOST;
}
}
