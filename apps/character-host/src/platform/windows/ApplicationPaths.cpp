#include "platform/windows/ApplicationPaths.h"

#include <Windows.h>

#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace
{
bool IsDirectory(const std::filesystem::path& path) noexcept
{
    std::error_code error;
    return std::filesystem::is_directory(path, error) && !error;
}

bool IsRegularFile(const std::filesystem::path& path) noexcept
{
    std::error_code error;
    return std::filesystem::is_regular_file(path, error) && !error;
}

std::filesystem::path ReadDevelopmentTtsPython(
    const std::filesystem::path& installRoot)
{
    const auto configPath = installRoot / L"tts-python.development.txt";
    std::error_code error;
    const auto size = std::filesystem::file_size(configPath, error);
    if (error || size == 0 || size > 32768)
    {
        return {};
    }

    std::ifstream input(configPath, std::ios::binary);
    std::string line;
    if (!std::getline(input, line))
    {
        return {};
    }
    if (line.starts_with("\xEF\xBB\xBF"))
    {
        line.erase(0, 3);
    }
    if (!line.empty() && line.back() == '\r')
    {
        line.pop_back();
    }

    const std::filesystem::path candidate(
        std::u8string(line.begin(), line.end()));
    return candidate.is_absolute() && IsRegularFile(candidate)
        ? candidate : std::filesystem::path{};
}
}

std::filesystem::path GetApplicationExecutablePath()
{
    std::vector<wchar_t> pathBuffer(MAX_PATH);
    while (true)
    {
        const DWORD length = GetModuleFileNameW(
            nullptr,
            pathBuffer.data(),
            static_cast<DWORD>(pathBuffer.size()));
        if (length == 0)
        {
            throw std::system_error(
                static_cast<int>(GetLastError()),
                std::system_category(),
                "GetModuleFileNameW failed");
        }
        if (length < pathBuffer.size())
        {
            return std::filesystem::path(
                std::wstring(pathBuffer.data(), length)).lexically_normal();
        }
        pathBuffer.resize(pathBuffer.size() * 2);
    }
}

ApplicationPaths CreateApplicationPaths(
    const std::filesystem::path& executablePath,
    const std::filesystem::path& userDataRoot)
{
    if (executablePath.empty() || !executablePath.has_parent_path())
    {
        throw std::invalid_argument(
            "Application executable path must include its containing directory.");
    }
    if (userDataRoot.empty())
    {
        throw std::invalid_argument("Application user data root must not be empty.");
    }

    ApplicationPaths paths;
    paths.executablePath = executablePath.lexically_normal();
    paths.installRoot = paths.executablePath.parent_path();
    paths.assetsDirectory = (paths.installRoot / L"assets").lexically_normal();
    paths.ttsWorkerDirectory =
        (paths.installRoot / L"workers" / L"tts").lexically_normal();
    paths.ttsWorkerScriptPath =
        (paths.ttsWorkerDirectory / L"worker_main.py").lexically_normal();
    paths.packagedPythonExecutable =
        (paths.installRoot / L"runtime" / L"python" / L"python.exe")
            .lexically_normal();
    paths.logsDirectory = (userDataRoot / L"logs").lexically_normal();
    paths.desktopDebugLogPath =
        (paths.logsDirectory / L"desktop-presentation-debug.txt")
            .lexically_normal();
    paths.ttsNativeDebugLogPath =
        (paths.logsDirectory / L"tts-native-debug.log").lexically_normal();
    paths.ttsWorkerDebugLogPath =
        (paths.logsDirectory / L"tts-worker-debug.log").lexically_normal();
    return paths;
}

std::filesystem::path ResolveInstallRelativePath(
    const std::filesystem::path& installRoot,
    const std::filesystem::path& configuredPath)
{
    if (configuredPath.empty())
    {
        return {};
    }
    if (configuredPath.is_absolute())
    {
        return configuredPath;
    }
    return (installRoot / configuredPath).lexically_normal();
}

std::filesystem::path ResolveTtsPythonExecutable(
    const ApplicationPaths& paths,
    const std::filesystem::path& environmentOverride) noexcept
{
    try
    {
        if (!environmentOverride.empty())
        {
            const std::filesystem::path candidate = ResolveInstallRelativePath(
                paths.installRoot,
                environmentOverride);
            return IsRegularFile(candidate) ? candidate : std::filesystem::path{};
        }
        if (IsRegularFile(paths.packagedPythonExecutable))
        {
            return paths.packagedPythonExecutable;
        }

        return ReadDevelopmentTtsPython(paths.installRoot);
    }
    catch (...)
    {
        return {};
    }
}

TtsRuntimePathCheck CheckTtsRuntimePaths(
    const ApplicationPaths& paths,
    const std::filesystem::path& environmentPythonOverride,
    const std::filesystem::path& modelDirectory,
    const std::filesystem::path& benchmarkDirectory,
    const std::filesystem::path& voiceWav,
    bool voiceWavRequired) noexcept
{
    TtsRuntimePathCheck check;
    check.pythonExecutable = ResolveTtsPythonExecutable(
        paths,
        environmentPythonOverride);
    if (check.pythonExecutable.empty())
    {
        check.status = TtsRuntimePathStatus::PythonUnavailable;
        return check;
    }
    if (!IsDirectory(paths.ttsWorkerDirectory))
    {
        check.status = TtsRuntimePathStatus::WorkerDirectoryUnavailable;
        return check;
    }
    if (!IsRegularFile(paths.ttsWorkerScriptPath))
    {
        check.status = TtsRuntimePathStatus::WorkerScriptUnavailable;
        return check;
    }
    if (!IsDirectory(modelDirectory))
    {
        check.status = TtsRuntimePathStatus::ModelDirectoryUnavailable;
        return check;
    }
    if (!IsDirectory(benchmarkDirectory))
    {
        check.status = TtsRuntimePathStatus::BenchmarkDirectoryUnavailable;
        return check;
    }
    if (voiceWavRequired && !IsRegularFile(voiceWav))
    {
        check.status = TtsRuntimePathStatus::VoiceWavUnavailable;
    }
    return check;
}

