#include "platform/windows/ApplicationPaths.h"
#include "platform/windows/LocalAppDataPaths.h"
#include "settings/ConsumerSettings.h"
#include "tuning/RuntimeTuningStore.h"

#include <Windows.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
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
            / (L"AIFriendsDistributionTests-"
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

    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

    [[nodiscard]] const std::filesystem::path& GetPath() const noexcept
    {
        return path_;
    }

private:
    std::filesystem::path path_;
};

class CurrentDirectoryGuard final
{
public:
    explicit CurrentDirectoryGuard(const std::filesystem::path& nextDirectory)
        : originalDirectory_(std::filesystem::current_path())
    {
        std::filesystem::current_path(nextDirectory);
    }

    ~CurrentDirectoryGuard()
    {
        std::error_code error;
        std::filesystem::current_path(originalDirectory_, error);
    }

    CurrentDirectoryGuard(const CurrentDirectoryGuard&) = delete;
    CurrentDirectoryGuard& operator=(const CurrentDirectoryGuard&) = delete;

private:
    std::filesystem::path originalDirectory_;
};

void WriteTextFile(
    const std::filesystem::path& path,
    std::string_view content = {})
{
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output)
    {
        throw std::runtime_error("Could not create a Distribution test file.");
    }
    output << content;
    if (!output)
    {
        throw std::runtime_error("Could not write a Distribution test file.");
    }
}

void VerifyInstallLayout(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path installRoot =
        directory.GetPath() / L"installed" / L"AIFriendsNext";
    const std::filesystem::path executablePath =
        installRoot / L"AIFriendsCharacterHost.exe";
    const std::filesystem::path userDataRoot =
        directory.GetPath() / L"local" / L"AIFriendsNext";
    const ApplicationPaths paths =
        CreateApplicationPaths(executablePath, userDataRoot);

    Expect(
        paths.executablePath == executablePath,
        "executable path is retained",
        failures);
    Expect(
        paths.installRoot == executablePath.parent_path(),
        "InstallRoot comes from the executable parent",
        failures);
    Expect(
        paths.assetsDirectory == installRoot / L"assets",
        "assets resolve below InstallRoot",
        failures);
    Expect(
        paths.ttsWorkerDirectory == installRoot / L"workers" / L"tts",
        "TTS worker directory resolves below InstallRoot",
        failures);
    Expect(
        paths.ttsWorkerScriptPath
            == installRoot / L"workers" / L"tts" / L"worker_main.py",
        "worker_main.py resolves below InstallRoot",
        failures);
}

void VerifyConfiguredPathResolution(int& failures)
{
    const std::filesystem::path installRoot = LR"(D:\Apps\AIFriendsNext)";
    const std::filesystem::path relativeModel =
        LR"(runtime\tts\models\Qwen3-TTS-12Hz-1.7B-Base)";
    const std::filesystem::path absoluteModel =
        LR"(E:\SharedModels\Qwen3-TTS-12Hz-1.7B-Base)";

    Expect(
        ResolveInstallRelativePath(installRoot, relativeModel)
            == (installRoot / relativeModel).lexically_normal(),
        "relative TTS path resolves against InstallRoot",
        failures);
    Expect(
        ResolveInstallRelativePath(installRoot, absoluteModel)
            == absoluteModel,
        "absolute TTS path remains absolute and unchanged",
        failures);
    Expect(
        ResolveInstallRelativePath(installRoot, {}).empty(),
        "empty TTS path remains empty",
        failures);
}

void VerifyFreshDefaults(int& failures)
{
    const AIFriendsRuntimeConfig defaults =
        AIFriendsRuntimeConfig::BuiltInDefaults();
    const std::array<std::filesystem::path, 4> paths{
        defaults.voice.modelsRoot,
        defaults.voice.modelDir,
        defaults.voice.benchmarkDir,
        defaults.voice.voiceProfile.referenceWav};

    bool allPathsAreDistributionRelative = true;
    bool containsDeveloperPath = false;
    for (const std::filesystem::path& path : paths)
    {
        allPathsAreDistributionRelative =
            allPathsAreDistributionRelative && path.is_relative();
        const std::wstring value = path.wstring();
        containsDeveloperPath = containsDeveloperPath
            || value.find(LR"(C:\AI\)") != std::wstring::npos
            || value.find(LR"(C:\Projects\)") != std::wstring::npos;
    }

    Expect(
        allPathsAreDistributionRelative,
        "fresh voice defaults are distribution-relative",
        failures);
    Expect(
        !containsDeveloperPath,
        "fresh voice defaults contain no C:\\AI or C:\\Projects dependency",
        failures);
    Expect(
        defaults.voice.modelsRoot == LR"(runtime\tts\models)"
            && defaults.voice.modelDir
                == LR"(runtime\tts\models\Qwen3-TTS-12Hz-1.7B-Base)"
            && defaults.voice.benchmarkDir == LR"(runtime\tts\benchmark)"
            && defaults.voice.voiceProfile.referenceWav
                == LR"(runtime\tts\voices\xiaomian\clone_2.wav)",
        "fresh voice defaults use the distribution runtime layout",
        failures);
}

