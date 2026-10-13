using System.Text;
using System.Text.Json;

namespace AIFriendsPackageStudio.Core;

public sealed class PackagingService
{
    private readonly IProcessRunner runner;
    private readonly IPreflightService preflight;
    private readonly SettingsStore store;
    private readonly ProjectService projects = new();

    public PackagingService() : this(new ProcessRunner(), new PreflightService(), new SettingsStore()) { }
    internal PackagingService(IProcessRunner runner, IPreflightService preflight, SettingsStore store)
    { this.runner = runner; this.preflight = preflight; this.store = store; }

    public Task<BuildResult> PreparePayloadAsync(PackageSettings settings, Action<BuildEvent>? progress = null, CancellationToken cancellationToken = default)
        => ExecuteAsync(settings.Clone(), true, progress, cancellationToken);

    public Task<BuildResult> BuildAsync(PackageSettings settings, Action<BuildEvent>? progress = null, CancellationToken cancellationToken = default)
        => ExecuteAsync(settings.Clone(), false, progress, cancellationToken);

    internal async Task<BuildResult> BuildWithPreparationAsync(
        PackageSettings settings,
        Action<BuildEvent>? progress,
        Action<PreflightReport, bool>? showChecks,
        CancellationToken cancellationToken = default)
    {
        var snapshot = settings.Clone();
        PreflightReport report = await preflight.CheckAsync(snapshot, false, cancellationToken).ConfigureAwait(false);
        showChecks?.Invoke(report, false);
        List<PreflightCheck> errorList = report.Checks.Where(check => check.Severity == CheckSeverity.Error).ToList();
        if (errorList.Count > 0)
        {
            // Only the missing prepared payload can be resolved by the preparation step.
            // Toolchain, output and version errors must stop before copying large dependencies.
            if (errorList.Any(check => check.Name != "已准备的语音载荷"))
                RequireReadyReport(report);
            PreflightReport sourceReport = await preflight.CheckAsync(snapshot, true, cancellationToken).ConfigureAwait(false);
            showChecks?.Invoke(sourceReport, true);
            RequireReadyReport(sourceReport);
            progress?.Invoke(new("首次发布：准备语音依赖后将自动继续打包。", null, "prepare"));
            BuildResult prepared = await PreparePayloadAsync(snapshot, progress, cancellationToken).ConfigureAwait(false);
            progress?.Invoke(new("语音准备日志：" + prepared.LogPath, null, "output"));
        }
        cancellationToken.ThrowIfCancellationRequested();
        return await BuildAsync(snapshot, progress, cancellationToken).ConfigureAwait(false);
    }

