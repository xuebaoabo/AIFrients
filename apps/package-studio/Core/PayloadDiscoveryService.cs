using System.Text;

namespace AIFriendsPackageStudio.Core;

internal sealed class PayloadDiscoveryService
{
    private const int MaximumConfigBytes = 16 * 1024;
    private static readonly string[] PythonFileArray = ["python.exe", "python312.dll", "LICENSE.txt"];
    private static readonly string[] DependencyFileArray =
    [
        "qwen_tts-0.1.1.dist-info/METADATA", "qwen_tts-0.1.1.dist-info/licenses/LICENSE",
        "transformers-4.57.3.dist-info/METADATA", "torch-2.12.0+rocm7.14.0.dist-info/METADATA"
    ];
    private static readonly string[] BenchmarkFileArray = ["fast_talker.py", "fast_code_predictor.py", "streaming_codec.py"];
    private readonly string[]? _ttsDirectoryArray;
    private readonly string[]? _pythonDirectoryArray;

    internal PayloadDiscoveryService() { }

    internal PayloadDiscoveryService(IEnumerable<string> ttsDirectories, IEnumerable<string> pythonDirectories)
    {
        _ttsDirectoryArray = ttsDirectories.ToArray();
        _pythonDirectoryArray = pythonDirectories.ToArray();
    }

    #region 语音来源发现

