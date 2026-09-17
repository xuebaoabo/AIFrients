using System.Buffers.Binary;
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using AIFriendsPackageStudio.Core;

var workspace = Path.Combine(Path.GetTempPath(), "AIFriends Package Studio 测试 " + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(workspace);
var tests = new (string Name, Func<Task> Run)[]
{
    ("Version validation and lossless atomic update", VersionTests),
    ("Repository lease exclusion and cancellation", LockTests),
    ("Literal Unicode and shell metacharacter arguments", ArgumentTests),
    ("Cancellation terminates owned process tree", CancellationTests),
    ("Artifact provenance, freshness, checksum and atomic export", ArtifactTests),
    ("Independent settings and failed build recovery", SettingsAndBuildTests),
    ("Incremental baseline arguments, version ordering and result verification", IncrementalBuildTests)
};
var failed = 0;
try
{
    foreach (var test in tests)
    {
        try { await test.Run(); Console.WriteLine("PASS " + test.Name); }
        catch (Exception exception) { failed++; Console.Error.WriteLine("FAIL " + test.Name + Environment.NewLine + exception); }
    }
}
finally
{
    var full = Path.GetFullPath(workspace);
    if (full.StartsWith(Path.GetFullPath(Path.GetTempPath()), StringComparison.OrdinalIgnoreCase) && Path.GetFileName(full).StartsWith("AIFriends Package Studio 测试 ", StringComparison.Ordinal))
        Directory.Delete(full, true);
}
Console.WriteLine($"{tests.Length - failed}/{tests.Length} Package Studio checks passed.");
return failed == 0 ? 0 : 1;

string NewProject(string name)
{
    var root = Path.Combine(workspace, name);
    Directory.CreateDirectory(Path.Combine(root, "scripts"));
    Directory.CreateDirectory(Path.Combine(root, "apps", "character-host"));
    File.WriteAllText(Path.Combine(root, "scripts", "build-installer.ps1"), "exit 0");
    File.WriteAllText(Path.Combine(root, "CMakeLists.txt"), "cmake_minimum_required(VERSION 3.24)\r\nproject(AIFriendsNext VERSION 0.1.0 LANGUAGES CXX)\r\n# 中文保持\r\n", new UTF8Encoding(true));
    return root;
}

Task VersionTests()
{
    var root = NewProject("版本保留");
    var projects = new ProjectService();
    var path = Path.Combine(root, "CMakeLists.txt");
    var original = File.ReadAllBytes(path);
    Assert(projects.ReadVersion(root) == "0.1.0", "read version");
    foreach (var invalid in new[] { "0.0.0", "1.2", "1.2.3.4", "65536.0.1", "01.2.3", "1.2.3;exit", "1.2.3\n", " 1.2.3" })
    {
        Assert(projects.ValidateVersion(invalid) is not null, "invalid version: " + invalid);
        Throws<ArgumentException>(() => projects.UpdateVersion(root, invalid));
        Assert(original.SequenceEqual(File.ReadAllBytes(path)), "invalid update unchanged");
    }
    projects.UpdateVersion(root, "1.2.3", "0.1.0");
    var after = File.ReadAllBytes(path);
    Assert(after.AsSpan().StartsWith(Encoding.UTF8.Preamble), "BOM preserved");
    Assert(Encoding.UTF8.GetString(after) == Encoding.UTF8.GetString(original).Replace("0.1.0", "1.2.3", StringComparison.Ordinal), "only version changes");
    Throws<InvalidOperationException>(() => projects.UpdateVersion(root, "1.2.4", "0.1.0"));
    File.AppendAllText(path, "project(AIFriendsNext VERSION 3.4.5 LANGUAGES CXX)\r\n");
    Throws<InvalidDataException>(() => projects.UpdateVersion(root, "1.2.4"));
    Assert(!Directory.EnumerateFiles(root, "*.tmp").Any(), "temporary files cleaned");
    return Task.CompletedTask;
}

async Task LockTests()
{
    var root = NewProject("并发锁");
    using (await ProjectOperationLease.AcquireAsync(root))
    {
        await ThrowsAsync<InvalidOperationException>(() => ProjectOperationLease.AcquireAsync(root));
        Throws<InvalidOperationException>(() => new ProjectService().UpdateVersion(root, "0.1.1"));
    }
    using var cancelled = new CancellationTokenSource(); cancelled.Cancel();
    await ThrowsAsync<OperationCanceledException>(() => ProjectOperationLease.AcquireAsync(root, cancelled.Token));
    using (await ProjectOperationLease.AcquireAsync(root)) { }
    using (await ProjectOperationLease.AcquireAsync(root)) { }
}

async Task ArgumentTests()
{
    var root = NewProject("参数 空格 & 分号");
    var script = Path.Combine(root, "echo values.ps1");
    File.WriteAllText(script, "param([string] $InputValue)\n[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)\n[Console]::WriteLine($InputValue)\n", new UTF8Encoding(true));
    var value = "中文 spaces & ; $(throw 'injected') ` whoami | > [name]";
    var info = ProcessRunner.CreatePowerShellStartInfo(root, script, ["-InputValue", value]);
    Assert(!info.UseShellExecute && info.ArgumentList.Contains(value), "literal ArgumentList");
    var lines = new List<string>();
    var code = await new ProcessRunner().RunAsync(info, output => { lock (lines) lines.Add(output.Text); });
    Assert(code == 0 && lines.Contains(value), "exact literal roundtrip");
}

async Task CancellationTests()
{
    var root = NewProject("取消子进程");
    var childScript = Path.Combine(root, "child.ps1");
    var parentScript = Path.Combine(root, "parent.ps1");
    File.WriteAllText(childScript, "Start-Sleep -Seconds 90\n");
    File.WriteAllText(parentScript, "param([string] $ChildScript)\n$p = Start-Process -FilePath (Join-Path $PSHOME 'powershell.exe') -ArgumentList @('-NoProfile','-File',('" + '\"' + "' + $ChildScript + '" + '\"' + "')) -WindowStyle Hidden -PassThru\n[Console]::WriteLine('CHILD:' + $p.Id)\nStart-Sleep -Seconds 90\n");
    using var cancellation = new CancellationTokenSource(TimeSpan.FromSeconds(12));
    var childReady = new TaskCompletionSource<int>(TaskCreationOptions.RunContinuationsAsynchronously);
    var task = new ProcessRunner().RunAsync(ProcessRunner.CreatePowerShellStartInfo(root, parentScript, ["-ChildScript", childScript]),
        output => { if (output.Text.StartsWith("CHILD:", StringComparison.Ordinal)) childReady.TrySetResult(int.Parse(output.Text[6..])); }, cancellation.Token);
    var childId = await childReady.Task.WaitAsync(TimeSpan.FromSeconds(10));
    cancellation.Cancel();
    await ThrowsAsync<OperationCanceledException>(() => task);
    try
    {
        using var child = Process.GetProcessById(childId);
        Assert(child.HasExited || child.WaitForExit(3000), "child process terminated");
    }
    catch (ArgumentException) { }
}

async Task ArtifactTests()
{
    var root = NewProject("结果验证");
    var settings = new PackageSettings { ProjectRoot = root, ProductVersion = "0.2.0", OutputDirectory = Path.Combine(root, "导出 & 路径") };
    var output = Path.Combine(root, "build", "installer"); Directory.CreateDirectory(output);
    var artifact = Path.Combine(output, "AIFriendsNext-Setup-0.2.0.exe");
    var release = Path.Combine(output, "AIFriendsNext-Release-0.2.0.aifrelease");
    var manifest = Path.Combine(root, "result.json");
    var started = DateTimeOffset.UtcNow;
    File.WriteAllBytes(artifact, "MZ fake test payload"u8.ToArray());
    WriteRelease(release, 0, 2, 0);
    var hash = await FileSafety.Sha256Async(artifact, CancellationToken.None);
    void WriteResult(string? path = null, string? checksum = null) => File.WriteAllText(manifest, JsonSerializer.Serialize(new
    {
        productVersion = "0.2.0", packageKind = "Installer", artifactPath = path ?? artifact,
        releaseManifestPath = release, sha256 = checksum ?? hash, completedAt = DateTimeOffset.UtcNow
    }));
    var service = new PackagingService();
    await ThrowsAsync<InvalidDataException>(() => service.VerifyArtifactAsync(settings, manifest, started, default));
    WriteResult();
    Assert((await service.VerifyArtifactAsync(settings, manifest, started, default)).ArtifactPath == artifact, "valid result accepted");
    WriteResult(Path.Combine(root, "other.exe"));
    await ThrowsAsync<InvalidDataException>(() => service.VerifyArtifactAsync(settings, manifest, started, default));
    WriteResult(checksum: new string('a', 64));
    await ThrowsAsync<InvalidDataException>(() => service.VerifyArtifactAsync(settings, manifest, started, default));
    WriteResult(); File.SetLastWriteTimeUtc(artifact, started.UtcDateTime.AddMinutes(-10));
    await ThrowsAsync<InvalidDataException>(() => service.VerifyArtifactAsync(settings, manifest, started, default));
    File.SetLastWriteTimeUtc(artifact, DateTime.UtcNow);
    Directory.CreateDirectory(settings.OutputDirectory);
    var destination = Path.Combine(settings.OutputDirectory, "old.exe"); File.WriteAllText(destination, "old valid package");
    await ThrowsAsync<InvalidDataException>(() => FileSafety.CopyAtomicAsync(artifact, destination, new string('a', 64), default));
    Assert(File.ReadAllText(destination) == "old valid package", "failed export preserves old file");
    using var cancelled = new CancellationTokenSource(); cancelled.Cancel();
    await ThrowsAsync<OperationCanceledException>(() => FileSafety.CopyAtomicAsync(artifact, destination, hash, cancelled.Token));
    Assert(File.ReadAllText(destination) == "old valid package", "cancelled export preserves old file");
    await FileSafety.CopyAtomicAsync(artifact, destination, hash, default);
    Assert((await FileSafety.Sha256Async(destination, default)) == hash, "successful atomic export");
    var immutable = Path.Combine(settings.OutputDirectory, "immutable.aifrelease");
    File.WriteAllText(immutable, "previous baseline");
    await ThrowsAsync<InvalidDataException>(() => FileSafety.CopyImmutableAsync(artifact, immutable, hash, default));
    Assert(File.ReadAllText(immutable) == "previous baseline", "different existing baseline never overwritten");
    var identical = Path.Combine(settings.OutputDirectory, "identical.aifrelease");
    await FileSafety.CopyImmutableAsync(artifact, identical, hash, default);
    var originalTime = DateTime.UtcNow.AddDays(-1); File.SetLastWriteTimeUtc(identical, originalTime);
    await FileSafety.CopyImmutableAsync(artifact, identical, hash, default);
    Assert(File.GetLastWriteTimeUtc(identical) == originalTime, "identical existing baseline reused without rewriting");
    Assert(new ProjectService().ReadBaseVersion(release) == "0.2.0", "release binary version");
    File.WriteAllBytes(release, new byte[36]);
    Throws<InvalidDataException>(() => new ProjectService().ReadBaseVersion(release));
}

async Task SettingsAndBuildTests()
{
    var stage = PackagingService.ParseOutput(new ProcessOutput("TEST:{\"stage\":\"compress\",\"message\":\"压缩中\",\"progress\":null}"), "TEST:");
    Assert(stage.Stage == "compress" && stage.Progress is null && stage.Message == "压缩中", "unknown progress preserves structured stage");
    var root = NewProject("业务失败释放锁");
    var store = new SettingsStore(Path.Combine(workspace, "isolated settings"));
    var settings = new PackageSettings { ProjectRoot = root, ProductVersion = "0.1.1", PythonRoot = "C:\\含 空格\\Python", BaseManifestPath = "baseline.aifrelease" };
    store.Save(settings);
    Assert(store.Load().PythonRoot == settings.PythonRoot && store.Load().ProductVersion == settings.ProductVersion, "settings roundtrip");
    var service = new PackagingService(new FakeRunner((_, _) => Task.FromResult(9)), new ReadyPreflight(), store);
    await ThrowsAsync<InvalidOperationException>(() => service.BuildAsync(settings));
    Assert(new ProjectService().ReadVersion(root) == "0.1.1", "explicit build saves version");
    using (await ProjectOperationLease.AcquireAsync(root)) { }
    Assert(Directory.EnumerateFiles(store.StorageDirectory, "build.log", SearchOption.AllDirectories).Any(), "failure log retained");
    using var cancellation = new CancellationTokenSource();
    var running = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    service = new PackagingService(new FakeRunner(async (_, token) => { running.TrySetResult(); await Task.Delay(90000, token); return 0; }), new ReadyPreflight(), store);
    var task = service.BuildAsync(settings, cancellationToken: cancellation.Token);
    await running.Task;
    cancellation.Cancel();
    await ThrowsAsync<OperationCanceledException>(() => task);
    using (await ProjectOperationLease.AcquireAsync(root)) { }
    settings.OutputDirectory = Path.Combine(root, "发布 导出");
    service = new PackagingService(new FakeRunner(async (info, token) =>
    {
        var values = info.ArgumentList.ToList();
        var manifest = values[values.IndexOf("-OutputManifest") + 1];
        var output = Path.Combine(root, "build", "installer"); Directory.CreateDirectory(output);
        var artifact = Path.Combine(output, "AIFriendsNext-Setup-0.1.1.exe");
        var release = Path.Combine(output, "AIFriendsNext-Release-0.1.1.aifrelease");
        File.WriteAllBytes(artifact, "MZ unit test build"u8.ToArray()); WriteRelease(release, 0, 1, 1);
        var checksum = await FileSafety.Sha256Async(artifact, token);
        await File.WriteAllTextAsync(manifest, JsonSerializer.Serialize(new
        {
            productVersion = "0.1.1", packageKind = "Installer", artifactPath = artifact,
            releaseManifestPath = release, sha256 = checksum, completedAt = DateTimeOffset.UtcNow
        }), token);
        return 0;
    }), new ReadyPreflight(), store);
    var result = await service.BuildAsync(settings);
    Assert(File.Exists(result.ArtifactPath) && File.Exists(result.ReleaseManifestPath) && File.Exists(result.ManifestPath), "successful build exports complete results");
    Assert(File.Exists(Path.ChangeExtension(result.ArtifactPath, ".log")), "open build log exports without sharing conflict");
    var baselineBytes = File.ReadAllBytes(result.ReleaseManifestPath!);
    File.WriteAllText(result.ArtifactPath!, "previous published installer");
    File.WriteAllText(result.ReleaseManifestPath!, "different release baseline for this version");
    await ThrowsAsync<InvalidOperationException>(() => service.BuildAsync(settings));
    Assert(File.ReadAllText(result.ArtifactPath!) == "previous published installer", "baseline conflict fails before any installer replacement");
    Assert(File.ReadAllText(result.ReleaseManifestPath!) == "different release baseline for this version", "conflicting published baseline retained");
    File.WriteAllBytes(result.ReleaseManifestPath!, baselineBytes);
    await service.BuildAsync(settings);
    Assert(File.ReadAllBytes(result.ReleaseManifestPath!).SequenceEqual(baselineBytes), "identical baseline permits rebuild export");
}

void WriteRelease(string path, uint major, uint minor, uint patch)
{
    var header = new byte[36]; "AIFREL01"u8.CopyTo(header);
    BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(8), 1);
    BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(12), major);
    BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(16), minor);
    BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(20), patch);
    BinaryPrimitives.WriteUInt64LittleEndian(header.AsSpan(28), 1);
    File.WriteAllBytes(path, header);
}

