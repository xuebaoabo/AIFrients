# Decode only immutable in-memory PNG snapshots supplied by the preflight tool.
# No image paths, output paths, resizing, resampling or image writes are accepted.
$ErrorActionPreference = 'Stop'
[Console]::InputEncoding = [System.Text.UTF8Encoding]::new($false)
[Console]::OutputEncoding = [System.Text.UTF8Encoding]::new($false)
Add-Type -AssemblyName PresentationCore
Add-Type -TypeDefinition @'
public sealed class XiaomianAlphaFacts
{
    public int width;
    public int height;
    public int decoded_frames = 1;
    public int[] alpha_range;
    public int fully_transparent_pixels;
    public int partially_transparent_pixels;
    public int[] visible_bounds_alpha_128;

    public static XiaomianAlphaFacts Measure(byte[] pixels, int width, int height)
    {
        var facts = new XiaomianAlphaFacts { width = width, height = height };
        int low = 255, high = 0, left = width, top = height, right = 0, bottom = 0;
        for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
        {
            int alpha = pixels[(y * width + x) * 4 + 3];
            if (alpha < low) low = alpha;
            if (alpha > high) high = alpha;
            if (alpha == 0) facts.fully_transparent_pixels++;
            else if (alpha < 255) facts.partially_transparent_pixels++;
            if (alpha >= 128)
            {
                if (x < left) left = x;
                if (y < top) top = y;
                if (x + 1 > right) right = x + 1;
                if (y + 1 > bottom) bottom = y + 1;
            }
        }
        facts.alpha_range = new[] { low, high };
        facts.visible_bounds_alpha_128 = right > left ? new[] { left, top, right, bottom } : null;
        return facts;
    }
}
'@
$requestText = [Console]::In.ReadToEnd()
if ($requestText.Length -gt 40000000) { throw 'Snapshot request exceeds the 20-image bound.' }
$request = $requestText | ConvertFrom-Json
if (@($request.images).Count -lt 1 -or @($request.images).Count -gt 20) { throw 'Expected 1 to 20 snapshots.' }
$measurements = @()
foreach ($item in $request.images) {
    $pngBytes = [Convert]::FromBase64String($item.png_base64)
    if ($pngBytes.Length -gt 2097152) { throw 'PNG snapshot exceeds the original-size bound.' }
    $memory = [System.IO.MemoryStream]::new($pngBytes, $false)
    try {
        $decoder = [System.Windows.Media.Imaging.PngBitmapDecoder]::new(
            $memory, [System.Windows.Media.Imaging.BitmapCreateOptions]::PreservePixelFormat,
            [System.Windows.Media.Imaging.BitmapCacheOption]::OnLoad)
        if ($decoder.Frames.Count -ne 1) { throw 'Expected one PNG frame.' }
        $frame = $decoder.Frames[0]
        $width = $frame.PixelWidth
        $height = $frame.PixelHeight
        if ($width -lt 1 -or $height -lt 1 -or $width * $height -gt 2000000) { throw 'PNG canvas exceeds the expected bound.' }
        $bitmap = [System.Windows.Media.Imaging.FormatConvertedBitmap]::new(
            $frame, [System.Windows.Media.PixelFormats]::Bgra32, $null, 0)
        $stride = $width * 4
        $pixels = [byte[]]::new($stride * $height)
        $bitmap.CopyPixels($pixels, $stride, 0)
        $facts = [XiaomianAlphaFacts]::Measure($pixels, $width, $height)
        $measurements += [ordered]@{
            id = $item.id; width = $width; height = $height; decoded_frames = $decoder.Frames.Count
            alpha_range = $facts.alpha_range; fully_transparent_pixels = $facts.fully_transparent_pixels
            partially_transparent_pixels = $facts.partially_transparent_pixels
            visible_bounds_alpha_128 = $facts.visible_bounds_alpha_128
        }
    }
    finally { $memory.Dispose() }
}
ConvertTo-Json -InputObject $measurements -Depth 6 -Compress
