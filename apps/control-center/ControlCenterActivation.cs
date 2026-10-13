using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using System.Text;
using Microsoft.Win32.SafeHandles;

namespace AIFriendsControlCenter;

/// <summary>Forwards only a page name to the existing user/session window.</summary>
internal sealed class ControlCenterActivation(string instanceKey) : IDisposable
{
    private const int MaximumPageBytes = 32;
    private readonly string _pipeName = $"{ControlCenterApplication.ActivationPipePrefix}.{instanceKey}";
    private readonly CancellationTokenSource _lifetime = new();
    private Task? _listener;
    private int _disposeStarted;

    public static string NormalizePage(string? page) => ControlCenterNavigation.NormalizePage(page);

    public void Start(MainWindow window) => _listener = ListenAsync(window, _lifetime.Token);

    public async Task ForwardAsync(string page)
    {
        using var timeout = new CancellationTokenSource(TimeSpan.FromSeconds(6));
        await using var pipe = new NamedPipeClientStream(".", _pipeName, PipeDirection.InOut,
            PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
        await pipe.ConnectAsync(5000, timeout.Token);
        if (GetNamedPipeServerProcessId(pipe.SafePipeHandle, out uint processId))
            AllowSetForegroundWindow(processId);
        byte[] body = Encoding.UTF8.GetBytes(NormalizePage(page));
        byte[] header = new byte[sizeof(uint)];
        BinaryPrimitives.WriteUInt32LittleEndian(header, (uint)body.Length);
        await pipe.WriteAsync(header, timeout.Token);
        await pipe.WriteAsync(body, timeout.Token);
        byte[] acknowledgement = new byte[1];
        await pipe.ReadExactlyAsync(acknowledgement, timeout.Token);
        if (acknowledgement[0] != 1)
            throw new InvalidDataException("Window activation was not acknowledged.");
    }

    private async Task ListenAsync(MainWindow window, CancellationToken cancellationToken)
    {
        while (!cancellationToken.IsCancellationRequested)
        {
            try
            {
                await using var pipe = new NamedPipeServerStream(_pipeName, PipeDirection.InOut, 1,
                    PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
                await pipe.WaitForConnectionAsync(cancellationToken).ConfigureAwait(false);
                using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
                timeout.CancelAfter(TimeSpan.FromSeconds(3));
                byte[] header = new byte[sizeof(uint)];
                await pipe.ReadExactlyAsync(header, timeout.Token).ConfigureAwait(false);
                uint length = BinaryPrimitives.ReadUInt32LittleEndian(header);
                if (length is 0 or > MaximumPageBytes) continue;
                byte[] body = new byte[(int)length];
                await pipe.ReadExactlyAsync(body, timeout.Token).ConfigureAwait(false);
                string page = new UTF8Encoding(false, true).GetString(body);
                // A queued UI callback must expire with its request or the closing owner.
                await window.Dispatcher.InvokeAsync(() => window.ActivatePage(NormalizePage(page)),
                    System.Windows.Threading.DispatcherPriority.Normal, timeout.Token)
                    .Task.WaitAsync(timeout.Token).ConfigureAwait(false);
                await pipe.WriteAsync(new byte[] { 1 }, timeout.Token).ConfigureAwait(false);
            }
            catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
            {
                return;
            }
            catch (Exception exception) when (exception is IOException or OperationCanceledException or DecoderFallbackException)
            {
                Trace.TraceWarning("Control Center activation connection failed: {0}", exception.GetType().Name);
            }
            catch (Exception exception)
            {
                Trace.TraceError("Control Center activation listener stopped: {0}", exception.GetType().Name);
                return;
            }
        }
    }

    /// <summary>Cancels activation once, including UI callbacks still waiting in the queue.</summary>
    public void Dispose()
    {
        if (Interlocked.Exchange(ref _disposeStarted, 1) != 0) return;
        _lifetime.Cancel();
        _lifetime.Dispose();
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetNamedPipeServerProcessId(SafePipeHandle pipe, out uint serverProcessId);

    [DllImport("user32.dll")]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool AllowSetForegroundWindow(uint processId);
}