    private async Task<BuildResult> ExecuteAsync(PackageSettings settings, bool preparing, Action<BuildEvent>? progress, CancellationToken cancellationToken)
    {
        using var lease = await ProjectOperationLease.AcquireAsync(settings.ProjectRoot, cancellationToken).ConfigureAwait(false);
        var started = DateTimeOffset.UtcNow;
        var runId = started.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N");
        var logDirectory = Path.Combine(store.StorageDirectory, "runs", runId);
        FileSafety.AssertNoReparsePoints(logDirectory);
        Directory.CreateDirectory(logDirectory);
        var logPath = Path.Combine(logDirectory, preparing ? "prepare.log" : "build.log");
        using var log = new StreamWriter(new FileStream(logPath, FileMode.CreateNew, FileAccess.Write, FileShare.Read), new UTF8Encoding(false)) { AutoFlush = true };
        var sync = new object();
        void Report(BuildEvent update)
        {
            lock (sync)
            {
                log.WriteLine($"[{DateTimeOffset.Now:HH:mm:ss}] {(update.IsError ? "ERROR " : "")}{update.Message}");
                progress?.Invoke(update);
            }
        }
        string? scriptManifestPath = null;
        try
        {
            Report(new("正在检查项目和运行环境…", null, "preflight"));
            var report = await preflight.CheckAsync(settings, preparing, cancellationToken).ConfigureAwait(false);
            RequireReadyReport(report);
            cancellationToken.ThrowIfCancellationRequested();
            var prefix = "AIFSTUDIO_" + Guid.NewGuid().ToString("N") + ":";
            var arguments = new List<string> { "-StatusPrefix", prefix };
            string script;
            string? baseVersion = null;
            if (preparing)
            {
                script = "prepare-tts-payload.ps1";
                arguments.AddRange(["-PythonRoot", settings.PythonRoot, "-SitePackages", settings.SitePackages,
                    "-BenchmarkDirectory", settings.BenchmarkDirectory, "-VoiceWav", settings.VoiceWav,
                    "-BenchmarkLicensePath", settings.BenchmarkLicensePath, "-VoiceLicensePath", settings.VoiceLicensePath]);
            }
            else
            {
                script = "build-installer.ps1";
                if (settings.PackageKind == PackageKind.IncrementalUpdate)
                {
                    baseVersion = projects.ReadBaseVersion(settings.BaseManifestPath);
                    if (projects.ValidateVersion(settings.ProductVersion) is not null || Version.Parse(settings.ProductVersion) <= Version.Parse(baseVersion))
                        throw new InvalidDataException("更新版本必须大于基线版本 " + baseVersion + "。");
                }
                var originalVersion = projects.ReadVersion(settings.ProjectRoot);
                projects.UpdateVersionUnderLock(settings.ProjectRoot, settings.ProductVersion, originalVersion);
                Report(new($"发布版本：{settings.ProductVersion}（已保存到 CMakeLists.txt）", null, "version"));
                var manifestDirectory = Path.Combine(settings.ProjectRoot, "build", "package-studio", "results");
                FileSafety.AssertNoReparsePoints(manifestDirectory);
                Directory.CreateDirectory(manifestDirectory);
                scriptManifestPath = Path.Combine(manifestDirectory, runId + ".json");
                arguments.AddRange(["-PackageKind", settings.PackageKind == PackageKind.FullInstaller ? "Installer" : "Update", "-OutputManifest", scriptManifestPath]);
                if (settings.PackageKind == PackageKind.IncrementalUpdate)
                {
                    arguments.AddRange(["-BaseManifest", Path.GetFullPath(settings.BaseManifestPath)]);
                    Report(new($"增量更新：{baseVersion} → {settings.ProductVersion}，只打包变化文件。", null, "baseline"));
                }
            }
            Report(new(preparing ? "开始准备语音载荷…" : "开始编译并生成发布包…", null, preparing ? "prepare" : "build"));
            var info = ProcessRunner.CreatePowerShellStartInfo(settings.ProjectRoot, Path.Combine(settings.ProjectRoot, "scripts", script), arguments);
            var exitCode = await runner.RunAsync(info, output => Report(ParseOutput(output, prefix)), cancellationToken).ConfigureAwait(false);
            cancellationToken.ThrowIfCancellationRequested();
            if (exitCode != 0) throw new InvalidOperationException($"脚本执行失败（退出码 {exitCode}），请查看下方日志定位原因。");
            if (preparing)
            {
                PreflightService.ValidatePreparedPayload(settings.ProjectRoot);
                var sourceManifest = Path.Combine(settings.ProjectRoot, "build", "external-alpha", "tts-payload", "payload-manifest.json");
                if (File.GetLastWriteTimeUtc(sourceManifest) < started.UtcDateTime.AddSeconds(-2))
                    throw new InvalidDataException("准备脚本未生成本次载荷清单，不能将旧载荷标记为成功。");
                var prepared = new BuildResult(null, Path.Combine(logDirectory, "result.json"), logPath,
                    projects.ReadVersion(settings.ProjectRoot), settings.PackageKind,
                    await FileSafety.Sha256Async(sourceManifest, cancellationToken).ConfigureAwait(false), started, DateTimeOffset.UtcNow);
                await SaveResultAsync(prepared, "PreparedPayload", cancellationToken).ConfigureAwait(false);
                Report(new("语音载荷准备完成，可以开始打包。", 100, "complete"));
                return prepared;
            }
            Report(new("正在验证本次产物及 SHA-256…", null, "verify"));
            var verified = await VerifyArtifactAsync(settings, scriptManifestPath!, started, cancellationToken).ConfigureAwait(false);
            var outputDirectory = string.IsNullOrWhiteSpace(settings.OutputDirectory)
                ? Path.Combine(settings.ProjectRoot, "build", "installer") : Path.GetFullPath(settings.OutputDirectory);
            FileSafety.AssertNoReparsePoints(outputDirectory);
            Directory.CreateDirectory(outputDirectory);
            var artifact = Path.Combine(outputDirectory, Path.GetFileName(verified.ArtifactPath!));
            var release = Path.Combine(outputDirectory, Path.GetFileName(verified.ReleaseManifestPath!));
            Report(new("正在导出安装包与发布清单…", null, "export"));
            await FileSafety.CopyImmutableAsync(verified.ReleaseManifestPath!, release,
                await FileSafety.Sha256Async(verified.ReleaseManifestPath!, cancellationToken).ConfigureAwait(false), cancellationToken).ConfigureAwait(false);
            await FileSafety.CopyAtomicAsync(verified.ArtifactPath!, artifact, verified.Sha256, cancellationToken).ConfigureAwait(false);
            var manifest = Path.ChangeExtension(artifact, ".build.json");
            var result = new BuildResult(artifact, manifest, logPath, settings.ProductVersion, settings.PackageKind,
                verified.Sha256, started, DateTimeOffset.UtcNow, baseVersion, release);
            await SaveResultAsync(result, settings.PackageKind == PackageKind.FullInstaller ? "Installer" : "Update", cancellationToken).ConfigureAwait(false);
            // The artifact, release manifest and build record are committed. Cancellation
            // during optional log export must not relabel the finished package as failed.
            Report(new("发布包生成成功，已完成哈希验证。请保留发布清单以生成后续增量更新。", 100, "complete"));
            try
            {
                await FileSafety.CopyAtomicAsync(logPath, Path.ChangeExtension(artifact, ".log"), null, CancellationToken.None, allowSourceWrites: true).ConfigureAwait(false);
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                Report(new("安装包已完成，输出目录中的日志副本未能保存。完整日志：" + logPath + "。" + exception.Message, null, "output"));
            }
            return result;
        }
        catch (OperationCanceledException exception)
        {
            Report(new("任务已取消；子进程已停止。日志：" + logPath, null, "cancelled", true));
            throw new OperationCanceledException("任务已取消。日志：" + logPath, exception, cancellationToken);
        }
        catch (Exception exception)
        {
            Report(new(exception.Message, null, "failed", true));
            throw new InvalidOperationException(exception.Message + Environment.NewLine + "日志：" + logPath, exception);
        }
    }