TtsRuntimePathCheck CheckTtsInstallationPaths(
    const ApplicationPaths& paths,
    const std::filesystem::path& environmentPythonOverride,
    const std::filesystem::path& benchmarkDirectory,
    const std::filesystem::path& voiceWav,
    bool voiceWavRequired) noexcept
{
    TtsRuntimePathCheck check;
    check.pythonExecutable = ResolveTtsPythonExecutable(
        paths, environmentPythonOverride);
    if (check.pythonExecutable.empty())
        check.status = TtsRuntimePathStatus::PythonUnavailable;
    else if (!IsDirectory(paths.ttsWorkerDirectory))
        check.status = TtsRuntimePathStatus::WorkerDirectoryUnavailable;
    else if (!IsRegularFile(paths.ttsWorkerScriptPath))
        check.status = TtsRuntimePathStatus::WorkerScriptUnavailable;
    else if (!IsDirectory(benchmarkDirectory))
        check.status = TtsRuntimePathStatus::BenchmarkDirectoryUnavailable;
    else if (voiceWavRequired && !IsRegularFile(voiceWav))
        check.status = TtsRuntimePathStatus::VoiceWavUnavailable;
    return check;
}

const wchar_t* GetTtsRuntimePathDiagnostic(
    TtsRuntimePathStatus status) noexcept
{
    switch (status)
    {
    case TtsRuntimePathStatus::Available:
        return L"TTS runtime paths are available.";
    case TtsRuntimePathStatus::PythonUnavailable:
        return L"TTS Python executable is unavailable.";
    case TtsRuntimePathStatus::WorkerDirectoryUnavailable:
        return L"TTS worker directory is unavailable.";
    case TtsRuntimePathStatus::WorkerScriptUnavailable:
        return L"TTS worker script is unavailable.";
    case TtsRuntimePathStatus::ModelDirectoryUnavailable:
        return L"TTS model directory is unavailable.";
    case TtsRuntimePathStatus::BenchmarkDirectoryUnavailable:
        return L"TTS benchmark directory is unavailable.";
    case TtsRuntimePathStatus::VoiceWavUnavailable:
        return L"TTS voice reference WAV is unavailable.";
    }
    return L"TTS runtime paths are unavailable.";
}

const wchar_t* GetTtsRuntimePathUserMessage(
    TtsRuntimePathStatus status) noexcept
{
    switch (status)
    {
    case TtsRuntimePathStatus::Available:
        return L"本地语音运行文件路径可访问；仍需检查并加载所选模型，完成真实试听后才能确认声音可用。";
    case TtsRuntimePathStatus::PythonUnavailable:
        return L"本地语音运行环境不可用。请修复安装以补齐私有 Python；如已指定其他环境，请检查其路径。文字聊天和本地工具仍可使用。";
    case TtsRuntimePathStatus::WorkerDirectoryUnavailable:
    case TtsRuntimePathStatus::WorkerScriptUnavailable:
        return L"本地语音服务文件缺失。请修复安装，补齐语音服务文件；文字聊天和本地工具仍可使用。";
    case TtsRuntimePathStatus::ModelDirectoryUnavailable:
        return L"未找到本地语音模型。请重新选择或重新定位完整模型文件夹，再检查加载和真实试听；文字聊天和本地工具仍可使用。";
    case TtsRuntimePathStatus::BenchmarkDirectoryUnavailable:
        return L"本地语音辅助资源不可用。请修复安装，补齐语音辅助资源；文字聊天和本地工具仍可使用。";
    case TtsRuntimePathStatus::VoiceWavUnavailable:
        return L"小棉参考声线文件不可用。请修复安装，补齐小棉参考音频；文字聊天和本地工具仍可使用。";
    }
    return L"本地语音暂时不可用。请重试，或查看运行诊断；文字聊天和本地工具仍可使用。";
}

const wchar_t* DescribeTtsRuntimeDiagnostic(
    std::wstring_view diagnostic) noexcept
{
    constexpr TtsRuntimePathStatus knownStatuses[]{
        TtsRuntimePathStatus::Available,
        TtsRuntimePathStatus::PythonUnavailable,
        TtsRuntimePathStatus::WorkerDirectoryUnavailable,
        TtsRuntimePathStatus::WorkerScriptUnavailable,
        TtsRuntimePathStatus::ModelDirectoryUnavailable,
        TtsRuntimePathStatus::BenchmarkDirectoryUnavailable,
        TtsRuntimePathStatus::VoiceWavUnavailable,
    };
    for (const auto status : knownStatuses)
    {
        if (diagnostic == GetTtsRuntimePathDiagnostic(status))
            return GetTtsRuntimePathUserMessage(status);
    }
    return L"本地语音暂时不可用。请重试，或查看运行诊断；文字聊天和本地工具仍可使用。";
}
