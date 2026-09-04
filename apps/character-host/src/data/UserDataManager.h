#pragma once

#include "platform/windows/LocalAppDataPaths.h"

#include <cstddef>
#include <filesystem>

struct UserDataOperationReport final
{
    std::size_t completedFileCount = 0;
    std::size_t skippedFileCount = 0;
    std::size_t failedFileCount = 0;
    bool migrationAlreadyCompleted = false;

    [[nodiscard]] bool Succeeded() const noexcept
    {
        return failedFileCount == 0;
    }
};

class UserDataManager final
{
public:
    [[nodiscard]] static UserDataOperationReport MigrateLegacyData(
        const AIFriendsLegacyDataLayout& legacyLayout,
        const AIFriendsAppDataLayout& destinationLayout) noexcept;
    [[nodiscard]] static UserDataOperationReport ExportToDirectory(
        const AIFriendsAppDataLayout& sourceLayout,
        const std::filesystem::path& exportDirectory) noexcept;
    [[nodiscard]] static UserDataOperationReport Reset(
        const AIFriendsAppDataLayout& layout) noexcept;
};
