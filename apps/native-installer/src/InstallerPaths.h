#pragma once

#include "installer/InstallerProductModel.h"

#include <filesystem>
#include <string_view>

namespace aifriends::installer
{
struct ProductPaths final
{
    std::filesystem::path localAppData;
    std::filesystem::path installParent;
    std::filesystem::path installRoot;
    std::filesystem::path characterHostExecutable;
    std::filesystem::path uninstallerExecutable;
    std::filesystem::path userDataRoot;
    std::filesystem::path startMenuDirectory;
    std::filesystem::path startMenuShortcut;
    std::filesystem::path desktopShortcut;
};

[[nodiscard]] ProductPaths ResolveProductPaths();
[[nodiscard]] InstallerProductPaths ToInstallerProductPaths(
    const ProductPaths& paths);
[[nodiscard]] std::filesystem::path GetCurrentExecutablePath();
[[nodiscard]] std::filesystem::path GetTemporaryDirectory();
[[nodiscard]] InstallerTransactionPaths CreateUniqueTransactionPaths(
    const ProductPaths& paths);
[[nodiscard]] std::filesystem::path CreateTemporaryUninstallerPath();
[[nodiscard]] std::filesystem::path NormalizeAbsolutePath(
    const std::filesystem::path& path);
[[nodiscard]] bool PathsEqual(
    const std::filesystem::path& left,
    const std::filesystem::path& right) noexcept;
}
