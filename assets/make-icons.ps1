# Regenerates app.ico (locked, blue) and off.ico (unlocked, grey).
Add-Type -AssemblyName System.Drawing

function Rounded($x, $y, $w, $h, $r) {
    $p = New-Object Drawing.Drawing2D.GraphicsPath
    $d = 2 * $r
    $p.AddArc($x, $y, $d, $d, 180, 90); $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
    $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90); $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
    $p.CloseFigure(); $p
}
function Color($hex) { [Drawing.ColorTranslator]::FromHtml($hex) }
function Gradient($top, $bottom, $y, $h) {
    New-Object Drawing.Drawing2D.LinearGradientBrush((New-Object Drawing.PointF(0, ($y - 1))), (New-Object Drawing.PointF(0, ($y + $h + 1))), (Color $top), (Color $bottom))
}

# Drawn on a 256 x 256 grid, then scaled.
function Lock($size, [bool]$open) {
    $bmp = New-Object Drawing.Bitmap($size, $size)
    $g = [Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'; $g.PixelOffsetMode = 'HighQuality'
    $g.ScaleTransform($size / 256.0, $size / 256.0)

    $shackle = if ($open) { '#A7ADB5' } else { '#8FD3FF' }
    $pen = New-Object Drawing.Pen((Color $shackle), 28)
    $pen.StartCap = 'Round'; $pen.EndCap = 'Round'
    $path = New-Object Drawing.Drawing2D.GraphicsPath
    $lift = if ($open) { 14 } else { 0 }
    $path.AddLine(72, (136 - $lift), 72, (80 - $lift))
    $path.AddArc(72, (24 - $lift), 112, 112, 180, 180)
    $path.AddLine(184, (80 - $lift), 184, $(if ($open) { 80 } else { 136 }))
    $g.DrawPath($pen, $path)

    $body = if ($open) { Gradient '#B4BAC2' '#6E747D' 112 132 } else { Gradient '#3FB4FF' '#005FB8' 112 132 }
    $g.FillPath($body, (Rounded 36 112 184 132 32))

    $white = New-Object Drawing.SolidBrush((Color '#FFFFFF'))
    $g.FillEllipse($white, 106, 146, 44, 44)
    $g.FillPath($white, (Rounded 118 176 20 38 9))
    $g.Dispose(); $bmp
}

function Save-Ico($file, [bool]$open) {
    $sizes = 16, 20, 24, 32, 40, 48, 64, 256
    $images = foreach ($s in $sizes) {
        $bmp = Lock $s $open
        $ms = New-Object IO.MemoryStream
        if ($s -eq 256) { $bmp.Save($ms, [Drawing.Imaging.ImageFormat]::Png) }
        else {
            # BITMAPINFOHEADER (double height), bottom-up BGRA, then an empty AND mask
            $bw = New-Object IO.BinaryWriter($ms)
            $bw.Write([uint32]40); $bw.Write([int]$s); $bw.Write([int](2 * $s)); $bw.Write([uint16]1); $bw.Write([uint16]32)
            foreach ($z in 1..6) { $bw.Write([uint32]0) }
            for ($y = $s - 1; $y -ge 0; $y--) { for ($x = 0; $x -lt $s; $x++) { $bw.Write([int]$bmp.GetPixel($x, $y).ToArgb()) } }
            $bw.Write((New-Object byte[] ([int]([Math]::Floor(($s + 31) / 32) * 4 * $s))))
            $bw.Flush()
        }
        $bmp.Dispose()
        , $ms.ToArray()
    }
    $out = New-Object IO.MemoryStream
    $w = New-Object IO.BinaryWriter($out)
    $w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
    $offset = 6 + 16 * $sizes.Count
    for ($i = 0; $i -lt $sizes.Count; $i++) {
        $b = [byte]($sizes[$i] % 256)
        $w.Write($b); $w.Write($b); $w.Write([byte]0); $w.Write([byte]0)
        $w.Write([uint16]1); $w.Write([uint16]32)
        $w.Write([uint32]$images[$i].Length); $w.Write([uint32]$offset)
        $offset += $images[$i].Length
    }
    foreach ($img in $images) { $w.Write([byte[]]$img) }
    [IO.File]::WriteAllBytes($file, $out.ToArray())
}

Save-Ico (Join-Path $PSScriptRoot 'app.ico') $false
Save-Ico (Join-Path $PSScriptRoot 'off.ico') $true
(Lock 256 $false).Save((Join-Path $PSScriptRoot 'logo.png'))
