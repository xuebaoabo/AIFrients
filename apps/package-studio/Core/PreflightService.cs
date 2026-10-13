using System.Diagnostics;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace AIFriendsPackageStudio.Core;

public interface IPreflightService
{
    Task<PreflightReport> CheckAsync(PackageSettings settings, bool preparingPayload, CancellationToken cancellationToken = default);
}

public sealed class PreflightService : IPreflightService
{
    private readonly IProcessRunner runner;
    private readonly ProjectService projects = new();
    public PreflightService() : this(new ProcessRunner()) { }
    internal PreflightService(IProcessRunner runner) => this.runner = runner;

    /// <summary>检查发布环境，并使用自动删除的临时文件确认输出目录或其已有父目录可写。</summary>
    public Task<PreflightReport> CheckAsync(PackageSettings settings, bool preparingPayload, CancellationToken cancellationToken = default)
    {
        var snapshot = settings.Clone();
        return Task.Run(() => CheckCoreAsync(snapshot, preparingPayload, cancellationToken), cancellationToken);
    }

    private async Task<PreflightReport> CheckCoreAsync(PackageSettings settings, bool preparingPayload, CancellationToken cancellationToken)
    {
        var checks = new List<PreflightCheck>();
        void Check(string name, Action operation)
        {
            cancellationToken.ThrowIfCancellationRequested();
            try { operation(); checks.Add(new(name, "就绪", CheckSeverity.Success)); }
            catch (Exception exception) when (exception is not OperationCanceledException)
            { checks.Add(new(name, exception.Message, CheckSeverity.Error)); }
        }
        Check("项目目录", () =>
        {
            if (string.IsNullOrWhiteSpace(settings.ProjectRoot) || !Path.IsPathFullyQualified(settings.ProjectRoot))
                throw new InvalidDataException("请选择完整的 AIFriendsNext 项目目录。");
            FileSafety.AssertNoReparsePoints(settings.ProjectRoot);
            if (!StringComparer.OrdinalIgnoreCase.Equals(Path.TrimEndingDirectorySeparator(Path.GetFullPath(settings.ProjectRoot)), projects.FindProjectRoot(settings.ProjectRoot)))
                throw new InvalidDataException("目录不包含 AIFriendsNext 项目和打包脚本。");
            _ = projects.ReadVersion(settings.ProjectRoot);
            RequireFile(Path.Combine(settings.ProjectRoot, "scripts", preparingPayload ? "prepare-tts-payload.ps1" : "build-installer.ps1"));
        });
        Check("PowerShell", () => RequireFile(ProcessRunner.CreatePowerShellStartInfo(Environment.CurrentDirectory, Path.Combine(Environment.CurrentDirectory, "placeholder.ps1"), []).FileName));
        if (preparingPayload)
        {
            Check("Python 3.12 运行时", () => RequireFiles(settings.PythonRoot, "python.exe", "python312.dll", "LICENSE.txt"));
            Check("语音依赖", () => RequireFiles(settings.SitePackages,
                "qwen_tts-0.1.1.dist-info/METADATA", "qwen_tts-0.1.1.dist-info/licenses/LICENSE",
                "transformers-4.57.3.dist-info/METADATA", "torch-2.12.0+rocm7.14.0.dist-info/METADATA"));
            Check("语音算法", () => RequireFiles(settings.BenchmarkDirectory, "fast_talker.py", "fast_code_predictor.py", "streaming_codec.py"));
            Check("参考音频", () => RequireFile(settings.VoiceWav));
            Check("算法授权文件", () => RequireLicense(settings.BenchmarkLicensePath));
            Check("音频授权文件", () => RequireLicense(settings.VoiceLicensePath));
            checks.Add(new("完整校验", "准备脚本还会校验便携性、依赖版本、源目录和磁盘空间。", CheckSeverity.Warning));
            return new(checks);
        }
        Check("发布版本", () =>
        {
            if (projects.ValidateVersion(settings.ProductVersion) is { } error) throw new InvalidDataException(error);
            if (!Enum.IsDefined(settings.PackageKind)) throw new InvalidDataException("请选择有效的包类型。");
        });
        Check("输出目录", () =>
        {
            var directory = string.IsNullOrWhiteSpace(settings.OutputDirectory) ? Path.Combine(settings.ProjectRoot, "build", "installer") : settings.OutputDirectory;
            ProbeOutputDirectory(directory);
        });
        Check("现有构建缓存", () => ValidateBuildCache(settings.ProjectRoot));
        if (settings.PackageKind == PackageKind.IncrementalUpdate)
            Check("增量基线", () =>
            {
                var baseline = projects.ReadBaseVersion(settings.BaseManifestPath);
                if (projects.ValidateVersion(settings.ProductVersion) is not null || Version.Parse(settings.ProductVersion) <= Version.Parse(baseline))
                    throw new InvalidDataException("更新版本必须大于基线版本 " + baseline + "。");
            });
        Check("已准备的语音载荷", () => ValidatePreparedPayload(settings.ProjectRoot));
        if (File.Exists(Path.Combine(settings.ProjectRoot, "build", "installer", $"AIFriendsNext-Release-{settings.ProductVersion}.aifrelease")))
            checks.Add(new("已有发布版本", "此版本已有发布清单；若代码或资源改变，请递增版本。不同内容不能复用同一发布版本。", CheckSeverity.Warning));
        await ProbeAsync("CMake", "cmake.exe", ["--version"], lines =>
        {
            var match = Regex.Match(string.Join('\n', lines), @"cmake version (\d+\.\d+\.\d+)");
            return match.Success && Version.Parse(match.Groups[1].Value) >= new Version(3, 24, 0);
        }, "需要 CMake 3.24 或更高版本，并加入 PATH。", checks, cancellationToken).ConfigureAwait(false);
        await ProbeAsync(".NET 10 SDK", "dotnet.exe", ["--list-sdks"], lines => lines.Any(line => line.StartsWith("10.0.", StringComparison.Ordinal)),
            "需要 .NET 10 SDK，仅安装运行时不足以打包。", checks, cancellationToken).ConfigureAwait(false);
        var vsWhere = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "Microsoft Visual Studio", "Installer", "vswhere.exe");
        await ProbeAsync("Visual C++ x64 工具", vsWhere,
            ["-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
            lines => lines.Any(line => Directory.Exists(Path.Combine(line.Trim(), "VC", "Tools", "MSVC"))),
            "需要 Visual Studio 的使用 C++ 的桌面开发工作负载（含 Windows SDK）。", checks, cancellationToken).ConfigureAwait(false);
        checks.Add(new("最终校验", "打包时会重新校验所有载荷哈希、磁盘空间与安装器测试；本检查不执行构建。", CheckSeverity.Warning));
        return new(checks);
    }

