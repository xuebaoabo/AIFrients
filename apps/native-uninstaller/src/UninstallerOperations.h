#pragma once

#include "InstallerPaths.h"

#include <Windows.h>

#include <filesystem>
#include <optional>
#include <span>
#include <string>

namespace aifriends::installer
{
struct CleanupInvocation final
{
    std::filesystem::path installRoot;
    DWORD originalProcessId = 0;
};

[[nodiscard]] std::optional<CleanupInvocation> ParseCleanupInvocation(
    std::span<const std::wstring> arguments);
void StartCleanupProcess(const ProductPaths& paths);
[[nodiscard]] int RunCleanupStage(const CleanupInvocation& invocation);
}
