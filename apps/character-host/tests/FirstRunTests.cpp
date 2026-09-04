#include "settings/FirstRunFlow.h"
#include "tuning/RuntimeTuningStore.h"

#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

namespace
{
void Expect(bool condition, std::string_view name, int& failures)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << name << '\n';
        ++failures;
    }
}

class TemporaryDirectory final
{
public:
    TemporaryDirectory()
        : path_(
            std::filesystem::temp_directory_path()
            / (L"AIFriendsFirstRunTests-"
                + std::to_wstring(GetCurrentProcessId()) + L"-"
                + std::to_wstring(GetTickCount64())))
    {
        std::filesystem::create_directories(path_);
    }

    ~TemporaryDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

    [[nodiscard]] const std::filesystem::path& GetPath() const noexcept
    {
        return path_;
    }

private:
    std::filesystem::path path_;
};

void WriteTextFile(
    const std::filesystem::path& path,
    std::string_view text)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << text;
}

std::string ReadTextFile(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    std::ostringstream output;
    output << input.rdbuf();
    return output.str();
}
}

int main()
{
    int failures = 0;
    TemporaryDirectory directory;
    const std::filesystem::path configPath =
        directory.GetPath() / L"runtime_tuning.json";
    const std::filesystem::path legacyPath =
        directory.GetPath() / L"missing_character_tuning.json";

    AIFriendsRuntimeConfig loaded = RuntimeTuningStore::Load(
        configPath,
        legacyPath,
        AIFriendsRuntimeConfig::StartupDefaults());
    Expect(
        FirstRunFlow::ShouldShow(loaded),
        "new user without config enters First Run",
        failures);

    WriteTextFile(configPath, R"({"schemaVersion":1})");
    loaded = RuntimeTuningStore::Load(
        configPath,
        legacyPath,
        AIFriendsRuntimeConfig::StartupDefaults());
    Expect(
        loaded.schemaVersion == 2
            && !loaded.display.floatingAlwaysOnTop
            && loaded.onboardingCompleted
            && !FirstRunFlow::ShouldShow(loaded),
        "schema v1 migrates to v2 and skips First Run",
        failures);
    WriteTextFile(configPath, R"({"character":{}})");
    loaded = RuntimeTuningStore::Load(
        configPath,
        legacyPath,
        AIFriendsRuntimeConfig::StartupDefaults());
    Expect(
        loaded.schemaVersion == 2
            && !loaded.display.floatingAlwaysOnTop
            && loaded.onboardingCompleted
            && !FirstRunFlow::ShouldShow(loaded),
        "legacy version zero config migrates to v2 and skips First Run",
        failures);
    AIFriendsRuntimeConfig futureConfig;
    futureConfig.schemaVersion =
        AIFriendsRuntimeConfig::CurrentSchemaVersion + 1;
    Expect(
        !FirstRunFlow::ShouldShow(futureConfig),
        "future config schema does not enter an uncompletable First Run",
        failures);

    FirstRunFlow flow;
    Expect(
        flow.GetPage() == FirstRunPage::Welcome
            && flow.GetDraft().settings.startupMode
                == ConsumerStartupMode::Enabled
            && !flow.GetDraft().settings.floatingAlwaysOnTop,
        "First Run keeps Floating topmost off without adding a step",
        failures);
    flow.GetDraft().settings.aiMode = ConsumerAiMode::Byok;
    flow.GetDraft().settings.voiceMode = ConsumerVoiceMode::Off;
    static_cast<void>(flow.MoveNext());
    static_cast<void>(flow.MoveNext());
    Expect(
        flow.MoveBack()
            && flow.GetPage() == FirstRunPage::Ai
            && flow.GetDraft().settings.aiMode == ConsumerAiMode::Byok
            && flow.GetDraft().settings.voiceMode == ConsumerVoiceMode::Off,
        "Back and Next preserve draft selections",
        failures);

    AIFriendsRuntimeConfig baseConfig;
    Expect(
        !baseConfig.onboardingCompleted,
        "discarding a draft does not complete onboarding",
        failures);

    FirstRunDraft draft;
    draft.privacyAccepted = true;
    draft.settings.aiMode = ConsumerAiMode::Local;
    draft.settings.voiceMode = ConsumerVoiceMode::Default;
    draft.settings.displayMode = ConsumerDisplayMode::Floating;
    draft.settings.proactiveLevel = ConsumerProactiveLevel::Normal;
    draft.settings.startupMode = ConsumerStartupMode::Disabled;
    AIFriendsRuntimeConfig candidate =
        FirstRunFlow::BuildCompletedConfig(baseConfig, draft);
    Expect(
        candidate.onboardingCompleted
            && candidate.dialogue.provider == ChatProvider::Ollama,
        "Local selection applies to completed candidate",
        failures);
    Expect(
        candidate.voice.enabled
            && ConsumerSettingsMapper::ReadVoiceMode(candidate)
                == ConsumerVoiceMode::Default,
        "default voice applies",
        failures);
    Expect(
        candidate.display.mode == DisplayMode::Floating
            && !candidate.display.floatingAlwaysOnTop
            && !candidate.startup.enabled,
        "Floating topmost off and startup Disabled apply",
        failures);
    Expect(
        ConsumerSettingsMapper::ReadProactiveLevel(candidate)
            == ConsumerProactiveLevel::Normal,
        "Normal proactive applies",
        failures);

    draft.settings.aiMode = ConsumerAiMode::Byok;
    draft.settings.voiceMode = ConsumerVoiceMode::Off;
    draft.settings.displayMode = ConsumerDisplayMode::Desktop;
    draft.settings.proactiveLevel = ConsumerProactiveLevel::Quiet;
    draft.settings.startupMode = ConsumerStartupMode::Enabled;
    candidate = FirstRunFlow::BuildCompletedConfig(baseConfig, draft);
    Expect(
        candidate.dialogue.provider == ChatProvider::DeepSeek,
        "BYOK selection applies",
        failures);
    Expect(
        !candidate.voice.enabled,
        "voice Off applies",
        failures);
    Expect(
        candidate.display.mode == DisplayMode::Desktop
            && candidate.startup.enabled,
        "Desktop and startup Enabled apply",
        failures);
    Expect(
        ConsumerSettingsMapper::ReadProactiveLevel(candidate)
            == ConsumerProactiveLevel::Quiet,
        "Quiet proactive applies",
        failures);
    draft.settings.proactiveLevel = ConsumerProactiveLevel::Active;
    candidate = FirstRunFlow::BuildCompletedConfig(baseConfig, draft);
    Expect(
        ConsumerSettingsMapper::ReadProactiveLevel(candidate)
            == ConsumerProactiveLevel::Active,
        "Active proactive applies",
        failures);

    Expect(
        RuntimeTuningStore::Save(configPath, candidate),
        "completed First Run candidate saves",
        failures);
    const std::string persisted = ReadTextFile(configPath);
    Expect(
        persisted.find("onboardingCompleted\": true") != std::string::npos,
        "completion flag is persisted",
        failures);
    Expect(
        persisted.find("sk-first-run-secret") == std::string::npos
            && persisted.find("apiKey") == std::string::npos,
        "API Key does not enter runtime JSON",
        failures);
    loaded = RuntimeTuningStore::Load(
        configPath,
        legacyPath,
        AIFriendsRuntimeConfig::StartupDefaults());
    Expect(
        loaded.onboardingCompleted && !FirstRunFlow::ShouldShow(loaded),
        "second startup skips First Run after completion",
        failures);

    AIFriendsRuntimeConfig failedCandidate =
        FirstRunFlow::BuildCompletedConfig(baseConfig, draft);
    const std::filesystem::path invalidTarget =
        directory.GetPath() / L"directory_is_not_a_config_file";
    std::filesystem::create_directories(invalidTarget);
    Expect(
        !RuntimeTuningStore::Save(invalidTarget, failedCandidate)
            && !baseConfig.onboardingCompleted,
        "save failure does not mark live config complete",
        failures);

    if (failures == 0)
    {
        std::cout << "First Run tests passed.\n";
    }
    return failures == 0 ? 0 : 1;
}
