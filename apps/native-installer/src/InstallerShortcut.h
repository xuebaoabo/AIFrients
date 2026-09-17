#pragma once

#include "InstallerPaths.h"

namespace aifriends::installer
{
struct ShortcutState final
{
    bool startMenuExists = false;
    bool desktopExists = false;
};

[[nodiscard]] ShortcutState CaptureShortcutState(
    const ProductPaths& paths) noexcept;
void CreateStartMenuShortcut(const ProductPaths& paths);
void ApplyDesktopShortcut(const ProductPaths& paths, bool createShortcut);
void RemoveProductShortcuts(const ProductPaths& paths);
void RestoreProductShortcutsStrict(
    const ProductPaths& paths, const ShortcutState& state);
void RestoreProductShortcuts(
    const ProductPaths& paths,
    const ShortcutState& state) noexcept;
}