void VerifyLegacyAbsoluteConfig(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path configPath =
        directory.GetPath() / L"runtime_tuning.json";
    WriteTextFile(
        configPath,
        R"json({
  "schemaVersion": 2,
  "voice": {
    "modelsRoot": "C:\\AI\\Qwen3-TTS\\models",
    "modelDir": "C:\\AI\\Qwen3-TTS\\models\\Qwen3-TTS-12Hz-1.7B-Base",
    "benchmarkDir": "C:\\AI\\Qwen3-TTS\\benchmark",
    "voiceProfile": {
      "referenceWav": "C:\\AI\\Qwen3-TTS\\benchmark\\clone_2.wav"
    }
  }
})json");

    const AIFriendsRuntimeConfig loaded = RuntimeTuningStore::Load(
        configPath,
        directory.GetPath() / L"missing_character_tuning.json",
        AIFriendsRuntimeConfig::BuiltInDefaults());
    Expect(
        loaded.schemaVersion == AIFriendsRuntimeConfig::CurrentSchemaVersion,
        "legacy absolute config remains on schemaVersion 2",
        failures);
    Expect(
        loaded.voice.modelsRoot == LR"(C:\AI\Qwen3-TTS\models)"
            && loaded.voice.modelDir
                == LR"(C:\AI\Qwen3-TTS\models\Qwen3-TTS-12Hz-1.7B-Base)"
            && loaded.voice.benchmarkDir == LR"(C:\AI\Qwen3-TTS\benchmark)"
            && loaded.voice.voiceProfile.referenceWav
                == LR"(C:\AI\Qwen3-TTS\benchmark\clone_2.wav)",
        "legacy absolute TTS paths load without migration or rewriting",
        failures);
}

void VerifyLegacyDefaultVoice(int& failures)
{
    AIFriendsRuntimeConfig config = AIFriendsRuntimeConfig::BuiltInDefaults();
    config.voice.modelsRoot = LR"(C:\AI\Qwen3-TTS\models)";
    config.voice.modelDir =
        LR"(C:\AI\Qwen3-TTS\models\Qwen3-TTS-12Hz-1.7B-Base)";
    config.voice.benchmarkDir = LR"(C:\AI\Qwen3-TTS\benchmark)";
    config.voice.voiceProfile.referenceWav =
        LR"(C:\AI\Qwen3-TTS\benchmark\clone_2.wav)";

    Expect(
        ConsumerSettingsMapper::ReadVoiceMode(config)
            == ConsumerVoiceMode::Default,
        "legacy built-in TTS paths still map to Default Voice",
        failures);
}

void VerifyPythonResolution(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path userDataRoot =
        directory.GetPath() / L"local" / L"AIFriendsNext";

    const ApplicationPaths environmentPaths = CreateApplicationPaths(
        directory.GetPath() / L"environment" / L"AIFriendsCharacterHost.exe",
        userDataRoot);
    const std::filesystem::path environmentPython =
        directory.GetPath() / L"external-python" / L"python.exe";
    WriteTextFile(environmentPaths.packagedPythonExecutable);
    WriteTextFile(environmentPython);
    Expect(
        ResolveTtsPythonExecutable(environmentPaths, environmentPython)
            == environmentPython,
        "Python environment override wins over packaged Python",
        failures);

    const ApplicationPaths packagedPaths = CreateApplicationPaths(
        directory.GetPath() / L"packaged" / L"AIFriendsCharacterHost.exe",
        userDataRoot);
    WriteTextFile(packagedPaths.packagedPythonExecutable);
    Expect(
        ResolveTtsPythonExecutable(packagedPaths, {})
            == packagedPaths.packagedPythonExecutable,
        "packaged Python is selected without an environment override",
        failures);

    Expect(
        ResolveTtsPythonExecutable(
            packagedPaths,
            directory.GetPath() / L"missing-python" / L"python.exe").empty(),
        "missing explicit Python override reports unavailable",
        failures);
}

