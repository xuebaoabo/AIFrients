#pragma once

#include <Windows.h>
#include <string_view>

namespace FloatingToolDialog
{
// Window-owned modal presentation only. Callers keep their busy guard and must
// revalidate captured records after this function pumps the modal message loop.
// Supports MB_OK, MB_OKCANCEL, MB_YESNO and MB_YESNOCANCEL with the same IDs.
// A creation/presentation failure returns 0, never an affirmative answer.
[[nodiscard]] int Show(HWND owner, std::wstring_view text,
    std::wstring_view title, UINT flags = MB_OK) noexcept;
}
