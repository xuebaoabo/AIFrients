#pragma once

#include "InstallerPaths.h"
#include "InstallerRegistry.h"
#include "InstallerShortcut.h"

#include <functional>

namespace aifriends::installer
{
struct ReleaseManifest;
enum class MaintenancePhase : std::uint32_t
{
    Preparing = 1,
    Switching = 2,
    RestoringMetadata = 3,
    Committed = 4,
    Removing = 5,
};

struct MaintenanceTransaction final
{
    InstallerTransactionPaths directories;
    MaintenancePhase phase = MaintenancePhase::Preparing;
    bool hadInstallation = false;
    InstalledAppRegistrySnapshot registry;
    ShortcutState shortcuts;
};

// The maintenance lock must be held for all journal operations. Paths in the
// journal are reconstructed from validated leaf names, never trusted as roots.
void SaveMaintenanceTransaction(
    const ProductPaths& paths, const MaintenanceTransaction& transaction);
[[nodiscard]] bool HasMaintenanceTransaction(const ProductPaths& paths);

// Callbacks make recovery testable against a private filesystem tree without
// touching the real user's registry, shortcuts, or startup configuration.
struct MaintenanceRecoveryActions final
{
    std::function<void(const MaintenanceTransaction&)> restoreMetadata;
    std::function<void()> removeMetadata;
};
void RecoverMaintenanceTransaction(
    const ProductPaths& paths, const MaintenanceRecoveryActions& actions);

[[nodiscard]] MaintenanceRecoveryActions ProductMaintenanceRecoveryActions(
    const ProductPaths& paths);

[[nodiscard]] std::uint64_t MeasurePreservedAsr(const ProductPaths& paths);
void PreserveInstalledAsr(
    const ProductPaths& paths, const std::filesystem::path& staging,
    const ReleaseManifest* managedBase = nullptr);
// Complete file writes before persisting the directory-switch intent. A failed
// flush leaves the transaction in Preparing and never touches the old tree.
void FlushPreparedPayload(
    const ProductPaths& paths, const std::filesystem::path& staging);
void RequireInstallationSpace(
    const ProductPaths& paths,
    std::uint64_t payloadBytes,
    std::uint64_t preservedBytes,
    std::uint64_t fileCount);
}