async Task IncrementalBuildTests()
{
    var root = NewProject("增量 & 升级");
    var baseline = Path.Combine(root, "基线 & 空格 ; $(literal).aifrelease");
    WriteRelease(baseline, 0, 1, 0);
    var settings = new PackageSettings
    {
        ProjectRoot = root, ProductVersion = "0.2.0", PackageKind = PackageKind.IncrementalUpdate,
        BaseManifestPath = baseline, OutputDirectory = Path.Combine(root, "升级发布")
    };
    var store = new SettingsStore(Path.Combine(workspace, "incremental-settings"));
    var wrongBase = true;
    var calls = 0;
    var runner = new FakeRunner(async (info, token) =>
    {
        calls++;
        var arguments = info.ArgumentList.ToList();
        Assert(arguments[arguments.IndexOf("-PackageKind") + 1] == "Update", "update kind passed");
        Assert(arguments[arguments.IndexOf("-BaseManifest") + 1] == baseline, "baseline literal path passed");
        var manifest = arguments[arguments.IndexOf("-OutputManifest") + 1];
        Assert(Path.GetFileName(manifest).EndsWith(".json", StringComparison.Ordinal), "unique build-result manifest passed");
        var output = Path.Combine(root, "build", "installer"); Directory.CreateDirectory(output);
        var artifact = Path.Combine(output, "AIFriendsNext-Update-0.1.0-to-0.2.0.exe");
        var release = Path.Combine(output, "AIFriendsNext-Release-0.2.0.aifrelease");
        File.WriteAllBytes(artifact, "MZ changed files payload"u8.ToArray()); WriteRelease(release, 0, 2, 0);
        await File.WriteAllTextAsync(manifest, JsonSerializer.Serialize(new
        {
            productVersion = "0.2.0", packageKind = "Update", baseVersion = wrongBase ? "0.0.9" : "0.1.0",
            artifactPath = artifact, releaseManifestPath = release,
            sha256 = await FileSafety.Sha256Async(artifact, token), completedAt = DateTimeOffset.UtcNow
        }), token);
        return 0;
    });
    var service = new PackagingService(runner, new ReadyPreflight(), store);
    settings.ProductVersion = "0.1.0";
    await ThrowsAsync<InvalidOperationException>(() => service.BuildAsync(settings));
    settings.ProductVersion = "0.0.9";
    await ThrowsAsync<InvalidOperationException>(() => service.BuildAsync(settings));
    Assert(calls == 0 && new ProjectService().ReadVersion(root) == "0.1.0", "non-increasing update fails before script or version mutation");
    settings.ProductVersion = "0.2.0";
    await ThrowsAsync<InvalidOperationException>(() => service.BuildAsync(settings));
    Assert(!Directory.Exists(settings.OutputDirectory), "mismatched base cannot be exported");
    wrongBase = false;
    var result = await service.BuildAsync(settings);
    Assert(result.BaseVersion == "0.1.0" && result.PackageKind == PackageKind.IncrementalUpdate, "correct incremental result identity");
    Assert(Path.GetFileName(result.ArtifactPath) == "AIFriendsNext-Update-0.1.0-to-0.2.0.exe", "baseline-to-target naming");
    Assert(new ProjectService().ReadBaseVersion(result.ReleaseManifestPath!) == "0.2.0", "new release baseline exported");
    Assert(Path.GetDirectoryName(result.ArtifactPath) == settings.OutputDirectory, "selected output directory used");
    using var resultJson = JsonDocument.Parse(File.ReadAllText(result.ManifestPath!));
    Assert(resultJson.RootElement.GetProperty("baseVersion").GetString() == "0.1.0", "exported result records base version");
}

static void Assert(bool condition, string message) { if (!condition) throw new InvalidOperationException("Assertion failed: " + message); }
static void Throws<T>(Action action) where T : Exception
{
    try { action(); } catch (T) { return; }
    throw new InvalidOperationException("Expected " + typeof(T).Name);
}
static async Task ThrowsAsync<T>(Func<Task> action) where T : Exception
{
    try { await action(); } catch (T) { return; }
    throw new InvalidOperationException("Expected " + typeof(T).Name);
}

sealed class ReadyPreflight : IPreflightService
{
    public Task<PreflightReport> CheckAsync(PackageSettings settings, bool preparingPayload, CancellationToken cancellationToken = default)
        => Task.FromResult(new PreflightReport([]));
}
sealed class FakeRunner(Func<ProcessStartInfo, CancellationToken, Task<int>> run) : IProcessRunner
{
    public Task<int> RunAsync(ProcessStartInfo startInfo, Action<ProcessOutput>? output = null, CancellationToken cancellationToken = default) => run(startInfo, cancellationToken);
}
