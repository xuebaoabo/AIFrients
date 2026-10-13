#pragma once

#include <filesystem>
#include <string_view>

struct ApplicationPaths final
{
    std::filesystem::path executablePath;
    std::filesystem::path installRoot;
    std::filesystem::path assetsDirectory;
    std::filesystem::path ttsWorkerDirectory;
    std::filesystem::path ttsWorkerScriptPath;
    std::filesystem::path packagedPythonExecutable;
    std::filesystem::path logsDirectory;
    std::filesystem::path desktopDebugLogPath;
    std::filesystem::path ttsNativeDebugLogPath;
    std::filesystem::path ttsWorkerDebugLogPath;
};

enum class TtsRuntimePathStatus
{
    Available,
    PythonUnavailable,
    WorkerDirectoryUnavailable,
    WorkerScriptUnavailable,
    ModelDirectoryUnavailable,
    BenchmarkDirectoryUnavailable,
    VoiceWavUnavailable,
};

struct TtsRuntimePathCheck final
{
    TtsRuntimePathStatus status = TtsRuntimePathStatus::Available;
    std::filesystem::path pythonExecutable;

    [[nodiscard]] bool IsAvailable() const noexcept
    {
        return status == TtsRuntimePathStatus::Available;
    }
};

[[nodiscard]] std::filesystem::path GetApplicationExecutablePath();
[[nodiscard]] ApplicationPaths CreateApplicationPaths(
    const std::filesystem::path& executablePath,
    const std::filesystem::path& userDataRoot);
[[nodiscard]] std::filesystem::path ResolveInstallRelativePath(
    const std::filesystem::path& installRoot,
    const std::filesystem::path& configuredPath);
[[nodiscard]] std::filesystem::path ResolveTtsPythonExecutable(
    const ApplicationPaths& paths,
    const std::filesystem::path& environmentOverride) noexcept;
[[nodiscard]] TtsRuntimePathCheck CheckTtsRuntimePaths(
    const ApplicationPaths& paths,
    const std::filesystem::path& environmentPythonOverride,
    const std::filesystem::path& modelDirectory,
    const std::filesystem::path& benchmarkDirectory,
    const std::filesystem::path& voiceWav,
    bool voiceWavRequired) noexcept;
// Checks runtime files independently of a selected model; Available does not
// establish dependency compatibility, successful loading or audible playback.
[[nodiscard]] TtsRuntimePathCheck CheckTtsInstallationPaths(
    const ApplicationPaths& paths,
    const std::filesystem::path& environmentPythonOverride,
    const std::filesystem::path& benchmarkDirectory,
    const std::filesystem::path& voiceWav,
    bool voiceWavRequired) noexcept;
[[nodiscard]] const wchar_t* GetTtsRuntimePathDiagnostic(
    TtsRuntimePathStatus status) noexcept;
[[nodiscard]] const wchar_t* GetTtsRuntimePathUserMessage(
    TtsRuntimePathStatus status) noexcept;
// Maps only fixed native diagnostics; arbitrary worker text is not user-facing.
[[nodiscard]] const wchar_t* DescribeTtsRuntimeDiagnostic(
    std::wstring_view diagnostic) noexcept;
