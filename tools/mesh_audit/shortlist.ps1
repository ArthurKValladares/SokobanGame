# A compact plate of actual mesh renders and measured counts for the audit brief.
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
$base = Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) "out/mesh-audit"
$index = @{}
foreach ($r in Import-Csv (Join-Path $base "visuals/visible.csv")) { $index[$r.model] = [int]$r.triangles }
$sections = @(
    @{title="01    Your references"; subtitle="Simplify the silhouette and cut detail inside each form"
      models=@("SceneryHighlandHeather","SceneryHighlandBothy","SceneryBogWeepingWillow","SceneryJungleBambooClump")
      labels=@("Highland heather","Highland bothy","Weeping willow","Bamboo clump")},
    @{title="02    Similar visual clutter"; subtitle="Group many small shapes into a few clear masses"
      models=@("SceneryMeadowCottage","ScenerySnowYoungFirs","TileDecorationFernsEnd01","SceneryDesertBarrelCactus")
      labels=@("Meadow cottage","Young firs","Ferns · end 01","Barrel cactus")},
    @{title="03    Clear shape, costly mesh"; subtitle="Keep the design and reduce tessellation"
      models=@("SceneryJungleStepPyramid","TileDecorationSnowCapEdge01","TileDecorationWattleSection01","EndPlate")
      labels=@("Step pyramid","Snow cap · edge 01","Wattle · section 01","End plate")}
)
$bmp = [Drawing.Bitmap]::new(1160,1020)
$g = [Drawing.Graphics]::FromImage($bmp)
$green = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(26,61,51))
$ochre = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(139,66,35))
$pale = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(249,248,243))
$headline = [Drawing.Font]::new("Segoe UI Semibold",26,[Drawing.GraphicsUnit]::Pixel)
$label = [Drawing.Font]::new("Segoe UI Semibold",22,[Drawing.GraphicsUnit]::Pixel)
$count = [Drawing.Font]::new("Segoe UI",19,[Drawing.GraphicsUnit]::Pixel)
$center = [Drawing.StringFormat]::new()
$center.Alignment = [Drawing.StringAlignment]::Center
$right = [Drawing.StringFormat]::new()
$right.Alignment = [Drawing.StringAlignment]::Far
try {
    $g.Clear([Drawing.Color]::FromArgb(231,232,224))
    $g.TextRenderingHint = [Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $g.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    for ($i=0; $i -lt 3; $i++) {
        $row = $sections[$i]
        $y = 340*$i
        $g.FillRectangle($green,0,$y,1160,58)
        $g.DrawString($row.title,$headline,$pale,23,($y+10))
        $g.DrawString($row.subtitle,$count,$pale,1136,($y+16),$right)
        for ($j=0; $j -lt 4; $j++){
            $name = $row.models[$j]
            $x = 145+290*$j
            $g.FillRectangle($pale,($x-144),($y+58),288,282)
            $image = [Drawing.Image]::FromFile((Join-Path $base "visuals/$name.png"))
            try {$g.DrawImage($image,($x-106),($y+62),212,212)}
            finally {$image.Dispose()}
            $g.DrawString($row.labels[$j],$label,$green,$x,($y+269),$center)
            $g.DrawString(("{0:N0} triangles" -f $index[$name]),$count,$ochre,$x,($y+298),$center)
        }
    }
    $doc = Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) "docs/mesh-audit"
    $bmp.Save((Join-Path $doc "shortlist.png"),[Drawing.Imaging.ImageFormat]::Png)
}
finally {
    foreach ($obj in @($g,$bmp,$green,$ochre,$pale,$headline,$label,$count,$center,$right)) {$obj.Dispose()}
}