void VerifyTtsRuntimeAvailability(int& failures)
{
    TemporaryDirectory directory;
    const ApplicationPaths paths = CreateApplicationPaths(
        directory.GetPath() / L"runtime" / L"AIFriendsCharacterHost.exe",
        directory.GetPath() / L"local" / L"AIFriendsNext");
    const std::filesystem::path modelDirectory =
        paths.installRoot / L"runtime" / L"tts" / L"models" / L"model";
    const std::filesystem::path benchmarkDirectory =
        paths.installRoot / L"runtime" / L"tts" / L"benchmark";
    const std::filesystem::path voiceWav =
        paths.installRoot / L"runtime" / L"tts" / L"voices" / L"voice.wav";

    WriteTextFile(paths.packagedPythonExecutable);
    WriteTextFile(paths.ttsWorkerScriptPath);
    std::filesystem::create_directories(modelDirectory);
    std::filesystem::create_directories(benchmarkDirectory);
    WriteTextFile(voiceWav);

    const TtsRuntimePathCheck available = CheckTtsRuntimePaths(
        paths,
        {},
        modelDirectory,
        benchmarkDirectory,
        voiceWav,
        true);
    Expect(
        available.IsAvailable()
            && available.pythonExecutable == paths.packagedPythonExecutable,
        "complete TTS runtime path set is available",
        failures);

    const TtsRuntimePathCheck missingPython = CheckTtsRuntimePaths(
        paths,
        directory.GetPath() / L"missing-python" / L"python.exe",
        modelDirectory,
        benchmarkDirectory,
        voiceWav,
        true);
    Expect(
        missingPython.status == TtsRuntimePathStatus::PythonUnavailable,
        "missing Python returns PythonUnavailable",
        failures);

    const TtsRuntimePathCheck missingModel = CheckTtsRuntimePaths(
        paths,
        {},
        directory.GetPath() / L"missing-model",
        benchmarkDirectory,
        voiceWav,
        true);
    Expect(
        missingModel.status == TtsRuntimePathStatus::ModelDirectoryUnavailable,
        "missing model returns ModelDirectoryUnavailable",
        failures);

    const TtsRuntimePathCheck missingBenchmark = CheckTtsRuntimePaths(
        paths,
        {},
        modelDirectory,
        directory.GetPath() / L"missing-benchmark",
        voiceWav,
        true);
    Expect(
        missingBenchmark.status
            == TtsRuntimePathStatus::BenchmarkDirectoryUnavailable,
        "missing benchmark returns BenchmarkDirectoryUnavailable",
        failures);

    const std::filesystem::path missingVoice =
        directory.GetPath() / L"missing-voice.wav";
    const TtsRuntimePathCheck missingRequiredVoice = CheckTtsRuntimePaths(
        paths,
        {},
        modelDirectory,
        benchmarkDirectory,
        missingVoice,
        true);
    Expect(
        missingRequiredVoice.status == TtsRuntimePathStatus::VoiceWavUnavailable,
        "missing required voice WAV returns VoiceWavUnavailable",
        failures);
    Expect(
        CheckTtsRuntimePaths(
            paths,
            {},
            modelDirectory,
            benchmarkDirectory,
            missingVoice,
            false).IsAvailable(),
        "missing optional voice WAV remains available",
        failures);

    const ApplicationPaths missingWorkerDirectoryPaths = CreateApplicationPaths(
        directory.GetPath() / L"missing-worker" / L"AIFriendsCharacterHost.exe",
        directory.GetPath() / L"local" / L"AIFriendsNext");
    WriteTextFile(missingWorkerDirectoryPaths.packagedPythonExecutable);
    Expect(
        CheckTtsRuntimePaths(
            missingWorkerDirectoryPaths,
            {},
            modelDirectory,
            benchmarkDirectory,
            voiceWav,
            true).status == TtsRuntimePathStatus::WorkerDirectoryUnavailable,
        "missing worker directory returns WorkerDirectoryUnavailable",
        failures);

    const ApplicationPaths missingWorkerScriptPaths = CreateApplicationPaths(
        directory.GetPath() / L"missing-script" / L"AIFriendsCharacterHost.exe",
        directory.GetPath() / L"local" / L"AIFriendsNext");
    WriteTextFile(missingWorkerScriptPaths.packagedPythonExecutable);
    std::filesystem::create_directories(
        missingWorkerScriptPaths.ttsWorkerDirectory);
    Expect(
        CheckTtsRuntimePaths(
            missingWorkerScriptPaths,
            {},
            modelDirectory,
            benchmarkDirectory,
            voiceWav,
            true).status == TtsRuntimePathStatus::WorkerScriptUnavailable,
        "missing worker script returns WorkerScriptUnavailable",
        failures);
}

