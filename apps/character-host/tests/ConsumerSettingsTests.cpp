#include "settings/ConsumerSettings.h"
#include "chat/DeepSeekModelList.h"
#include "platform/windows/AutoStartup.h"
#include "presentation/FloatingZOrderPolicy.h"
#include "tuning/RuntimeTuningStore.h"
#include "character/CharacterAppearanceCatalog.h"
#include "character/CharacterExpression.h"
#include "controlcenter/ControlCenterTuning.h"

#include <Windows.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>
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

void VerifyDeepSeekModelDiscovery(int& failures)
{
    const auto models = ParseDeepSeekModelList(R"({"object":"list","id":"ignored-root-id","data":[
        {"id":"deepseek-v4-pro","object":"model","owned_by":"deepseek"},
        {"id":"deepseek-flash","metadata":{"id":"ignored-nested-id"}},
        {"id":"future-model-id"},{"id":"deepseek-flash"}]})");
    Expect(models == std::vector<std::wstring>{L"deepseek-flash", L"deepseek-v4-pro", L"future-model-id"},
        "discovery reads new API ids, ignores metadata and removes duplicates", failures);
    Expect(ParseDeepSeekModelList(R"({"data":[]})").empty(),
        "empty successful API lists do not invent models", failures);
    for (const auto response : {R"({"error":{"message":"unauthorized"}})", R"({"data":{}})",
        R"({"data":[{"id":42}]})", R"({"data":[{"id":""}]})", R"({"data":[{}]})",
        R"({"data":[{"id":"bad\u0000id"}]})", R"({"data":[{"id":"bad\nid"}]})", "invalid json"})
    {
        bool rejected = false;
        try { (void)ParseDeepSeekModelList(response); }
        catch (const std::exception&) { rejected = true; }
        Expect(rejected, "malformed API responses fail instead of replacing the model list", failures);
    }

    TemporaryDirectory directory;
    const auto configPath = directory.GetPath() / L"deepseek_runtime.json";
    const auto legacyPath = directory.GetPath() / L"character_tuning.json";
    AIFriendsRuntimeConfig config;
    config.dialogue.provider = ChatProvider::DeepSeek;
    for (const auto model : {L"deepseek-flash", L"future-model-id", L"deepseek-v4-flash", L"deepseek-v4-pro"})
    {
        config.dialogue.deepSeek.model = model;
        config.Validate();
        Expect(config.dialogue.deepSeek.model == model,
            "validation preserves current, future and legacy model selections", failures);
        Expect(RuntimeTuningStore::Save(configPath, config), "DeepSeek model settings save", failures);
        const auto loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, {});
        Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
            && loaded.config.dialogue.provider == ChatProvider::DeepSeek
            && loaded.config.dialogue.deepSeek.model == model,
            "discovered DeepSeek models survive saving and restarting", failures);
    }
    config.dialogue.deepSeek.model.clear();
    config.Validate();
    Expect(config.dialogue.deepSeek.model == L"deepseek-flash",
        "missing model names use the current Flash alias", failures);
}