    private static void RequireReadyReport(PreflightReport report)
    {
        if (!report.CanProceed)
            throw new InvalidOperationException(string.Join(Environment.NewLine,
                report.Checks.Where(check => check.Severity == CheckSeverity.Error)
                    .Select(check => check.Name + "：" + check.Message)));
    }

    internal async Task<BuildResult> VerifyArtifactAsync(PackageSettings settings, string scriptManifestPath, DateTimeOffset started, CancellationToken cancellationToken)
    {
        FileSafety.AssertNoReparsePoints(scriptManifestPath);
        if (!File.Exists(scriptManifestPath) || new FileInfo(scriptManifestPath).Length is < 2 or > 65536)
            throw new InvalidDataException("本次构建未生成有效结果清单，不能使用目录内遗留的旧安装包。");
        using var document = JsonDocument.Parse(await File.ReadAllTextAsync(scriptManifestPath, cancellationToken).ConfigureAwait(false));
        var root = document.RootElement;
        var kind = settings.PackageKind == PackageKind.FullInstaller ? "Installer" : "Update";
        var baseVersion = settings.PackageKind == PackageKind.IncrementalUpdate ? projects.ReadBaseVersion(settings.BaseManifestPath) : null;
        var fileName = settings.PackageKind == PackageKind.FullInstaller
            ? $"AIFriendsNext-Setup-{settings.ProductVersion}.exe" : $"AIFriendsNext-Update-{baseVersion}-to-{settings.ProductVersion}.exe";
        var expected = Path.GetFullPath(Path.Combine(settings.ProjectRoot, "build", "installer", fileName));
        var expectedRelease = Path.GetFullPath(Path.Combine(settings.ProjectRoot, "build", "installer", $"AIFriendsNext-Release-{settings.ProductVersion}.aifrelease"));
        string Value(string key) => root.GetProperty(key).GetString() ?? throw new InvalidDataException("结果清单缺少字段：" + key);
        var artifact = Path.GetFullPath(Value("artifactPath"));
        var release = Path.GetFullPath(Value("releaseManifestPath"));
        var hash = Value("sha256");
        if (Value("productVersion") != settings.ProductVersion || Value("packageKind") != kind ||
            (baseVersion is not null && Value("baseVersion") != baseVersion) ||
            !StringComparer.OrdinalIgnoreCase.Equals(artifact, expected) || !StringComparer.OrdinalIgnoreCase.Equals(release, expectedRelease))
            throw new InvalidDataException("构建清单中的版本、包类型或产物来源与本次任务不一致。");
        if (!DateTimeOffset.TryParse(Value("completedAt"), out var completed) || completed < started.AddSeconds(-2) || completed > DateTimeOffset.UtcNow.AddMinutes(2))
            throw new InvalidDataException("构建清单时间不属于本次任务。");
        FileSafety.AssertNoReparsePoints(artifact);
        FileSafety.AssertNoReparsePoints(release);
        if (!File.Exists(artifact) || new FileInfo(artifact).Length < 2 || File.GetLastWriteTimeUtc(artifact) < started.UtcDateTime.AddSeconds(-2))
            throw new InvalidDataException("安装包缺失、为空或是旧产物。");
        if (hash.Length != 64 || !hash.All(Uri.IsHexDigit) ||
            !StringComparer.OrdinalIgnoreCase.Equals(hash, await FileSafety.Sha256Async(artifact, cancellationToken).ConfigureAwait(false)))
            throw new InvalidDataException("安装包 SHA-256 校验失败。");
        await using (var input = File.OpenRead(artifact))
        {
            var signature = new byte[2];
            await input.ReadExactlyAsync(signature, cancellationToken).ConfigureAwait(false);
            if (signature[0] != 'M' || signature[1] != 'Z') throw new InvalidDataException("生成的文件不是 Windows 安装程序。");
        }
        if (projects.ReadBaseVersion(release) != settings.ProductVersion)
            throw new InvalidDataException("发布清单版本与本次任务不一致。");
        return new(artifact, scriptManifestPath, "", settings.ProductVersion, settings.PackageKind, hash.ToLowerInvariant(), started, completed, baseVersion, release);
    }