    internal static void ValidatePreparedPayload(string projectRoot)
    {
        var root = Path.Combine(projectRoot, "build", "external-alpha", "tts-payload");
        if (!Directory.Exists(root))
            throw new InvalidDataException("语音载荷尚未准备。请在打包工坊自动查找本机语音依赖，补齐路径后开始一键打包；也可展开“语音载荷准备”手动设置并准备。");
        RequireFiles(root,
            "runtime/python/python.exe", "runtime/python/python312.dll",
            "runtime/python/Lib/site-packages/qwen_tts-0.1.1.dist-info/METADATA",
            "runtime/python/Lib/site-packages/qwen_tts-0.1.1.dist-info/licenses/LICENSE",
            "runtime/python/Lib/site-packages/transformers-4.57.3.dist-info/METADATA",
            "runtime/python/Lib/site-packages/torch-2.12.0+rocm7.14.0.dist-info/METADATA",
            "runtime/tts/benchmark/fast_talker.py", "runtime/tts/benchmark/fast_code_predictor.py", "runtime/tts/benchmark/streaming_codec.py",
            "runtime/tts/voices/xiaomian/clone_2.wav", "runtime/tts/voices/xiaomian/reference.txt",
            "licenses/Python-3.12.10-LICENSE.txt", "licenses/Parity-Algorithms-LICENSE.txt", "licenses/Xiaomian-Voice-LICENSE.txt", "payload-manifest.json");
        using var document = JsonDocument.Parse(File.ReadAllText(Path.Combine(root, "payload-manifest.json")));
        var manifest = document.RootElement;
        if (manifest.GetProperty("formatVersion").GetInt32() != 2 || manifest.GetProperty("pythonVersion").GetString() != "3.12.10" ||
            manifest.GetProperty("modelDistribution").GetString() != "external-user-owned" || manifest.GetProperty("fileCountExcludingManifest").GetInt64() <= 0)
            throw new InvalidDataException("语音载荷清单不兼容，请重新准备。");
        if (File.Exists(Path.Combine(root, "runtime", "python", "pyvenv.cfg")) || Directory.Exists(Path.Combine(root, "runtime", "tts", "models")))
            throw new InvalidDataException("检测到旧版或不便携的语音载荷，请重新准备。");
    }

