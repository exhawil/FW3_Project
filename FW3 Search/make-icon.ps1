param([string]$PreviewPath)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

function Add-RoundedFace($Graphics, [int]$Inset, [int]$Diameter, [string]$Color) {
    $far = 256 - $Inset - $Diameter
    $path = [Drawing.Drawing2D.GraphicsPath]::new()
    $brush = [Drawing.SolidBrush]::new([Drawing.ColorTranslator]::FromHtml($Color))
    try {
        $path.AddArc($Inset, $Inset, $Diameter, $Diameter, 180, 90)
        $path.AddArc($far, $Inset, $Diameter, $Diameter, 270, 90)
        $path.AddArc($far, $far, $Diameter, $Diameter, 0, 90)
        $path.AddArc($Inset, $far, $Diameter, $Diameter, 90, 90)
        $path.CloseFigure()
        $Graphics.FillPath($brush, $path)
    } finally { $brush.Dispose(); $path.Dispose() }
}

function New-IconImage([int]$Size) {
    $image = [Drawing.Bitmap]::new($Size, $Size, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [Drawing.Graphics]::FromImage($image)
    $g.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.PixelOffsetMode = [Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.ScaleTransform($Size / 256.0, $Size / 256.0)
    $g.Clear([Drawing.Color]::Transparent)
    Add-RoundedFace $g 3 96 '#143744'
    Add-RoundedFace $g 13 76 '#117D8E'
    $pen = [Drawing.Pen]::new([Drawing.ColorTranslator]::FromHtml('#C5F7DF'), 22)
    try {
        $pen.StartCap = $pen.EndCap = [Drawing.Drawing2D.LineCap]::Round
        $g.DrawLine($pen, 146, 148, 196, 199)
        $g.DrawEllipse($pen, 62, 59, 89, 88)
    } finally { $pen.Dispose() }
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
