using System.Security.Cryptography;
using System.Text;

namespace AIFriendsPackageStudio.Core;

internal sealed class ProjectOperationLease : IDisposable
{
    private readonly ManualResetEventSlim release = new(false);
    private readonly TaskCompletionSource stopped = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private int disposed;

    public static async Task<ProjectOperationLease> AcquireAsync(string projectRoot, CancellationToken cancellationToken = default)
    {
        cancellationToken.ThrowIfCancellationRequested();
        var normalized = Path.TrimEndingDirectorySeparator(Path.GetFullPath(projectRoot)).ToUpperInvariant();
        FileSafety.AssertNoReparsePoints(normalized);
        // Global protects the same checkout across concurrent Windows sign-in sessions.
        var name = "Global\\AIFriendsPackageStudio-" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(normalized)));
        var lease = new ProjectOperationLease();
        var acquired = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        // Mutex ownership is thread-affine: a dedicated thread owns and releases it across async continuations.
        var thread = new Thread(() =>
        {
            try
            {
                using var mutex = new Mutex(false, name);
                bool owns;
                try { owns = mutex.WaitOne(0); }
                catch (AbandonedMutexException) { owns = true; }
                if (!owns) throw new InvalidOperationException("此项目正在准备载荷或打包，请等待当前任务结束。");
                try { acquired.TrySetResult(); lease.release.Wait(); }
                finally { mutex.ReleaseMutex(); }
            }
            catch (Exception exception) { acquired.TrySetException(exception); }
            finally { lease.stopped.TrySetResult(); }
        }) { IsBackground = true, Name = "Package Studio repository lock" };
        thread.Start();
        try
        {
            await acquired.Task.ConfigureAwait(false);
            cancellationToken.ThrowIfCancellationRequested();
            return lease;
        }
        catch { lease.Dispose(); throw; }
    }

    public void Dispose()
    {
        if (Interlocked.Exchange(ref disposed, 1) != 0) return;
        release.Set();
        stopped.Task.GetAwaiter().GetResult();
        release.Dispose();
    }
}
