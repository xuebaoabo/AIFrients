using System.Text;
using System.Text.RegularExpressions;
using System.Buffers.Binary;

namespace AIFriendsPackageStudio.Core;

public sealed partial class ProjectService
{
    [GeneratedRegex(@"(?im)^\s*project\s*\(\s*AIFriendsNext\s+VERSION\s+(?<version>[0-9]+\.[0-9]+\.[0-9]+)\s+LANGUAGES\s+CXX\s*\)\s*$")]
    private static partial Regex ProjectDeclaration();

    [GeneratedRegex(@"\A(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\z")]
    private static partial Regex ProductVersionPattern();

    public string? FindProjectRoot(string start)
    {
        try
        {
            var current = new DirectoryInfo(Path.GetFullPath(start));
            while (current is not null)
            {
                if (File.Exists(Path.Combine(current.FullName, "CMakeLists.txt")) &&
                    Directory.Exists(Path.Combine(current.FullName, "apps", "character-host")) &&
                    File.Exists(Path.Combine(current.FullName, "scripts", "build-installer.ps1")))
                    return current.FullName;
                current = current.Parent;
            }
        }
        catch (Exception exception) when (exception is ArgumentException or IOException or UnauthorizedAccessException) { }
        return null;
    }

    public string? ValidateVersion(string version)
    {
        if (string.IsNullOrEmpty(version) || !ProductVersionPattern().IsMatch(version))
            return "版本号必须为 major.minor.patch，例如 0.1.1；不接受空格或前导零。";
        if (version == "0.0.0") return "发布版本不能为 0.0.0，请使用非零版本。";
        return version.Split('.').Any(part => !ushort.TryParse(part, out _))
            ? "版本号每一段必须在 0 至 65535 之间。" : null;
    }

    public string ReadVersion(string projectRoot)
    {
        var source = File.ReadAllText(Path.Combine(projectRoot, "CMakeLists.txt"));
        return MatchVersion(source).Value;
    }

    internal string GetNextVersion(string version)
    {
        if (ValidateVersion(version) is { } error) throw new ArgumentException(error, nameof(version));
        Version current = Version.Parse(version);
        if (current.Build < ushort.MaxValue) return $"{current.Major}.{current.Minor}.{current.Build + 1}";
        if (current.Minor < ushort.MaxValue) return $"{current.Major}.{current.Minor + 1}.0";
        if (current.Major < ushort.MaxValue) return $"{current.Major + 1}.0.0";
        throw new InvalidOperationException("当前版本已达到可发布版本上限，不能继续递增。");
    }

    public string ReadBaseVersion(string manifestPath)
    {
        FileSafety.AssertNoReparsePoints(manifestPath);
        using var stream = File.OpenRead(manifestPath);
        if (stream.Length is < 36 or > 33554432)
            throw new InvalidDataException("基线清单长度不合法，请选择成功发布时生成的 .aifrelease 文件。");
        Span<byte> header = stackalloc byte[36];
        stream.ReadExactly(header);
        if (!header[..8].SequenceEqual("AIFREL01"u8) || BinaryPrimitives.ReadUInt32LittleEndian(header[8..]) != 1)
            throw new InvalidDataException("基线清单格式不兼容，请选择 .aifrelease 发布清单。");
        var major = BinaryPrimitives.ReadUInt32LittleEndian(header[12..]);
        var minor = BinaryPrimitives.ReadUInt32LittleEndian(header[16..]);
        var patch = BinaryPrimitives.ReadUInt32LittleEndian(header[20..]);
        var revision = BinaryPrimitives.ReadUInt32LittleEndian(header[24..]);
        var count = BinaryPrimitives.ReadUInt64LittleEndian(header[28..]);
        if (major > 65535 || minor > 65535 || patch > 65535 || revision != 0 || count is < 1 or > 65534 || (major | minor | patch) == 0)
            throw new InvalidDataException("基线清单版本或文件数不合法，仅支持三段非零发布版本。");
        return $"{major}.{minor}.{patch}";
    }

    // This public entry point shares the same repository lock as builds and payload preparation.
    public void UpdateVersion(string projectRoot, string version, string? expectedVersion = null)
    {
        using var lease = ProjectOperationLease.AcquireAsync(projectRoot).GetAwaiter().GetResult();
        UpdateVersionUnderLock(projectRoot, version, expectedVersion);
    }

    internal void UpdateVersionUnderLock(string projectRoot, string version, string? expectedVersion = null)
    {
        if (ValidateVersion(version) is { } error) throw new ArgumentException(error, nameof(version));
        var path = Path.GetFullPath(Path.Combine(projectRoot, "CMakeLists.txt"));
        FileSafety.AssertNoReparsePoints(path);
        var original = File.ReadAllBytes(path);
        var hasBom = original.AsSpan().StartsWith(Encoding.UTF8.Preamble);
        var source = new UTF8Encoding(false, true).GetString(original, hasBom ? 3 : 0, original.Length - (hasBom ? 3 : 0));
        var group = MatchVersion(source);
        if (expectedVersion is not null && !StringComparer.Ordinal.Equals(group.Value, expectedVersion))
            throw new InvalidOperationException("项目版本在操作期间发生变化，请重新读取后再打包。");
        if (group.Value == version) return;
        var updated = source[..group.Index] + version + source[(group.Index + group.Length)..];
        var encoded = new UTF8Encoding(hasBom).GetBytes(updated);
        if (hasBom) encoded = [.. Encoding.UTF8.Preamble, .. encoded];
        var temporary = path + ".package-studio-" + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            FileSafety.WriteDurable(temporary, encoded);
            if (!original.AsSpan().SequenceEqual(File.ReadAllBytes(path)))
                throw new InvalidOperationException("CMakeLists.txt 在操作期间被修改，已停止覆盖，请重试。");
            File.Move(temporary, path, true);
        }
        finally { FileSafety.DeleteTemporary(temporary); }
    }

    private Group MatchVersion(string source)
    {
        var matches = ProjectDeclaration().Matches(source);
        if (matches.Count != 1)
            throw new InvalidDataException("CMakeLists.txt 必须包含唯一的 project(AIFriendsNext VERSION x.y.z LANGUAGES CXX) 声明。");
        var group = matches[0].Groups["version"];
        if (ValidateVersion(group.Value) is { } error) throw new InvalidDataException(error);
        return group;
    }
}
