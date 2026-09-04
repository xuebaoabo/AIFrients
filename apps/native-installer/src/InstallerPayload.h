#pragma once

#include "InstallerPaths.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

namespace aifriends::installer
{
struct InstallationProgress final
{
    std::uint64_t completedBytes = 0;
    std::uint64_t totalBytes = 0;
    std::wstring status;
};

struct InstallationRequest final
{
    ProductPaths paths;
    std::filesystem::path setupExecutable;
    bool createDesktopShortcut = false;
};

using InstallationProgressCallback =
    std::function<void(const InstallationProgress&)>;

void InstallEmbeddedPayload(
    const InstallationRequest& request,
    const InstallationProgressCallback& progressCallback);
}
