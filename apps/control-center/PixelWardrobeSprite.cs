using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace AIFriendsControlCenter;

/// <summary>Draws an installed pixel sprite with the same crop, canvas and placement as the native pet.</summary>
public sealed class PixelWardrobeSprite : FrameworkElement
{
    private BitmapSource? _bitmap;
    private Rect _destination;
    private Size _canvas;

    /// <summary>Creates a clipped nearest-neighbor preview surface.</summary>
    public PixelWardrobeSprite()
    {
        ClipToBounds = true;
        RenderOptions.SetBitmapScalingMode(this, BitmapScalingMode.NearestNeighbor);
    }

    internal void ShowFrame(BitmapSource bitmap, PixelWardrobePack pack, PixelWardrobeFrame? frame)
    {
        _canvas = new Size(pack.Canvas[0], pack.Canvas[1]);
        _bitmap = bitmap;
        _destination = new Rect(0, 0, _canvas.Width, _canvas.Height);
        if (frame is not null)
        {
            int[] source = frame.SourceRect;
            var crop = new CroppedBitmap(bitmap, new Int32Rect(source[0], source[1], source[2], source[3]));
            crop.Freeze();
            _bitmap = crop;
            double[] destination = frame.DestinationRect;
            _destination = new Rect(destination[0], destination[1], destination[2], destination[3]);
        }
        InvalidateVisual();
    }

    internal void ClearFrame()
    {
        _bitmap = null;
        InvalidateVisual();
    }

    protected override void OnRender(DrawingContext drawingContext)
    {
        base.OnRender(drawingContext);
        if (_bitmap is null || _canvas.Width <= 0 || ActualWidth <= 0 || ActualHeight <= 0) return;
        const double padding = 12;
        double scale = Math.Max(0, Math.Min((ActualWidth - padding * 2) / _canvas.Width,
            (ActualHeight - padding * 2) / _canvas.Height));
        double left = (ActualWidth - _canvas.Width * scale) / 2;
        double top = (ActualHeight - _canvas.Height * scale) / 2;
        // Destination rectangles may include transparent padding outside the logical canvas.
        drawingContext.PushClip(new RectangleGeometry(new Rect(left, top, _canvas.Width * scale, _canvas.Height * scale)));
        drawingContext.DrawImage(_bitmap, new Rect(left + _destination.X * scale, top + _destination.Y * scale,
            _destination.Width * scale, _destination.Height * scale));
        drawingContext.Pop();
    }
}
