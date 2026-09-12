#pragma once

#include "settings/ConsumerSettings.h"

enum class FirstRunPage
{
    Welcome,
    Ai,
    Voice,
    Display,
    Proactive,
    Privacy,
    Startup,
    Complete,
};

struct FirstRunDraft final
{
    ConsumerSettings settings;
    bool privacyAccepted = false;
    bool voicePreviewConfirmed = false;
    std::filesystem::path modelDir;
};

class FirstRunFlow final
{
public:
    FirstRunFlow() noexcept;

    [[nodiscard]] FirstRunPage GetPage() const noexcept;
    [[nodiscard]] FirstRunDraft& GetDraft() noexcept;
    [[nodiscard]] const FirstRunDraft& GetDraft() const noexcept;
    [[nodiscard]] bool MoveNext() noexcept;
    [[nodiscard]] bool MoveBack() noexcept;

    [[nodiscard]] static bool ShouldShow(
        const AIFriendsRuntimeConfig& config) noexcept;
    [[nodiscard]] static AIFriendsRuntimeConfig BuildCompletedConfig(
        const AIFriendsRuntimeConfig& baseConfig,
        const FirstRunDraft& draft);

private:
    FirstRunPage page_ = FirstRunPage::Welcome;
    FirstRunDraft draft_;
};
