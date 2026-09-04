#include "settings/ConsumerSettings.h"
#include "platform/windows/AutoStartup.h"
#include "presentation/FloatingZOrderPolicy.h"
#include "tuning/RuntimeTuningStore.h"

#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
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

void VerifyProactivePreset(
    ConsumerProactiveLevel level,
    int idleMinutes,
    int cooldownMinutes,
    int maxPerDay,
    int& failures)
{
    AIFriendsRuntimeConfig config;
    ConsumerSettingsMapper::ApplyProactiveLevel(level, config);
    Expect(config.proactive.enabled, "preset enables proactive behavior", failures);
    Expect(
        config.proactive.returnGreetingEnabled,
        "preset keeps return greetings enabled",
        failures);
    Expect(
        !config.proactive.voiceEnabled,
        "preset keeps proactive voice disabled",
        failures);
    Expect(config.proactive.idleMinutes == idleMinutes, "preset idle minutes", failures);
    Expect(
        config.proactive.cooldownMinutes == cooldownMinutes,
        "preset cooldown minutes",
        failures);
    Expect(config.proactive.maxPerDay == maxPerDay, "preset daily limit", failures);
    Expect(
        config.proactive.quietHoursEnabled
            && config.proactive.quietStartHour == 23
            && config.proactive.quietEndHour == 8,
        "preset quiet hours",
        failures);
    Expect(
        ConsumerSettingsMapper::ReadProactiveLevel(config) == level,
        "preset round trip",
        failures);
}