void VerifyCharacterAppearancePersistence(int& failures)
{
    TemporaryDirectory directory;
    const auto configPath = directory.GetPath() / L"appearance_runtime.json";
    const auto legacyPath = directory.GetPath() / L"character_tuning.json";
    AIFriendsRuntimeConfig fallback;
    Expect(IsKnownCharacterAppearance(L"cafe_pixel_detailed_v1")
        && IsKnownCharacterAppearance(L"cafe_pixel_simple_v1"),
        "both cafe pixel IDs participate in the persisted appearance catalog", failures);

    // An existing schema-v2 file must gain the feature defaults while retaining placement.
    WriteTextFile(configPath,
        R"({"schemaVersion":2,"character":{"placement":{"x":512,"y":768,"scale":0.4}}})");
    auto result = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(result.status == RuntimeTuningLoadStatus::Loaded
        && result.config.character.appearanceId == L"chibi_v1"
        && result.config.character.posesEnabled
        && result.config.character.effectsEnabled
        && result.config.character.ambientMotionEnabled
        && result.config.character.placement.x == 512.0f
        && result.config.character.placement.y == 768.0f,
        "existing character settings retain placement and receive compatible visual defaults", failures);

    for (const auto& appearance : GetCharacterAppearances())
    {
        auto config = result.config;
        config.character.appearanceId = appearance.id;
        config.character.posesEnabled = false;
        config.character.effectsEnabled = false;
        config.character.ambientMotionEnabled = false;
        Expect(RuntimeTuningStore::Save(configPath, config), "appearance settings save", failures);
        const auto loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
        Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
            && loaded.config.character.appearanceId == appearance.id
            && !loaded.config.character.posesEnabled
            && !loaded.config.character.effectsEnabled
            && !loaded.config.character.ambientMotionEnabled,
            "every available appearance and disabled visual preferences survive a restart", failures);
    }

    Expect(IsKnownCharacterAppearance(L"walk_3d_trial_v1")
        && FindCharacterAppearance(L"walk_3d_trial_v1") != nullptr,
        "the 3D trial is selectable through the same appearance catalog as cream", failures);
    auto appearanceSwitch = result.config;
    appearanceSwitch.voice.enabled = true;
    appearanceSwitch.voice.modelDir = LR"(D:\Voice\Preserved3DTestModel)";
    appearanceSwitch.voice.seed = 9876;
    appearanceSwitch.voice.topK = 77;
    appearanceSwitch.character.placement.scale = 0.4f;
    appearanceSwitch.roam.walkFrameDurationMs = 90;
    appearanceSwitch.roam.speedMinDipPerSecond = 80.0f;
    appearanceSwitch.roam.speedMaxDipPerSecond = 100.0f;
    for (const auto appearance : {L"walk_3d_trial_v1", L"cream_knit_v1", L"winter_v1", L"christmas_v1"})
    {
        appearanceSwitch.character.appearanceId = appearance;
        appearanceSwitch.Validate();
        Expect(appearanceSwitch.character.appearanceId == appearance,
            "validation preserves the selected walking appearance", failures);
        Expect(RuntimeTuningStore::Save(configPath, appearanceSwitch),
            "switching walking appearances saves successfully", failures);
        const auto loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
        Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
            && loaded.config.character.appearanceId == appearance
            && loaded.config.character.placement.scale == 0.4f,
            "walking appearances retain their requested placement on restart", failures);
        Expect(loaded.config.voice.enabled
            && loaded.config.voice.modelDir == appearanceSwitch.voice.modelDir
            && loaded.config.voice.seed == 9876 && loaded.config.voice.topK == 77,
            "changing appearance does not replace or reset the existing TTS settings", failures);
        Expect(loaded.config.roam.walkFrameDurationMs == 90
            && loaded.config.roam.speedMinDipPerSecond == 80.0f
            && loaded.config.roam.speedMaxDipPerSecond == 100.0f,
            "3D profile selection leaves legacy roam preferences intact for switching back", failures);
    }

    for (const std::string_view invalid : {
        R"({"schemaVersion":2,"character":{"appearanceId":"../outside"}})",
        R"({"schemaVersion":2,"character":{"appearanceId":37}})",
        R"({"schemaVersion":2,"character":{"posesEnabled":"true"}})",
        R"({"schemaVersion":2,"character":{"effectsEnabled":1}})",
        R"({"schemaVersion":2,"character":{"ambientMotionEnabled":null}})"})
    {
        WriteTextFile(configPath, invalid);
        const auto invalidResult = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
        Expect(invalidResult.status == RuntimeTuningLoadStatus::Corrupt
            && invalidResult.config.character.appearanceId == L"chibi_v1"
            && ReadTextFile(configPath) == invalid,
            "invalid visual configuration is rejected without overwriting the source", failures);
    }

    auto config = CharacterTuningConfig::Defaults();
    config.appearanceId = L"unknown-appearance";
    config.posesEnabled = false;
    config.Validate();
    Expect(config.appearanceId == L"chibi_v1" && !config.posesEnabled,
        "invalid in-memory appearance uses the classic fallback without enabling poses", failures);

    std::filesystem::remove(configPath);
    WriteTextFile(legacyPath, R"({"placement":{"x":256,"y":640,"scale":0.5}})");
    const auto migrated = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(migrated.status == RuntimeTuningLoadStatus::Migrated
        && migrated.config.character.appearanceId == L"chibi_v1"
        && migrated.config.character.placement.x == 256.0f,
        "legacy placement-only file imports with the classic appearance", failures);
}

