$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$referenceDirectory = $PSScriptRoot
$normalizationRecords = @()
foreach ($referencePose in @('seated', 'standing')) {
    $referenceInput = Join-Path $referenceDirectory ($referencePose + '-blue-original.png')
    $referenceOutput = Join-Path $referenceDirectory ($referencePose + '-blue-1024x576.png')
    if (Test-Path -LiteralPath $referenceOutput) { throw "Refusing to overwrite $referenceOutput" }
    $referenceImage = [System.Drawing.Image]::FromFile($referenceInput)
    try {
        $cropWidth = [Math]::Min([double]$referenceImage.Width, [double]$referenceImage.Height * 16.0 / 9.0)
        $cropHeight = $cropWidth * 9.0 / 16.0
        $cropLeft = ($referenceImage.Width - $cropWidth) / 2.0
        $cropTop = ($referenceImage.Height - $cropHeight) / 2.0
        $normalizedImage = New-Object System.Drawing.Bitmap 1024, 576
        try {
            $normalizationGraphics = [System.Drawing.Graphics]::FromImage($normalizedImage)
            try {
                $normalizationGraphics.CompositingMode = [System.Drawing.Drawing2D.CompositingMode]::SourceCopy
                $normalizationGraphics.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
                $normalizationGraphics.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
                $normalizationGraphics.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
                $normalizationGraphics.DrawImage($referenceImage, [System.Drawing.RectangleF]::new(0, 0, 1024, 576), [System.Drawing.RectangleF]::new($cropLeft, $cropTop, $cropWidth, $cropHeight), [System.Drawing.GraphicsUnit]::Pixel)
                $normalizedImage.Save($referenceOutput, [System.Drawing.Imaging.ImageFormat]::Png)
            } finally { $normalizationGraphics.Dispose() }
        } finally { $normalizedImage.Dispose() }
        $normalizationRecords += [pscustomobject]@{
            pose = $referencePose
            input = $referenceInput
            output = $referenceOutput
            input_width = $referenceImage.Width
            input_height = $referenceImage.Height
            crop_xywh = @($cropLeft, $cropTop, $cropWidth, $cropHeight)
            output_width = 1024
            output_height = 576
            uniform_scale = 1024.0 / $cropWidth
            method = 'Centered minimal floating-point crop to exact 16:9, followed by uniform bicubic downscale; no anisotropic stretch.'
            original_sha256 = (Get-FileHash -LiteralPath $referenceInput -Algorithm SHA256).Hash.ToLowerInvariant()
            normalized_sha256 = (Get-FileHash -LiteralPath $referenceOutput -Algorithm SHA256).Hash.ToLowerInvariant()
        }
    } finally { $referenceImage.Dispose() }
}
$normalizationRecords | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $referenceDirectory 'normalization.json') -Encoding UTF8
$normalizationRecords | ConvertTo-Json -Depth 5
