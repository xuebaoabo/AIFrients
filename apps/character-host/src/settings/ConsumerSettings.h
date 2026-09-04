#pragma once

#include "tuning/RuntimeTuningConfig.h"

enum class ConsumerAiMode
{
    Local,
    Byok,
};

enum class ConsumerVoiceMode
{
    Off,
    Default,
    Custom,
};

enum class ConsumerProactiveLevel
{
    Quiet,
    Normal,
    Active,
    Custom,
};

enum class ConsumerDisplayMode
{
    Floating,
    Desktop,
};

enum class ConsumerStartupMode
{
    Disabled,
    Enabled,
};

struct ConsumerSettings final
{
    ConsumerAiMode aiMode = ConsumerAiMode::Local;
    ConsumerVoiceMode voiceMode = ConsumerVoiceMode::Default;
    ConsumerProactiveLevel proactiveLevel = ConsumerProactiveLevel::Normal;
    ConsumerDisplayMode displayMode = ConsumerDisplayMode::Floating;
    ConsumerStartupMode startupMode = ConsumerStartupMode::Disabled;
    bool floatingAlwaysOnTop = false;
};

class ConsumerSettingsMapper final
{
public:
    [[nodiscard]] static ConsumerSettings Read(
        const AIFriendsRuntimeConfig& config);
    static void Apply(
        const ConsumerSettings& settings,
        AIFriendsRuntimeConfig& config);

    [[nodiscard]] static ConsumerAiMode ReadAiMode(
        const AIFriendsRuntimeConfig& config) noexcept;
    static void ApplyAiMode(
        ConsumerAiMode mode,
        AIFriendsRuntimeConfig& config) noexcept;

    [[nodiscard]] static ConsumerVoiceMode ReadVoiceMode(
        const AIFriendsRuntimeConfig& config);
    static void ApplyVoiceMode(
        ConsumerVoiceMode mode,
        AIFriendsRuntimeConfig& config);

    [[nodiscard]] static ConsumerProactiveLevel ReadProactiveLevel(
        const AIFriendsRuntimeConfig& config) noexcept;
    static void ApplyProactiveLevel(
        ConsumerProactiveLevel level,
        AIFriendsRuntimeConfig& config) noexcept;

    [[nodiscard]] static ConsumerDisplayMode ReadDisplayMode(
        const AIFriendsRuntimeConfig& config) noexcept;
    static void ApplyDisplayMode(
        ConsumerDisplayMode mode,
        AIFriendsRuntimeConfig& config) noexcept;

    [[nodiscard]] static bool ReadFloatingAlwaysOnTop(
        const AIFriendsRuntimeConfig& config) noexcept;
    static void ApplyFloatingAlwaysOnTop(
        bool enabled,
        AIFriendsRuntimeConfig& config) noexcept;

    [[nodiscard]] static ConsumerStartupMode ReadStartupMode(
        const AIFriendsRuntimeConfig& config) noexcept;
    static void ApplyStartupMode(
        ConsumerStartupMode mode,
        AIFriendsRuntimeConfig& config) noexcept;
};