    /// <summary>只读取固定候选目录，在设置副本中补齐空白字段；未找到的字段保持为空。</summary>
    internal PackageSettings Discover(PackageSettings settings)
    {
        PackageSettings discovered = settings.Clone();
        string[] ttsDirectoryArray = _ttsDirectoryArray ?? GetDefaultTtsDirectories(settings.ProjectRoot);
        string[] pythonDirectoryArray = _pythonDirectoryArray ??
            [Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs", "Python", "Python312")];

        foreach (string ttsDirectory in ttsDirectoryArray)
        {
            if (!TryNormalizeLocalDirectory(ttsDirectory, out string normalizedTtsDirectory)) continue;
            string sitePackages = Path.Combine(normalizedTtsDirectory, ".venv", "Lib", "site-packages");
            string benchmarkDirectory = Path.Combine(normalizedTtsDirectory, "benchmark");
            if (string.IsNullOrWhiteSpace(discovered.SitePackages) && HasFiles(sitePackages, DependencyFileArray))
                discovered.SitePackages = sitePackages;
            if (string.IsNullOrWhiteSpace(discovered.BenchmarkDirectory) && HasFiles(benchmarkDirectory, BenchmarkFileArray))
                discovered.BenchmarkDirectory = benchmarkDirectory;
            if (string.IsNullOrWhiteSpace(discovered.PythonRoot) && ReadPythonHome(normalizedTtsDirectory) is { } pythonHome)
                discovered.PythonRoot = pythonHome;
        }

        if (string.IsNullOrWhiteSpace(discovered.PythonRoot))
        {
            foreach (string pythonDirectory in pythonDirectoryArray)
            {
                if (!TryNormalizeLocalDirectory(pythonDirectory, out string normalizedPythonDirectory) ||
                    !HasFiles(normalizedPythonDirectory, PythonFileArray)) continue;
                discovered.PythonRoot = normalizedPythonDirectory;
                break;
            }
        }

        if (string.IsNullOrWhiteSpace(discovered.VoiceWav) &&
            TryNormalizeLocalDirectory(discovered.BenchmarkDirectory, out string selectedBenchmarkDirectory))
        {
            string voiceWav = Path.Combine(selectedBenchmarkDirectory, "clone_2.wav");
            if (HasFile(voiceWav)) discovered.VoiceWav = voiceWav;
        }

        foreach (string materialDirectory in GetMaterialDirectories(discovered, ttsDirectoryArray))
        {
            if (!TryNormalizeLocalDirectory(materialDirectory, out string normalizedMaterialDirectory)) continue;
            string algorithmLicense = Path.Combine(normalizedMaterialDirectory, "Parity-Algorithms-LICENSE.txt");
            string voiceLicense = Path.Combine(normalizedMaterialDirectory, "Xiaomian-Voice-LICENSE.txt");
            if (string.IsNullOrWhiteSpace(discovered.BenchmarkLicensePath) && HasFile(algorithmLicense))
                discovered.BenchmarkLicensePath = algorithmLicense;
            if (string.IsNullOrWhiteSpace(discovered.VoiceLicensePath) && HasFile(voiceLicense))
                discovered.VoiceLicensePath = voiceLicense;
        }
        return discovered;
    }

    /// <summary>返回尚未提供有效来源文件的字段名称；完整便携性与来源校验仍由准备脚本执行。</summary>
    internal static IReadOnlyList<string> DescribeMissingInputs(PackageSettings settings)
    {
        var missingInputList = new List<string>();
        if (!HasFiles(settings.PythonRoot, PythonFileArray)) missingInputList.Add("Python 3.12 运行时");
        if (!HasFiles(settings.SitePackages, DependencyFileArray)) missingInputList.Add("冻结的 site-packages 语音依赖");
        if (!HasFiles(settings.BenchmarkDirectory, BenchmarkFileArray)) missingInputList.Add("语音算法目录");
        if (!HasFile(settings.VoiceWav)) missingInputList.Add("参考音频 WAV");
        if (!HasLicense(settings.BenchmarkLicensePath)) missingInputList.Add("算法许可/来源文件");
        if (!HasLicense(settings.VoiceLicensePath)) missingInputList.Add("参考音频与文本许可/来源文件");
        return missingInputList;
    }

    private static string[] GetDefaultTtsDirectories(string projectRoot)
    {
        var ttsDirectoryList = new List<string>();
        if (TryNormalizeLocalDirectory(projectRoot, out string normalizedProjectRoot))
        {
            ttsDirectoryList.Add(Path.Combine(normalizedProjectRoot, "third_party", "Qwen3-TTS"));
            if (Directory.GetParent(normalizedProjectRoot) is { } parentDirectory)
                ttsDirectoryList.Add(Path.Combine(parentDirectory.FullName, "Qwen3-TTS"));
        }
        ttsDirectoryList.Add(@"C:\AI\Qwen3-TTS");
        return ttsDirectoryList.ToArray();
    }

    private static IEnumerable<string> GetMaterialDirectories(PackageSettings settings, string[] ttsDirectoryArray)
    {
        yield return settings.BenchmarkDirectory;
        foreach (string ttsDirectory in ttsDirectoryArray)
        {
            if (!TryNormalizeLocalDirectory(ttsDirectory, out string normalizedTtsDirectory)) continue;
            yield return Path.Combine(normalizedTtsDirectory, "benchmark");
            yield return normalizedTtsDirectory;
        }
        if (!TryNormalizeLocalDirectory(settings.ProjectRoot, out string projectRoot)) yield break;
        yield return Path.Combine(projectRoot, "config", "release-materials");
        yield return Path.Combine(projectRoot, "licenses");
    }

    #endregion

    #region 有限配置读取与文件检查

    private static string? ReadPythonHome(string ttsDirectory)
    {
        string configPath = Path.Combine(ttsDirectory, ".venv", "pyvenv.cfg");
        if (!HasFile(configPath)) return null;
        try
        {
            using var configStream = new FileStream(configPath, FileMode.Open, FileAccess.Read, FileShare.Read);
            if (configStream.Length > MaximumConfigBytes) return null;
            byte[] configBuffer = new byte[MaximumConfigBytes + 1];
            int bytesRead = configStream.ReadAtLeast(configBuffer, configBuffer.Length, throwOnEndOfStream: false);
            if (bytesRead > MaximumConfigBytes) return null;
            string configText = new UTF8Encoding(false, true).GetString(configBuffer, 0, bytesRead).TrimStart('\uFEFF');
            string? pythonHome = null;
            foreach (string configLine in configText.Split('\n'))
            {
                int separator = configLine.IndexOf('=');
                if (separator < 0 || !configLine[..separator].Trim().Equals("home", StringComparison.OrdinalIgnoreCase)) continue;
                // 重复或相对的 home 不作为自动发现来源，避免依赖工作目录或模糊配置。
                if (pythonHome is not null) return null;
                pythonHome = configLine[(separator + 1)..].Trim();
            }
            return pythonHome is not null && TryNormalizeLocalDirectory(pythonHome, out string normalizedPythonHome) &&
                HasFiles(normalizedPythonHome, PythonFileArray) ? normalizedPythonHome : null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or DecoderFallbackException)
        {
            // 候选来源不可读取时保留缺项，后续环境检查会给出可处理的提示。
            return null;
        }
    }

    private static bool HasFiles(string directory, string[] relativeFileArray)
    {
        if (!TryNormalizeLocalDirectory(directory, out string normalizedDirectory)) return false;
        foreach (string relativeFile in relativeFileArray)
        {
            if (!HasFile(Path.Combine(normalizedDirectory, relativeFile.Replace('/', Path.DirectorySeparatorChar)))) return false;
        }
        return true;
    }

    private static bool HasLicense(string path) => HasFile(path) &&
        (Path.GetExtension(path).Equals(".txt", StringComparison.OrdinalIgnoreCase) ||
         Path.GetExtension(path).Equals(".md", StringComparison.OrdinalIgnoreCase));

    private static bool HasFile(string path)
    {
        try
        {
            if (string.IsNullOrWhiteSpace(path) || !Path.IsPathFullyQualified(path) ||
                path.StartsWith(@"\\", StringComparison.Ordinal) || path.StartsWith("//", StringComparison.Ordinal)) return false;
            FileSafety.AssertNoReparsePoints(path);
            return File.Exists(path) && new FileInfo(path).Length > 0;
        }
        catch (Exception exception) when (exception is ArgumentException or IOException or UnauthorizedAccessException or NotSupportedException)
        {
            return false;
        }
    }

    private static bool TryNormalizeLocalDirectory(string path, out string normalizedDirectory)
    {
        normalizedDirectory = string.Empty;
        try
        {
            if (string.IsNullOrWhiteSpace(path) || !Path.IsPathFullyQualified(path) ||
                path.StartsWith(@"\\", StringComparison.Ordinal) || path.StartsWith("//", StringComparison.Ordinal)) return false;
            normalizedDirectory = Path.TrimEndingDirectorySeparator(Path.GetFullPath(path));
            FileSafety.AssertNoReparsePoints(normalizedDirectory);
            return true;
        }
        catch (Exception exception) when (exception is ArgumentException or IOException or UnauthorizedAccessException or NotSupportedException)
        {
            normalizedDirectory = string.Empty;
            return false;
        }
    }

    #endregion
}
