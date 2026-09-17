using System.Diagnostics;
using System.Text;

namespace AIFriendsPackageStudio.Core;

public interface IProcessRunner
{
    Task<int> RunAsync(ProcessStartInfo startInfo, Action<ProcessOutput>? output = null, CancellationToken cancellationToken = default);
}

public sealed class ProcessRunner : IProcessRunner
{
    public static ProcessStartInfo CreatePowerShellStartInfo(string projectRoot, string scriptPath, IEnumerable<string> arguments)
    {
        var powerShell = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "WindowsPowerShell", "v1.0", "powershell.exe");
        var startInfo = new ProcessStartInfo(powerShell) { WorkingDirectory = Path.GetFullPath(projectRoot) };
        foreach (var argument in new[] { "-NoLogo", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-File", Path.GetFullPath(scriptPath) }.Concat(arguments))
            startInfo.ArgumentList.Add(argument);
        Configure(startInfo);
        return startInfo;
    }

    public async Task<int> RunAsync(ProcessStartInfo startInfo, Action<ProcessOutput>? output = null, CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        Configure(startInfo);
        using var process = new Process { StartInfo = startInfo };
        if (!process.Start()) throw new InvalidOperationException("无法启动打包子进程。");
        process.StandardInput.Close();
        // Only this Process instance and its descendants are ever terminated.
        using var registration = cancellationToken.Register(() =>
        {
            try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
            catch (InvalidOperationException) { }
            catch (System.ComponentModel.Win32Exception) { }
        });
        Exception? outputFailure = null;
        async Task DrainAsync(StreamReader reader, bool isError)
        {
            while (await reader.ReadLineAsync().ConfigureAwait(false) is { } line)
            {
                try { output?.Invoke(new ProcessOutput(line, isError)); }
                catch (Exception exception) { Interlocked.CompareExchange(ref outputFailure, exception, null); }
            }
        }
        var standardOutput = DrainAsync(process.StandardOutput, false);
        var standardError = DrainAsync(process.StandardError, true);
        try
        {
            await process.WaitForExitAsync(CancellationToken.None).ConfigureAwait(false);
            await Task.WhenAll(standardOutput, standardError).ConfigureAwait(false);
            cancellationToken.ThrowIfCancellationRequested();
            if (outputFailure is not null) throw new IOException("记录子进程输出失败。", outputFailure);
            return process.ExitCode;
        }
        catch
        {
            try { if (!process.HasExited) process.Kill(entireProcessTree: true); }
            catch (InvalidOperationException) { }
            catch (System.ComponentModel.Win32Exception) { }
            throw;
        }
    }

    private static void Configure(ProcessStartInfo startInfo)
    {
        startInfo.UseShellExecute = false;
        startInfo.CreateNoWindow = true;
        startInfo.RedirectStandardOutput = true;
        startInfo.RedirectStandardError = true;
        startInfo.RedirectStandardInput = true;
        startInfo.StandardOutputEncoding = new UTF8Encoding(false);
        startInfo.StandardErrorEncoding = new UTF8Encoding(false);
        startInfo.Environment["DOTNET_CLI_TELEMETRY_OPTOUT"] = "1";
        startInfo.Environment["DOTNET_NOLOGO"] = "1";
    }
}
