using System.Security.Cryptography;

namespace AIFriendsPackageStudio.Core;

internal static class FileSafety
{
    public static void AssertNoReparsePoints(string path)
    {
        var full = Path.GetFullPath(path);
        var root = Path.GetPathRoot(full)!;
        var current = root;
        foreach (var part in full[root.Length..].Split([Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar], StringSplitOptions.RemoveEmptyEntries))
        {
            current = Path.Combine(current, part);
            if ((File.Exists(current) || Directory.Exists(current)) &&
                (File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0)
                throw new IOException("为保护发布文件，不支持符号链接或目录联接：" + current);
        }
    }

    public static void WriteDurable(string path, ReadOnlySpan<byte> bytes)
    {
        using var stream = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        stream.Write(bytes);
        stream.Flush(true);
    }

    public static void DeleteTemporary(string path)
    {
        try { if (File.Exists(path)) File.Delete(path); }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    public static async Task<string> Sha256Async(string path, CancellationToken cancellationToken)
    {
        await using var input = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read, 131072, true);
        return Convert.ToHexString(await SHA256.HashDataAsync(input, cancellationToken).ConfigureAwait(false)).ToLowerInvariant();
    }

    public static Task CopyImmutableAsync(string source, string destination, string expectedHash, CancellationToken cancellationToken)
        => CopyAtomicAsync(source, destination, expectedHash, cancellationToken, preserveExisting: true);

    public static async Task CopyAtomicAsync(string source, string destination, string? expectedHash, CancellationToken cancellationToken, bool allowSourceWrites = false, bool preserveExisting = false)
    {
        source = Path.GetFullPath(source);
        destination = Path.GetFullPath(destination);
        AssertNoReparsePoints(source);
        AssertNoReparsePoints(destination);
        if (StringComparer.OrdinalIgnoreCase.Equals(source, destination)) return;
        if (preserveExisting && expectedHash is null)
            throw new ArgumentException("不可变发布清单必须提供 SHA-256。", nameof(expectedHash));
        async Task ValidateExistingAsync()
        {
            if (!StringComparer.OrdinalIgnoreCase.Equals(expectedHash, await Sha256Async(destination, cancellationToken).ConfigureAwait(false)))
                throw new InvalidDataException("输出目录已存在同版本但内容不同的发布清单，已保留原文件。请递增版本或选择其他输出目录：" + destination);
        }
        if (preserveExisting && File.Exists(destination))
        {
            await ValidateExistingAsync().ConfigureAwait(false);
            return;
        }
        Directory.CreateDirectory(Path.GetDirectoryName(destination)!);
        var temporary = destination + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            await using (var input = new FileStream(source, FileMode.Open, FileAccess.Read, allowSourceWrites ? FileShare.ReadWrite : FileShare.Read, 131072, true))
            await using (var output = new FileStream(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None, 131072, true))
            {
                await input.CopyToAsync(output, cancellationToken).ConfigureAwait(false);
                output.Flush(true);
            }
            if (expectedHash is not null && !StringComparer.OrdinalIgnoreCase.Equals(expectedHash, await Sha256Async(temporary, cancellationToken).ConfigureAwait(false)))
                throw new InvalidDataException("导出文件 SHA-256 与构建产物不一致，原文件已保留。");
            cancellationToken.ThrowIfCancellationRequested();
            try { File.Move(temporary, destination, !preserveExisting); }
            catch (IOException) when (preserveExisting && File.Exists(destination))
            {
                // A publisher may have won the race after the first existence check.
                // Reuse identical releases, but never replace an existing baseline.
                await ValidateExistingAsync().ConfigureAwait(false);
            }
        }
        finally { DeleteTemporary(temporary); }
    }
}