void VerifyDesktopLifePersistence(int& failures)
{
    TemporaryDirectory directory;
    const auto configPath = directory.GetPath() / L"desktop_life_runtime.json";
    const auto legacyPath = directory.GetPath() / L"missing_character_tuning.json";
    const auto fallback = AIFriendsRuntimeConfig::BuiltInDefaults();
    WriteTextFile(configPath,
        R"({"schemaVersion":2,"desktop":{"targetMonitorDevice":"existing-monitor"},"character":{"appearanceId":"winter_v1"},"voice":{"enabled":false,"volume":0.65}})");
    auto loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
        && loaded.config.desktop.sceneId == DesktopRuntimeConfig::StaticSceneId
        && !loaded.config.desktop.IsCloseSofaScene()
        && loaded.config.desktop.videoAutoplay
        && loaded.config.desktop.targetMonitorDevice == L"existing-monitor"
        && loaded.config.character.appearanceId == L"winter_v1",
        "an existing installation receives static desktop defaults without changing its appearance or monitor", failures);

    auto config = loaded.config;
    config.desktop.sceneId = DesktopRuntimeConfig::RealisticReadingSceneId;
    config.desktop.videoAutoplay = false;
    config.display.mode = DisplayMode::Desktop;
    Expect(RuntimeTuningStore::Save(configPath, config), "desktop life preferences save", failures);
    loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
        && loaded.config.desktop.sceneId == DesktopRuntimeConfig::RealisticReadingSceneId
        && !loaded.config.desktop.IsCloseSofaScene()
        && !loaded.config.desktop.videoAutoplay && loaded.config.display.mode == DisplayMode::Desktop,
        "the selected realistic scene and paused-on-entry preference survive a restart", failures);
    Expect(loaded.config.desktop.targetMonitorDevice == L"existing-monitor"
        && loaded.config.character.appearanceId == L"winter_v1"
        && !loaded.config.voice.enabled && loaded.config.voice.volume == 0.65f,
        "desktop life changes preserve the existing monitor, character and voice preferences", failures);

    config = loaded.config;
    config.desktop.sceneId = DesktopRuntimeConfig::RealisticSofaSceneId;
    Expect(config.desktop.IsRealisticScene()
        && RuntimeTuningStore::Save(configPath, config), "the sofa scene is a supported realistic preference", failures);
    loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
        && loaded.config.desktop.sceneId == DesktopRuntimeConfig::RealisticSofaSceneId
        && !loaded.config.desktop.IsCloseSofaScene()
        && loaded.config.desktop.IsRealisticScene() && !loaded.config.desktop.videoAutoplay
        && loaded.config.desktop.targetMonitorDevice == L"existing-monitor"
        && loaded.config.character.appearanceId == L"winter_v1"
        && !loaded.config.voice.enabled && loaded.config.voice.volume == 0.65f,
        "the sofa scene survives restart and preserves playback, monitor, character and voice preferences", failures);

    config = loaded.config;
    config.desktop.sceneId = DesktopRuntimeConfig::RealisticSofaCloseSceneId;
    Expect(config.desktop.IsRealisticScene()
        && RuntimeTuningStore::Save(configPath, config), "the close sofa scene is a supported realistic preference", failures);
    loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
        && loaded.config.desktop.sceneId == DesktopRuntimeConfig::RealisticSofaCloseSceneId
        && loaded.config.desktop.IsCloseSofaScene()
        && loaded.config.desktop.IsRealisticScene() && !loaded.config.desktop.videoAutoplay
        && loaded.config.desktop.targetMonitorDevice == L"existing-monitor"
        && loaded.config.character.appearanceId == L"winter_v1"
        && !loaded.config.voice.enabled && loaded.config.voice.volume == 0.65f,
        "the close sofa scene survives restart and preserves playback, monitor, character and voice preferences", failures);

    config = loaded.config;
    config.desktop.sceneId = DesktopRuntimeConfig::RealisticXiaomianSofaSceneId;
    Expect(config.desktop.IsRealisticScene()
        && RuntimeTuningStore::Save(configPath, config), "the Xiaomian sofa scene is a supported realistic preference", failures);
    loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
        && loaded.config.desktop.sceneId == DesktopRuntimeConfig::RealisticXiaomianSofaSceneId
        && loaded.config.desktop.IsCloseSofaScene()
        && loaded.config.desktop.IsRealisticScene() && !loaded.config.desktop.videoAutoplay
        && loaded.config.desktop.targetMonitorDevice == L"existing-monitor"
        && loaded.config.character.appearanceId == L"winter_v1"
        && !loaded.config.voice.enabled && loaded.config.voice.volume == 0.65f,
        "the Xiaomian sofa scene survives restart and preserves playback, monitor, character and voice preferences", failures);

    config = loaded.config;
    config.desktop.sceneId = DesktopRuntimeConfig::CartoonXiaomianSofaSceneId;
    Expect(config.desktop.IsVideoScene() && !config.desktop.IsRealisticScene()
        && config.desktop.IsCloseSofaScene() && RuntimeTuningStore::Save(configPath, config),
        "cartoon sofa is a supported video scene without being classified as realistic", failures);
    loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
        && loaded.config.desktop.sceneId == DesktopRuntimeConfig::CartoonXiaomianSofaSceneId
        && loaded.config.desktop.IsVideoScene() && loaded.config.desktop.IsCloseSofaScene()
        && !loaded.config.desktop.IsRealisticScene() && !loaded.config.desktop.videoAutoplay
        && loaded.config.desktop.targetMonitorDevice == L"existing-monitor"
        && loaded.config.character.appearanceId == L"winter_v1"
        && !loaded.config.voice.enabled && loaded.config.voice.volume == 0.65f,
        "cartoon sofa selection survives restart without changing unrelated preferences", failures);

    config = loaded.config;
    config.desktop.sceneId = DesktopRuntimeConfig::StaticSceneId;
    config.desktop.videoAutoplay = true;
    Expect(RuntimeTuningStore::Save(configPath, config), "returning to the static desktop saves", failures);
    loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
        && loaded.config.desktop.sceneId == DesktopRuntimeConfig::StaticSceneId
        && !loaded.config.desktop.IsRealisticScene() && !loaded.config.desktop.IsVideoScene()
        && loaded.config.desktop.videoAutoplay,
        "returning to static accompaniment also survives a restart", failures);

    WriteTextFile(configPath,
        R"({"schemaVersion":2,"desktop":{"sceneId":"unknown-scene","videoAutoplay":false,"targetMonitorDevice":"existing-monitor"},"character":{"appearanceId":"winter_v1"},"voice":{"enabled":false,"volume":0.65}})");
    loaded = RuntimeTuningStore::LoadWithStatus(configPath, legacyPath, fallback);
    Expect(loaded.status == RuntimeTuningLoadStatus::Loaded
        && loaded.config.desktop.sceneId == DesktopRuntimeConfig::StaticSceneId
        && !loaded.config.desktop.videoAutoplay
        && loaded.config.desktop.targetMonitorDevice == L"existing-monitor"
        && loaded.config.character.appearanceId == L"winter_v1"
        && !loaded.config.voice.enabled && loaded.config.voice.volume == 0.65f,
        "an unknown scene falls back to static without discarding unrelated saved preferences", failures);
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