class TemporaryDirectory final
{
public:
    TemporaryDirectory()
        : path_(
            std::filesystem::temp_directory_path()
            / (L"AIFriendsConsumerSettingsTests-"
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

void VerifyDisplayPersistence(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path configPath =
        directory.GetPath() / L"runtime_tuning.json";
    const std::filesystem::path legacyPath =
        directory.GetPath() / L"missing_character_tuning.json";

    AIFriendsRuntimeConfig fallback;
    fallback.display.mode = DisplayMode::Desktop;
    fallback.display.floatingAlwaysOnTop = true;
    fallback.startup.enabled = true;
    WriteTextFile(configPath, R"({})");
    AIFriendsRuntimeConfig loaded = RuntimeTuningStore::Load(
        configPath, legacyPath, fallback);
    Expect(
        loaded.display.mode == DisplayMode::Floating,
        "missing display mode defaults to Floating",
        failures);
    Expect(
        loaded.schemaVersion == AIFriendsRuntimeConfig::CurrentSchemaVersion
            && !loaded.display.floatingAlwaysOnTop,
        "legacy no-version config migrates to v2 with Floating topmost off",
        failures);
    Expect(
        !loaded.startup.enabled,
        "missing startup intent defaults to Disabled",
        failures);

    WriteTextFile(
        configPath,
        R"({"schemaVersion":1,"display":{"mode":"Desktop","floatingAlwaysOnTop":true}})");
    loaded = RuntimeTuningStore::Load(configPath, legacyPath, fallback);
    Expect(
        loaded.display.mode == DisplayMode::Desktop,
        "schema v1 preserves its display mode",
        failures);
    Expect(
        loaded.schemaVersion == 2 && !loaded.display.floatingAlwaysOnTop,
        "schema v1 migrates to v2 with Floating topmost off",
        failures);

    AIFriendsRuntimeConfig config;
    config.display.mode = DisplayMode::Floating;
    config.display.floatingAlwaysOnTop = false;
    config.startup.enabled = false;
    Expect(
        RuntimeTuningStore::Save(configPath, config),
        "Floating config saves",
        failures);
    loaded = RuntimeTuningStore::Load(configPath, legacyPath, fallback);
    Expect(
        loaded.display.mode == DisplayMode::Floating
            && !loaded.display.floatingAlwaysOnTop,
        "Floating config with topmost off reloads",
        failures);

    config.display.mode = DisplayMode::Desktop;
    config.display.floatingAlwaysOnTop = true;
    config.startup.enabled = true;
    Expect(
        RuntimeTuningStore::Save(configPath, config),
        "Desktop and startup config saves",
        failures);
    loaded = RuntimeTuningStore::Load(configPath, legacyPath, fallback);
    Expect(
        loaded.display.mode == DisplayMode::Desktop,
        "Desktop config reloads",
        failures);
    Expect(
        loaded.display.floatingAlwaysOnTop,
        "Floating topmost true reloads independently of display mode",
        failures);
    Expect(
        loaded.startup.enabled,
        "startup intent reloads",
        failures);

    const ConsumerSettings consumerSettings{
        ConsumerAiMode::Local,
        ConsumerVoiceMode::Default,
        ConsumerProactiveLevel::Normal,
        ConsumerDisplayMode::Floating,
        ConsumerStartupMode::Disabled,
        true,
    };
    ConsumerSettingsMapper::Apply(consumerSettings, config);
    Expect(
        RuntimeTuningStore::Save(configPath, config),
        "consumer display and startup settings save",
        failures);
    loaded = RuntimeTuningStore::Load(configPath, legacyPath, fallback);
    const ConsumerSettings reloadedSettings =
        ConsumerSettingsMapper::Read(loaded);
    Expect(
        reloadedSettings.displayMode == consumerSettings.displayMode
            && reloadedSettings.startupMode == consumerSettings.startupMode
            && reloadedSettings.floatingAlwaysOnTop,
        "consumer display, startup, and Floating topmost settings reload consistently",
        failures);

    const std::string futureConfig =
        R"({"schemaVersion":3,"display":{"floatingAlwaysOnTop":true},"futureValue":"keep"})";
    WriteTextFile(configPath, futureConfig);
    loaded = RuntimeTuningStore::Load(configPath, legacyPath, fallback);
    Expect(
        loaded.schemaVersion == 3,
        "unknown future schema remains marked unsupported",
        failures);
    Expect(
        !RuntimeTuningStore::Save(configPath, loaded)
            && ReadTextFile(configPath) == futureConfig,
        "unknown future schema cannot be overwritten by this version",
        failures);

    config.display.mode = static_cast<DisplayMode>(999);
    config.Validate();
    Expect(
        config.display.mode == DisplayMode::Floating,
        "invalid in-memory display mode validates to Floating",
        failures);
}

void VerifyAutoStartup(int& failures)
{
    std::optional<std::wstring> currentCommand;
    int writeCount = 0;
    int removeCount = 0;
    const AutoStartupSystemOperations operations{
        [&currentCommand](std::optional<std::wstring>& value)
        {
            value = currentCommand;
            return true;
        },
        [&currentCommand, &writeCount](std::wstring_view value)
        {
            currentCommand = std::wstring(value);
            ++writeCount;
            return true;
        },
        [&currentCommand, &removeCount]
        {
            currentCommand.reset();
            ++removeCount;
            return true;
        },
    };
    const std::filesystem::path executablePath =
        LR"(C:\Program Files\AI 朋友\AIFriendsCharacterHost.exe)";
    const std::wstring expectedCommand =
        L"\"C:\\Program Files\\AI 朋友\\AIFriendsCharacterHost.exe\"";

    Expect(
        AutoStartup::BuildCommandLine(executablePath) == expectedCommand,
        "startup command quotes space and Unicode path",
        failures);
    Expect(
        AutoStartup::Apply(true, executablePath, operations),
        "startup Enabled applies",
        failures);
    Expect(
        currentCommand == expectedCommand && writeCount == 1,
        "startup Enabled writes exact command",
        failures);
    Expect(
        AutoStartup::Apply(true, executablePath, operations)
            && writeCount == 1,
        "matching startup state is idempotent",
        failures);
    Expect(
        AutoStartup::Apply(false, executablePath, operations),
        "startup Disabled applies",
        failures);
    Expect(
        !currentCommand.has_value() && removeCount == 1,
        "startup Disabled removes command",
        failures);

    const AutoStartupSystemOperations failingOperations{
        [](std::optional<std::wstring>& value)
        {
            value.reset();
            return true;
        },
        [](std::wstring_view)
        {
            return false;
        },
        []
        {
            return true;
        },
    };
    Expect(
        !AutoStartup::Apply(true, executablePath, failingOperations),
        "startup system write failure is returned",
        failures);
}
}

int main()
{
    int failures = 0;

    AIFriendsRuntimeConfig config;
    Expect(
        AIFriendsRuntimeConfig::CurrentSchemaVersion == 2
            && config.schemaVersion == 2
            && !config.display.floatingAlwaysOnTop,
        "schema v2 defaults Floating topmost to false",
        failures);
    Expect(
        ConsumerSettingsMapper::ReadAiMode(config) == ConsumerAiMode::Local,
        "default AI mode is Local",
        failures);

    config.dialogue.provider = ChatProvider::DeepSeek;
    config.dialogue.ollama.model = L"local-model";
    ConsumerSettingsMapper::ApplyAiMode(ConsumerAiMode::Local, config);
    Expect(
        config.dialogue.provider == ChatProvider::Ollama,
        "Local maps to Ollama",
        failures);
    Expect(
        config.dialogue.ollama.model == L"local-model",
        "Local preserves provider details",
        failures);

    config.dialogue.deepSeek.model = L"deepseek-v4-pro";
    ConsumerSettingsMapper::ApplyAiMode(ConsumerAiMode::Byok, config);
    Expect(
        config.dialogue.provider == ChatProvider::DeepSeek,
        "BYOK maps to DeepSeek",
        failures);
    Expect(
        config.dialogue.deepSeek.model == L"deepseek-v4-pro",
        "BYOK preserves provider details",
        failures);

    config = AIFriendsRuntimeConfig{};
    Expect(
        ConsumerSettingsMapper::ReadVoiceMode(config)
            == ConsumerVoiceMode::Default,
        "default voice is recognized",
        failures);

    config.voice.modelDir = LR"(D:\Voice\CustomModel)";
    config.voice.temperature = 1.1f;
    config.voice.topK = 77;
    config.voice.codecChunkFrames = 12;
    config.voice.seed = 9876;
    ConsumerSettingsMapper::ApplyVoiceMode(ConsumerVoiceMode::Off, config);
    Expect(!config.voice.enabled, "voice Off disables voice", failures);
    Expect(
        config.voice.modelDir == LR"(D:\Voice\CustomModel)"
            && config.voice.temperature == 1.1f
            && config.voice.topK == 77
            && config.voice.codecChunkFrames == 12
            && config.voice.seed == 9876,
        "voice Off preserves advanced settings",
        failures);
    ConsumerSettingsMapper::ApplyVoiceMode(ConsumerVoiceMode::Custom, config);
    Expect(
        config.voice.enabled
            && ConsumerSettingsMapper::ReadVoiceMode(config)
                == ConsumerVoiceMode::Custom,
        "voice Custom re-enables preserved settings",
        failures);

    ConsumerSettingsMapper::ApplyVoiceMode(ConsumerVoiceMode::Default, config);
    Expect(
        ConsumerSettingsMapper::ReadVoiceMode(config)
            == ConsumerVoiceMode::Default,
        "Default voice preset round trip",
        failures);
    config.voice.temperature += 0.00005f;
    Expect(
        ConsumerSettingsMapper::ReadVoiceMode(config)
            == ConsumerVoiceMode::Default,
        "voice float round-trip noise keeps Default",
        failures);
    config.voice.temperature += 0.01f;
    Expect(
        ConsumerSettingsMapper::ReadVoiceMode(config)
            == ConsumerVoiceMode::Custom,
        "advanced voice change is Custom",
        failures);

    VerifyProactivePreset(ConsumerProactiveLevel::Quiet, 45, 240, 2, failures);
    VerifyProactivePreset(ConsumerProactiveLevel::Normal, 20, 90, 4, failures);
    VerifyProactivePreset(ConsumerProactiveLevel::Active, 10, 45, 8, failures);

    config = AIFriendsRuntimeConfig{};
    config.proactive.cooldownMinutes = 91;
    Expect(
        ConsumerSettingsMapper::ReadProactiveLevel(config)
            == ConsumerProactiveLevel::Custom,
        "advanced proactive change is Custom",
        failures);
    ConsumerSettingsMapper::ApplyProactiveLevel(
        ConsumerProactiveLevel::Custom,
        config);
    Expect(
        config.proactive.cooldownMinutes == 91,
        "Custom proactive settings are preserved",
        failures);

    config = AIFriendsRuntimeConfig{};
    Expect(
        ConsumerSettingsMapper::ReadDisplayMode(config)
            == ConsumerDisplayMode::Floating,
        "default display mode is Floating",
        failures);
    ConsumerSettingsMapper::ApplyDisplayMode(
        ConsumerDisplayMode::Desktop,
        config);
    Expect(
        config.display.mode == DisplayMode::Desktop
            && ConsumerSettingsMapper::ReadDisplayMode(config)
                == ConsumerDisplayMode::Desktop,
        "Desktop display mode maps both ways",
        failures);
    ConsumerSettingsMapper::ApplyFloatingAlwaysOnTop(true, config);
    Expect(
        config.display.floatingAlwaysOnTop
            && ConsumerSettingsMapper::ReadFloatingAlwaysOnTop(config),
        "Floating topmost maps both ways",
        failures);
    ConsumerSettingsMapper::ApplyFloatingAlwaysOnTop(false, config);
    Expect(
        !config.display.floatingAlwaysOnTop
            && !ConsumerSettingsMapper::ReadFloatingAlwaysOnTop(config),
        "Floating topmost false maps both ways",
        failures);
    Expect(
        FloatingZOrderPolicy::Resolve(true) == HWND_TOPMOST
            && FloatingZOrderPolicy::Resolve(false) == HWND_NOTOPMOST,
        "Floating z-order policy maps on and off to explicit Win32 bands",
        failures);
    ConsumerSettingsMapper::ApplyStartupMode(
        ConsumerStartupMode::Enabled,
        config);
    Expect(
        config.startup.enabled
            && ConsumerSettingsMapper::ReadStartupMode(config)
                == ConsumerStartupMode::Enabled,
        "startup Enabled maps both ways",
        failures);

    const ConsumerSettings settings{
        ConsumerAiMode::Byok,
        ConsumerVoiceMode::Off,
        ConsumerProactiveLevel::Active,
        ConsumerDisplayMode::Desktop,
        ConsumerStartupMode::Enabled,
        true,
    };
    ConsumerSettingsMapper::Apply(settings, config);
    const ConsumerSettings mapped = ConsumerSettingsMapper::Read(config);
    Expect(mapped.aiMode == settings.aiMode, "unified AI mapping", failures);
    Expect(mapped.voiceMode == settings.voiceMode, "unified voice mapping", failures);
    Expect(
        mapped.proactiveLevel == settings.proactiveLevel,
        "unified proactive mapping",
        failures);
    Expect(
        mapped.displayMode == settings.displayMode,
        "unified display mapping",
        failures);
    Expect(
        mapped.startupMode == settings.startupMode,
        "unified startup mapping",
        failures);
    Expect(
        mapped.floatingAlwaysOnTop == settings.floatingAlwaysOnTop,
        "unified Floating topmost mapping",
        failures);

    VerifyDisplayPersistence(failures);
    VerifyAutoStartup(failures);

    if (failures == 0)
    {
        std::cout << "Consumer Settings Core tests passed.\n";
    }
    return failures == 0 ? 0 : 1;
}
