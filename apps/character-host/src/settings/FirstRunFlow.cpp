#include "settings/FirstRunFlow.h"

FirstRunFlow::FirstRunFlow() noexcept
{
    draft_.settings.startupMode = ConsumerStartupMode::Enabled;
}

FirstRunPage FirstRunFlow::GetPage() const noexcept
{
    return page_;
}

FirstRunDraft& FirstRunFlow::GetDraft() noexcept
{
    return draft_;
}

const FirstRunDraft& FirstRunFlow::GetDraft() const noexcept
{
    return draft_;
}

bool FirstRunFlow::MoveNext() noexcept
{
    if (page_ == FirstRunPage::Complete)
    {
        return false;
    }
    page_ = static_cast<FirstRunPage>(static_cast<int>(page_) + 1);
    return true;
}

bool FirstRunFlow::MoveBack() noexcept
{
    if (page_ == FirstRunPage::Welcome)
    {
        return false;
    }
    page_ = static_cast<FirstRunPage>(static_cast<int>(page_) - 1);
    return true;
}

bool FirstRunFlow::ShouldShow(
    const AIFriendsRuntimeConfig& config) noexcept
{
    return config.schemaVersion == AIFriendsRuntimeConfig::CurrentSchemaVersion
        && !config.onboardingCompleted;
}

bool FirstRunFlow::CanUseTextOnly() const noexcept
{
    return draft_.privacyAccepted;
}

bool FirstRunFlow::PrepareTextOnlySession() noexcept
{
    if (!CanUseTextOnly()) return false;
    draft_.voicePreviewConfirmed = false;
    return true;
}

AIFriendsRuntimeConfig FirstRunFlow::BuildCompletedConfig(
    const AIFriendsRuntimeConfig& baseConfig,
    const FirstRunDraft& draft)
{
    AIFriendsRuntimeConfig config = baseConfig;
    ConsumerSettingsMapper::Apply(draft.settings, config);
    config.onboardingCompleted = true;
    return config;
}