    private async Task ProbeAsync(string name, string executable, string[] arguments, Func<IReadOnlyList<string>, bool> validate,
        string failure, List<PreflightCheck> checks, CancellationToken cancellationToken)
    {
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(20));
            var startInfo = new ProcessStartInfo(executable);
            foreach (var argument in arguments) startInfo.ArgumentList.Add(argument);
            var lines = new List<string>();
            var code = await runner.RunAsync(startInfo, output => { lock (lines) lines.Add(output.Text); }, timeout.Token).ConfigureAwait(false);
            bool isReady = code == 0 && validate(lines);
            checks.Add(new(name, isReady ? "就绪" : failure, isReady ? CheckSeverity.Success : CheckSeverity.Error));
        }
        catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested) { checks.Add(new(name, "工具检查超时：" + failure, CheckSeverity.Error)); }
        catch (Exception exception) when (exception is not OperationCanceledException) { checks.Add(new(name, failure + " " + exception.Message, CheckSeverity.Error)); }
    }

    private static void ProbeOutputDirectory(string directory)
    {
        if (!Path.IsPathFullyQualified(directory)) throw new InvalidDataException("输出目录必须是绝对路径。");
        directory = Path.GetFullPath(directory);
        FileSafety.AssertNoReparsePoints(directory);
        if (File.Exists(directory)) throw new IOException("输出路径是文件，请选择目录。");
        var probeDirectory = new DirectoryInfo(directory);
        while (!probeDirectory.Exists)
        {
            if (File.Exists(probeDirectory.FullName))
                throw new IOException("输出路径的父级是文件，请选择有效目录：" + probeDirectory.FullName);
            probeDirectory = probeDirectory.Parent ?? throw new DirectoryNotFoundException("输出目录没有可访问的已有父目录。");
        }
        FileSafety.AssertNoReparsePoints(probeDirectory.FullName);
        var probePath = Path.Combine(probeDirectory.FullName, ".aifriends-write-probe-" + Guid.NewGuid().ToString("N") + ".tmp");
        bool created = false;
        try
        {
            // Preflight does not create the selected directory or replace any existing user file.
            using var probe = new FileStream(probePath, FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
            created = true;
            probe.WriteByte(0);
            probe.Flush(true);
        }
        catch (Exception exception) when (exception is UnauthorizedAccessException or IOException)
        {
            throw new IOException("输出目录或其已有父目录无法写入，请选择有写入权限且空间充足的目录：" + probeDirectory.FullName, exception);
        }
        finally
        {
            if (created && File.Exists(probePath)) File.Delete(probePath);
        }
    }

    private static void ValidateBuildCache(string projectRoot)
    {
        var cachePath = Path.Combine(projectRoot, "build", "CMakeCache.txt");
        FileSafety.AssertNoReparsePoints(cachePath);
        if (!File.Exists(cachePath)) return;
        var cacheValueDictionary = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var line in File.ReadLines(cachePath))
        {
            if (line.StartsWith('#') || line.StartsWith("//", StringComparison.Ordinal)) continue;
            int typeSeparator = line.IndexOf(':');
            int valueSeparator = line.IndexOf('=');
            if (typeSeparator <= 0 || valueSeparator <= typeSeparator) continue;
            string key = line[..typeSeparator];
            if (key is "CMAKE_HOME_DIRECTORY" or "CMAKE_GENERATOR" or "CMAKE_GENERATOR_INSTANCE")
                cacheValueDictionary[key] = line[(valueSeparator + 1)..];
        }
        if (!cacheValueDictionary.TryGetValue("CMAKE_HOME_DIRECTORY", out string? cachedRoot) || !Path.IsPathFullyQualified(cachedRoot))
            throw new InvalidDataException("build/CMakeCache.txt 缺少有效的项目来源目录。请先备份所需构建产物，再手动重新配置构建目录。");
        string expectedRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(projectRoot));
        string actualRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(cachedRoot));
        if (!StringComparer.OrdinalIgnoreCase.Equals(expectedRoot, actualRoot))
            throw new InvalidDataException("build/CMakeCache.txt 属于另一个项目目录（" + actualRoot + "）。请先备份所需构建产物，再手动重新配置当前项目的构建目录。");
        if (cacheValueDictionary.TryGetValue("CMAKE_GENERATOR", out string? generator) && generator.StartsWith("Visual Studio ", StringComparison.Ordinal) &&
            cacheValueDictionary.TryGetValue("CMAKE_GENERATOR_INSTANCE", out string? instance) && !string.IsNullOrWhiteSpace(instance) && !Directory.Exists(instance))
            throw new InvalidDataException("build/CMakeCache.txt 指向的 Visual Studio 已不存在（" + instance + "）。请安装对应工具，或备份所需构建产物后手动重新配置构建目录。");
    }

    private static void RequireFiles(string directory, params string[] files)
    {
        if (string.IsNullOrWhiteSpace(directory) || !Path.IsPathFullyQualified(directory)) throw new InvalidDataException("请选择有效的绝对目录路径。");
        foreach (var file in files) RequireFile(Path.Combine(directory, file.Replace('/', Path.DirectorySeparatorChar)));
    }

    private static void RequireLicense(string path)
    {
        RequireFile(path);
        if (!new[] { ".txt", ".md" }.Contains(Path.GetExtension(path), StringComparer.OrdinalIgnoreCase))
            throw new InvalidDataException("授权文件需为 .txt 或 .md。");
    }

    private static void RequireFile(string path)
    {
        if (string.IsNullOrWhiteSpace(path) || !Path.IsPathFullyQualified(path) || !File.Exists(path) || new FileInfo(path).Length == 0)
            throw new FileNotFoundException("缺少文件或文件为空：" + path);
        FileSafety.AssertNoReparsePoints(path);
    }
}