    internal static BuildEvent ParseOutput(ProcessOutput output, string prefix)
    {
        if (output.Text.StartsWith(prefix, StringComparison.Ordinal))
        {
            try
            {
                using var document = JsonDocument.Parse(output.Text[prefix.Length..]);
                var root = document.RootElement;
                var stage = root.TryGetProperty("stage", out var stageValue) ? stageValue.GetString() ?? "" : "";
                var message = root.TryGetProperty("message", out var messageValue) ? messageValue.GetString() ?? stage : stage;
                double? percent = root.TryGetProperty("progress", out var percentValue) && percentValue.ValueKind == JsonValueKind.Number && percentValue.TryGetDouble(out var value) ? Math.Clamp(value, 0, 100) : null;
                return new(message, percent, stage, output.IsError);
            }
            catch (JsonException) { }
            catch (InvalidOperationException) { }
        }
        return new(output.Text, null, "output", output.IsError);
    }

    private static async Task SaveResultAsync(BuildResult result, string kind, CancellationToken cancellationToken)
    {
        var destination = result.ManifestPath!;
        var temporary = destination + "." + Guid.NewGuid().ToString("N") + ".tmp";
        var bytes = JsonSerializer.SerializeToUtf8Bytes(new
        {
            formatVersion = 1, productVersion = result.Version, packageKind = kind, baseVersion = result.BaseVersion,
            artifactPath = result.ArtifactPath, releaseManifestPath = result.ReleaseManifestPath,
            sha256 = result.Sha256, startedAt = result.StartedAt, completedAt = result.CompletedAt, logPath = result.LogPath
        }, SettingsStore.JsonOptions);
        try
        {
            await File.WriteAllBytesAsync(temporary, bytes, cancellationToken).ConfigureAwait(false);
            cancellationToken.ThrowIfCancellationRequested();
            File.Move(temporary, destination, true);
        }
        finally { FileSafety.DeleteTemporary(temporary); }
    }
}
