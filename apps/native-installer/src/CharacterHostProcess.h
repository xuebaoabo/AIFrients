#pragma once

#include <Windows.h>

namespace aifriends::installer
{
enum class CharacterHostState
{
    NotRunning,
    Running,
    CheckFailed,
};

[[nodiscard]] CharacterHostState GetCharacterHostState() noexcept;
[[nodiscard]] bool ConfirmCharacterHostStopped(HWND owner);
}
