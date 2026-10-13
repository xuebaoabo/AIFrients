#if AIFRIENDS_ISOLATED_CHARACTER_SETTINGS
using System.Buffers.Binary;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Text.Json;
using System.Windows;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Imaging;
namespace AIFriendsControlCenter;

// Captures the actual loaded, shown window inside its owning process. No detached
// fixture, desktop pixels, model calls, field injection or other window is involved.
internal static class IsolatedCharacterWindowCapture
{
    internal static async Task ListenAsync(MainWindow window, string key, string profile, CancellationToken token)
    {
        while (!token.IsCancellationRequested)
        {
            try
            {
                await using var pipe = new NamedPipeServerStream("AIFriendsNext.IsolatedCharacterSettings.Capture.v1." + key,
                    PipeDirection.InOut, 1, PipeTransmissionMode.Byte, PipeOptions.Asynchronous | PipeOptions.CurrentUserOnly);
                await pipe.WaitForConnectionAsync(token).ConfigureAwait(false);
                using var deadline = CancellationTokenSource.CreateLinkedTokenSource(token);
                deadline.CancelAfter(TimeSpan.FromSeconds(8));
                byte[] header = new byte[4]; await pipe.ReadExactlyAsync(header, deadline.Token).ConfigureAwait(false);
                uint length = BinaryPrimitives.ReadUInt32LittleEndian(header);
                if (length is 0 or > 256) continue;
                byte[] body = new byte[length]; await pipe.ReadExactlyAsync(body, deadline.Token).ConfigureAwait(false);
                string name = new UTF8Encoding(false, true).GetString(body);
                if (name.Length is 0 or > 64 || name.Any(c => !"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_".Contains(c))) continue;
                byte[] result = await window.Dispatcher.InvokeAsync(() =>
                {
                    if (!window.IsLoaded || !window.IsVisible || window.WindowState == WindowState.Minimized)
                        throw new InvalidOperationException("Actual settings window must be shown.");
                    string logs = Path.Combine(profile, "logs");
                    if ((File.GetAttributes(logs) & FileAttributes.ReparsePoint) != 0) throw new IOException("Redirected private logs refused.");
                    DpiScale dpi = VisualTreeHelper.GetDpi(window);
                    int width = checked((int)Math.Ceiling(window.ActualWidth * dpi.DpiScaleX));
                    int height = checked((int)Math.Ceiling(window.ActualHeight * dpi.DpiScaleY));
                    var image = new RenderTargetBitmap(width, height, dpi.PixelsPerInchX, dpi.PixelsPerInchY, PixelFormats.Pbgra32);
                    image.Render(window);
                    string path = Path.Combine(logs, name + ".png");
                    using var file = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None);
                    var encoder = new PngBitmapEncoder(); encoder.Frames.Add(BitmapFrame.Create(image)); encoder.Save(file); file.Flush(true);
                    return JsonSerializer.SerializeToUtf8Bytes(new { path, width, height, loaded = window.IsLoaded,
                        visible = window.IsVisible, windowProcessId = Environment.ProcessId,
                        windowHandle = new WindowInteropHelper(window).Handle.ToInt64(), capture = "actual-shown-live-wpf-window-visual" });
                }, System.Windows.Threading.DispatcherPriority.Render, deadline.Token).Task.WaitAsync(deadline.Token).ConfigureAwait(false);
                BinaryPrimitives.WriteUInt32LittleEndian(header, checked((uint)result.Length));
                await pipe.WriteAsync(header, deadline.Token).ConfigureAwait(false);
                await pipe.WriteAsync(result, deadline.Token).ConfigureAwait(false);
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { return; }
            catch (Exception exception) when (exception is IOException or OperationCanceledException or InvalidOperationException or DecoderFallbackException)
            { System.Diagnostics.Trace.TraceWarning("Private window capture not completed: {0}", exception.GetType().Name); }
        }
    }
}
#endif
