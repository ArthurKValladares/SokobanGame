# Place unscaled evidence frames on comparison sheets. The same game camera
# and render options are used for both frames of each row.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$lab = (Resolve-Path "$PSScriptRoot/../../../out/biome-playtest").Path
$review = New-Item -Path "$lab/review" -ItemType Directory -Force
$raw = New-Item -Path "$lab/review/raw" -ItemType Directory -Force
Copy-Item -LiteralPath "$PSScriptRoot/review.html" -Destination "$lab/review/index.html"
$ink = [Drawing.ColorTranslator]::FromHtml('#193b39')
$accent = [Drawing.ColorTranslator]::FromHtml('#a64c2d')
$paper = [Drawing.ColorTranslator]::FromHtml('#f5f3ed')
$muted = [Drawing.ColorTranslator]::FromHtml('#4b6463')

function Write-Caption($value, $x, $y, $family, $size, $color, $align = 'Near') {
    $font = [Drawing.Font]::new($family, $size, [Drawing.FontStyle]::Regular, [Drawing.GraphicsUnit]::Pixel)
    $brush = [Drawing.SolidBrush]::new($color)
    $format = [Drawing.StringFormat]::new()
    $format.Alignment = $align
    $format.LineAlignment = 'Center'
    $g.DrawString($value, $font, $brush, [Drawing.PointF]::new($x, $y), $format)
    $font.Dispose()
    $brush.Dispose()
    $format.Dispose()
}

function New-ComparisonSheet($file, $heading, $rows) {
    $sheet = [Drawing.Bitmap]::new(2672, (151 + 799*$rows.Count), [Drawing.Imaging.PixelFormat]::Format24bppRgb)
    $g = [Drawing.Graphics]::FromImage($sheet)
    $g.Clear($paper)
    $g.TextRenderingHint = [Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    Write-Caption $heading 39 56 'Georgia' 54 $ink
    Write-Caption 'SOKOBAN    /    VULKAN    /    1280 x 720    /    4x MSAA' 2628 61 'Consolas' 24 $muted 'Far'
    $pen = [Drawing.Pen]::new($ink,2)
    $g.DrawLine($pen,44,108,2628,108)
    $pen.Dispose()
    $y = 108
    foreach ($row in $rows) {
        $versions = if ($row.close) { @('original-close','after-close') } else { @('before','after') }
        $labels = @('BEFORE','AFTER')
        foreach ($c in 0,1) {
            $x = 44+1304*$c
            $indexColor = if ($c) { $accent } else { $ink }
            Write-Caption $labels[$c] ($x-2) ($y+39) 'Segoe UI Semibold' 29 $indexColor
            Write-Caption $row.title ($x+1280) ($y+40) 'Segoe UI' 26 $muted 'Far'
            $name = "$($versions[$c])-puzzle$($row.id)"
            $path = "$lab/$name/scene-scale-100-msaa-4.png"
            Copy-Item -LiteralPath $path -Destination "$($raw.FullName)/$name.png"
            $frame = [Drawing.Image]::FromFile($path)
            if ($frame.Width -ne 1280 -or $frame.Height -ne 720) { throw 'Unexpected frame dimensions' }
            $g.DrawImageUnscaled($frame,$x,($y+79))
            $frame.Dispose()
        }
        $y += 799
    }
    $sheet.Save("$($review.FullName)/$file.png",[Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose()
    $sheet.Dispose()
}

New-ComparisonSheet 'desert' 'Sandstone   /   Desert Noon' @(
    @{id=4; title='Puzzle 4   /   Campaign view'}
    @{id=4; title='Straight join   /   Canyon hoodoo added for both close-ups'; close=$true}
)
New-ComparisonSheet 'snow' 'Packed snow   /   Snowy Overcast' @(
    @{id=12; title='Puzzle 12   /   Campaign view'}
    @{id=12; title='Close-up   /   Snow courses and drifts beside the gate'; close=$true}
)
New-ComparisonSheet 'basalt' 'Basalt   /   Ashfall' @(
    @{id=10; title='Puzzle 10   /   Campaign view'}
    @{id=10; title='Column join   /   Basalt steps added for both close-ups'; close=$true}
)
New-ComparisonSheet 'junctions' 'Sandstone junctions   /   Sea Mist' @(
    @{id=2; title='Puzzle 2   /   Campaign view'}
    @{id=2; title='Close-up   /   Inside corners above the player'; close=$true}
)
New-ComparisonSheet 'lighting' 'Walls in other lighting' @(
    @{id=7; title='Puzzle 7   /   Polar Night'}
    @{id=15; title='Puzzle 15   /   Alpine Morning'}
    @{id=40; title='Puzzle 40   /   Caldera Dusk'}
)

# A compact preview of the wall surfaces. Keep the original scale and
# use the same pixel bounds for the two members of each pair.
function New-WallPreview {
    $sheet = [Drawing.Bitmap]::new(1700,1894,[Drawing.Imaging.PixelFormat]::Format24bppRgb)
    $g = [Drawing.Graphics]::FromImage($sheet)
    $g.Clear($paper)
    $g.TextRenderingHint = [Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    Write-Caption 'Before' 26 46 'Georgia' 44 $ink
    Write-Caption 'After' 854 46 'Georgia' 44 $accent
    $rows = @(
        @{id=4; x=157; y=100; label='04    SANDSTONE'; note='Hoodoo added in both views'}
        @{id=12; x=138; y=20; label='12    PACKED SNOW'; note='Enclosure and drifts'}
        @{id=10; x=234; y=88; label='10    BASALT'; note='Steps added in both views'}
    )
    $y = 84
    foreach ($row in $rows) {
        Write-Caption $row.label 30 ($y+28) 'Consolas' 25 $ink
        Write-Caption $row.note 1668 ($y+28) 'Segoe UI' 23 $muted 'Far'
        foreach ($c in 0,1) {
            $version = @('original-close','after-close')[$c]
            $frame = [Drawing.Bitmap]::new("$($raw.FullName)/$version-puzzle$($row.id).png")
            $rect = [Drawing.Rectangle]::new($row.x,$row.y,808,524)
            $part = $frame.Clone($rect,$frame.PixelFormat)
            $g.DrawImageUnscaled($part,(32+$c*828),($y+56))
            $part.Dispose()
            $frame.Dispose()
        }
        $y += 598
    }
    $sheet.Save("$($review.FullName)/walls.png",[Drawing.Imaging.ImageFormat]::Png)
    $g.Dispose()
    $sheet.Dispose()
}
New-WallPreview