void VerifyUserDataAndLogBoundary(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path localAppData =
        directory.GetPath() / L"user-profile" / L"AppData" / L"Local";
    const AIFriendsAppDataLayout appData =
        CreateAIFriendsAppDataLayout(localAppData);
    const ApplicationPaths paths = CreateApplicationPaths(
        directory.GetPath() / L"installed" / L"AIFriendsCharacterHost.exe",
        appData.rootDirectory);

    Expect(
        appData.rootDirectory == localAppData / L"AIFriendsNext"
            && appData.rootDirectory != paths.installRoot
            && appData.configDirectory.parent_path() == appData.rootDirectory
            && appData.dataDirectory.parent_path() == appData.rootDirectory,
        "LocalAppData user data root is independent from InstallRoot",
        failures);
    Expect(
        paths.logsDirectory == appData.logsDirectory
            && paths.logsDirectory != paths.installRoot,
        "mutable logs live under LocalAppData instead of InstallRoot",
        failures);
    Expect(
        paths.desktopDebugLogPath
            == appData.logsDirectory / L"desktop-presentation-debug.txt"
            && paths.ttsNativeDebugLogPath
                == appData.logsDirectory / L"tts-native-debug.log"
            && paths.ttsWorkerDebugLogPath
                == appData.logsDirectory / L"tts-worker-debug.log",
        "all three runtime logs resolve below the LocalAppData logs directory",
        failures);
}

void VerifyCurrentDirectoryIndependence(int& failures)
{
    TemporaryDirectory directory;
    const std::filesystem::path otherWorkingDirectory =
        directory.GetPath() / L"unrelated-working-directory";
    std::filesystem::create_directories(otherWorkingDirectory);
    const std::filesystem::path userDataRoot =
        directory.GetPath() / L"local" / L"AIFriendsNext";
    const std::filesystem::path executableBefore =
        GetApplicationExecutablePath();
    const ApplicationPaths pathsBefore =
        CreateApplicationPaths(executableBefore, userDataRoot);

    {
        CurrentDirectoryGuard guard(otherWorkingDirectory);
        const std::filesystem::path executableAfter =
            GetApplicationExecutablePath();
        const ApplicationPaths pathsAfter =
            CreateApplicationPaths(executableAfter, userDataRoot);
        Expect(
            executableAfter == executableBefore
                && pathsAfter.installRoot == pathsBefore.installRoot,
            "changing Current Working Directory does not change InstallRoot",
            failures);
        Expect(
            pathsAfter.assetsDirectory == pathsBefore.assetsDirectory,
            "changing Current Working Directory does not change assets",
            failures);
        Expect(
            pathsAfter.ttsWorkerDirectory == pathsBefore.ttsWorkerDirectory
                && pathsAfter.ttsWorkerScriptPath
                    == pathsBefore.ttsWorkerScriptPath,
            "changing Current Working Directory does not change TTS worker paths",
            failures);
        Expect(
            pathsAfter.installRoot != std::filesystem::current_path(),
            "InstallRoot is not the Current Working Directory",
            failures);
    }
}
}

int main()
{
    int failures = 0;
    try
    {
        VerifyInstallLayout(failures);
        VerifyConfiguredPathResolution(failures);
        VerifyFreshDefaults(failures);
        VerifyLegacyAbsoluteConfig(failures);
        VerifyLegacyDefaultVoice(failures);
        VerifyPythonResolution(failures);
        VerifyTtsRuntimeAvailability(failures);
        VerifyUserDataAndLogBoundary(failures);
        VerifyCurrentDirectoryIndependence(failures);
    }
    catch (const std::exception& exception)
    {
        std::cerr << "FAILED: unexpected Distribution test exception: "
                  << exception.what() << '\n';
        ++failures;
    }
    catch (...)
    {
        std::cerr << "FAILED: unexpected unknown Distribution test exception\n";
        ++failures;
    }

    if (failures == 0)
    {
        std::cout << "AIFriendsDistributionTests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
