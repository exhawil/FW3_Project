param([string]$PreviewPath)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

function New-IconImage([int]$Size) {
    $image = [Drawing.Bitmap]::new($Size, $Size, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [Drawing.Graphics]::FromImage($image)
    $g.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.ScaleTransform($Size / 256.0, $Size / 256.0)
    $g.Clear([Drawing.Color]::Transparent)
    $frame = [Drawing.Drawing2D.GraphicsPath]::new()
    $frame.AddArc(12, 12, 104, 104, 180, 90)
    $frame.AddArc(140, 12, 104, 104, 270, 90)
    $frame.AddArc(140, 140, 104, 104, 0, 90)
    $frame.AddArc(12, 140, 104, 104, 90, 90)
    $frame.CloseFigure()
    $background = [Drawing.SolidBrush]::new([Drawing.ColorTranslator]::FromHtml('#143744'))
    $g.FillPath($background, $frame)
    $background.Dispose()
    $frame.Dispose()

    $layers = @(
        @{ Color = '#369FA5'; Y = 147 },
        @{ Color = '#6BD6C3'; Y = 122 },
        @{ Color = '#C5F7DF'; Y = 97 }
    )
    foreach ($layer in $layers) {
        $y = [int]$layer.Y
        $points = [Drawing.Point[]]@(
            [Drawing.Point]::new(39, $y), [Drawing.Point]::new(105, $y - 33),
            [Drawing.Point]::new(171, $y), [Drawing.Point]::new(105, $y + 33)
        )
        $brush = [Drawing.SolidBrush]::new([Drawing.ColorTranslator]::FromHtml($layer.Color))
        $g.FillPolygon($brush, $points)
        $brush.Dispose()
    }

    $lens = [Drawing.SolidBrush]::new([Drawing.ColorTranslator]::FromHtml('#215260'))
    $g.FillEllipse($lens, 139, 91, 54, 54)
    $lens.Dispose()
    foreach ($stroke in @(@{ Color = '#143744'; Width = 29 }, @{ Color = '#C5F7DF'; Width = 15 })) {
        $pen = [Drawing.Pen]::new([Drawing.ColorTranslator]::FromHtml($stroke.Color), $stroke.Width)
        $pen.StartCap = $pen.EndCap = [Drawing.Drawing2D.LineCap]::Round
        $g.DrawLine($pen, 186, 137, 214, 165)
        $g.DrawEllipse($pen, 138, 90, 56, 56)
        $pen.Dispose()
    }
    $g.Dispose()
    return $image
}

$sizes = @(16, 20, 24, 32, 40, 48, 64, 128, 256)
$images = foreach ($size in $sizes) {
    $image = New-IconImage $size
    $png = [IO.MemoryStream]::new()
    try {
        $image.Save($png, [Drawing.Imaging.ImageFormat]::Png)
        if ($size -eq 256 -and $PreviewPath) {
            $image.Save($PreviewPath, [Drawing.Imaging.ImageFormat]::Png)
        }
        @{ Size = $size; Bytes = $png.ToArray() }
    } finally {
        $png.Dispose()
        $image.Dispose()
    }
}
$writer = [IO.BinaryWriter]::new([IO.File]::Create((Join-Path $PSScriptRoot 'FW3Search.ico')))
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$images.Count)
    $offset = 6 + 16 * $images.Count
    foreach ($frame in $images) {
        $writer.Write([byte]($frame.Size % 256))
        $writer.Write([byte]($frame.Size % 256))
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([uint32]$frame.Bytes.Length)
        $writer.Write([uint32]$offset)
        $offset += $frame.Bytes.Length
    }
    foreach ($frame in $images) { $writer.Write([byte[]]$frame.Bytes) }
} finally { $writer.Dispose() }