void VerifyCafePixelMetadata(int& failures)
{
    ControlCenterTuningContext context;
    for (const auto& appearance : GetCharacterAppearances())
    {
        const auto id = appearance.id;
        if (!IsPixelAppearance(id)) continue;
        AIFriendsRuntimeConfig config;
        config.character.effectsEnabled = true;
        config.voice.volume = 0.65f;
        const auto selection = MemoryJson::Parse("{\"character.appearanceId\":\""
            + MemoryJson::WideToUtf8(id) + "\"}");
        ControlCenterTuning::ApplyValues("character", selection, config, context);
        Expect(config.character.appearanceId == id && config.character.effectsEnabled
            && config.voice.volume == 0.65f, "UI accepts cafe IDs without resetting existing preferences", failures);
        const auto metadata = ControlCenterTuning::Serialize("character", config, context);
        const auto actionsStart = metadata.find("\"actions\":") + std::string_view("\"actions\":").size();
        const auto actionsEnd = metadata.find(",\"modelsLoading\":", actionsStart);
        const auto actions = MemoryJson::Parse(metadata.substr(actionsStart, actionsEnd - actionsStart));
        std::set<std::string> expressionIds;
        unsigned int walkingActions = 0;
        for (const auto& action : actions.values)
        {
            const auto* actionId = action.FindMember("id");
            const auto* category = action.FindMember("category");
            if (!actionId || !category) throw std::runtime_error("Tuning action metadata is incomplete.");
            if (category->stringValue == "expression") expressionIds.insert(actionId->stringValue);
            if (actionId->stringValue.starts_with("animation:walk_")) ++walkingActions;
            Expect(!actionId->stringValue.starts_with("effect.") && !actionId->stringValue.starts_with("pose."),
                "cafe UI offers no unavailable smooth-art overlays or poses", failures);
        }
        Expect(expressionIds.size() == 11 && walkingActions == 8,
            "cafe UI offers exactly eleven real expressions and eight walking directions", failures);
        for (const auto& expression : CharacterExpressions)
            Expect(expressionIds.contains(std::string(expression.id))
                == (expression.expression <= CharacterExpression::Curious),
                "internal expression fallbacks are not presented as additional cafe artwork", failures);
        const auto effectStart = metadata.find("{\"key\":\"character.effectsEnabled\"");
        const auto effectEnd = metadata.find('}', effectStart);
        const auto effectField = MemoryJson::Parse(metadata.substr(effectStart, effectEnd - effectStart + 1));
        Expect(!effectField.FindMember("enabled")->booleanValue && effectField.FindMember("value")->booleanValue
            && config.character.effectsEnabled, "unavailable effects are disabled in UI without changing the saved preference", failures);
    }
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
    VerifyDeepSeekModelDiscovery(failures);
    VerifyCharacterAppearancePersistence(failures);
    VerifyCafePixelMetadata(failures);
    VerifyDesktopLifePersistence(failures);
    VerifyAutoStartup(failures);

    if (failures == 0)
    {
        std::cout << "Consumer Settings Core tests passed.\n";
    }
    return failures == 0 ? 0 : 1;
}
