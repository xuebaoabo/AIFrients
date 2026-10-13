#include "app/CharacterApplication.h"
#include "tuning/RuntimeTuningStore.h"

CharacterPresentationStylePolicy CharacterApplication::CurrentPresentationStylePolicy(
    CharacterRuntime::Clock::time_point now) const noexcept
{
    const auto rest = restCompanionController_.Sample(now);
    return CharacterPresentationStylePolicy::Resolve(presentationStyle_, focusSession_.IsActive(),
        restCompanionController_.IsActive() && rest.characterFollowing);
}

void CharacterApplication::UpdatePresentationStyleMenu() noexcept
{
    try
    {
        const auto saved = ParseCharacterPresentationStyle(runtimeConfig_.character.presentationStyle)
            .value_or(CharacterPresentationStyle::Configured);
        const auto current = CharacterPresentationStyleLabel(presentationStyle_);
        std::wstring status = presentationStyleOnlyThisSession_ ? L"本次：" : L"默认：";
        status += current;
        if (presentationStyleOnlyThisSession_) status += L" · 默认：" + std::wstring(CharacterPresentationStyleLabel(saved));
        floatingMenuWindow_.SetPresentationStyleStatus(status, presentationStyleNotice_, runtimeConfigWritesAllowed_);
    }
    catch (...) { }
}

void CharacterApplication::SynchronizePresentationStyle(bool restoreSaved) noexcept
{
    if (restoreSaved || !presentationStyleOnlyThisSession_)
    {
        presentationStyle_ = ParseCharacterPresentationStyle(runtimeConfig_.character.presentationStyle)
            .value_or(CharacterPresentationStyle::Configured);
        presentationStyleOnlyThisSession_ = false;
    }
    UpdatePresentationStyleMenu();
}

void CharacterApplication::SelectPresentationStyle(CharacterPresentationStyle style) noexcept
{
    presentationStyle_ = style;
    presentationStyleOnlyThisSession_ = true;
    presentationStyleNotice_ = L"本次有效；保存为默认后，下次沿用。";
    CancelFloatingRoam(true);
    UpdatePresentationStyleMenu();
    RenderCurrentPresentation();
}

void CharacterApplication::RestoreSavedPresentationStyle() noexcept
{
    try
    {
        const auto latest = RuntimeTuningStore::LoadWithStatus(runtimeConfigPath_, {}, AIFriendsRuntimeConfig::BuiltInDefaults());
        if (latest.status != RuntimeTuningLoadStatus::Loaded && latest.status != RuntimeTuningLoadStatus::Migrated
            && !(latest.status == RuntimeTuningLoadStatus::Missing && presentationStyleInitialConfigMissing_))
        {
            presentationStyleNotice_ = L"默认配置暂不可读，本次表现保持。";
            UpdatePresentationStyleMenu(); return;
        }
        runtimeConfig_.character.presentationStyle = latest.config.character.presentationStyle;
        if (isolatedCharacterSession_) isolatedCharacterSavedConfig_.character.presentationStyle = runtimeConfig_.character.presentationStyle;
        SynchronizePresentationStyle(true);
        presentationStyleNotice_ = L"已恢复已存默认，其他偏好保持。";
        CancelFloatingRoam(true); UpdatePresentationStyleMenu(); RenderCurrentPresentation();
    }
    catch (...) { presentationStyleNotice_ = L"默认配置暂不可读，本次表现保持。"; UpdatePresentationStyleMenu(); }
}

void CharacterApplication::SavePresentationStyleDefault() noexcept
{
    try
    {
        if (!runtimeConfigWritesAllowed_ || runtimeConfig_.schemaVersion != AIFriendsRuntimeConfig::CurrentSchemaVersion
            || (!std::filesystem::exists(runtimeConfigPath_) && !presentationStyleInitialConfigMissing_))
        {
            presentationStyleNotice_ = L"配置受保护或已移除；仅本次有效。";
            UpdatePresentationStyleMenu(); return;
        }
        const auto selected = CharacterPresentationStyleStoredId(presentationStyle_);
        const auto result = RuntimeTuningStore::SavePresentationStyle(runtimeConfigPath_,
            runtimeConfig_.character.presentationStyle, selected,
            isolatedCharacterSession_ ? isolatedCharacterSavedConfig_ : runtimeConfig_);
        if (result == PresentationStyleSaveOutcome::Saved)
        {
            runtimeConfig_.character.presentationStyle = selected;
            if (isolatedCharacterSession_) isolatedCharacterSavedConfig_.character.presentationStyle = selected;
            presentationStyleInitialConfigMissing_ = false;
            presentationStyleOnlyThisSession_ = false;
            presentationStyleNotice_ = L"已保存为默认，下次启动沿用。";
        }
        else
        {
            presentationStyleOnlyThisSession_ = true;
            presentationStyleNotice_ = result == PresentationStyleSaveOutcome::Conflict
                ? L"默认已变化；恢复已存默认后再选择。" : L"保存未成功，本次表现仍有效。";
        }
        UpdatePresentationStyleMenu();
    }
    catch (...) { presentationStyleOnlyThisSession_ = true; presentationStyleNotice_ = L"保存未成功，本次表现仍有效。"; UpdatePresentationStyleMenu(); }
}
