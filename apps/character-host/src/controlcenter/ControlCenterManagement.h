#pragma once

#include "data/UserDataManager.h"
#include "memory/MemoryJson.h"
#include "settings/ConsumerSettings.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

struct ControlCenterManagementCallbacks final
{
    std::function<bool(const ConsumerSettings&)> saveSettings;
    std::function<bool()> openDataFolder;
    std::function<UserDataOperationReport(const std::filesystem::path&)> exportData;
    std::function<bool()> clearConversation;
    std::function<bool()> clearMemory;
    std::function<std::optional<UserDataOperationReport>()> resetData;
};

// Native DTO adapter. The existing stores, coordinators and application callbacks
// remain the only owners of settings, credentials and data operations.
class ControlCenterManagement final
{
public:
    ControlCenterManagement();
    ~ControlCenterManagement();
    [[nodiscard]] std::string Handle(
        std::string_view method,
        const MemoryJson::Value& parameters,
        const AIFriendsRuntimeConfig& config,
        const AIFriendsAppDataLayout& layout,
        bool canSave,
        bool busy,
        const ControlCenterManagementCallbacks& callbacks);

private:
    struct BalanceState;
    void RefreshBalance();
    [[nodiscard]] std::string SerializeUsage(
        const DialogueRuntimeConfig& dialogue,
        const MemoryJson::Value& parameters) const;
    std::shared_ptr<BalanceState> balanceState_;
};
