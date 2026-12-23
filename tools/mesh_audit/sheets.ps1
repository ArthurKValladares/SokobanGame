# Windows-only review sheets. Render the complete inventory before running this script.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$repository = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$visuals = Join-Path $repository 'out/mesh-audit/visuals'
$output = Join-Path $visuals 'sheets'
[IO.Directory]::CreateDirectory($output) | Out-Null

$manifest = Get-Content (Join-Path $repository 'assets/manifest.json') -Raw | ConvertFrom-Json
$paths = @{}
foreach ($entry in $manifest.models) {
    $paths[$entry.name] = $entry.path
}

# Sort first, then keep the most expensive variant per named shape.
$rows = Import-Csv (Join-Path $visuals 'visible.csv') | Sort-Object { [int]$_.triangles } -Descending
$groups = [ordered]@{}
foreach ($row in $rows) {
    $id = $row.model
    $category = if ($id -cmatch '^Scenery') { 'scenery' }
                elseif ($id -cmatch 'Background') { 'islands' }
                elseif ($paths[$id] -match '/underwater_decorations/') { 'underwater' }
                elseif ($id -cmatch 'Fence|TileDecoration(Wattle|IronRailing|LogRail|Rope)') { 'fences' }
                elseif ($id -cmatch '^TileDecoration') { 'tiles' }
                elseif ($id -cmatch '^(CliffWall|GroundRock)') { 'terrain' }
                elseif ($id -cmatch 'Wall') { 'walls' }
                else { 'other' }

    $shape = $id -replace '[\d_]+$', ''
    if ($category -eq 'islands') { $shape = $id -replace '\d+', '' }
    if ($category -in 'other', 'scenery') { $shape = $id }
    if (!$groups.Contains($category)) { $groups[$category] = [ordered]@{} }
    if (!$groups[$category].Contains($shape)) { $groups[$category][$shape] = $row }

    if ($category -in 'tiles', 'walls', 'islands' -and $shape -notmatch 'Island.*_') {
        $family = $category + '-family'
        $key = $shape -creplace '(Corner|Strip|End|Interior|Edge)$', ''
        if (!$groups.Contains($family)) { $groups[$family] = [ordered]@{} }
        if (!$groups[$family].Contains($key)) { $groups[$family][$key] = $row }
    }
}

$modelTable = Join-Path $repository 'docs/mesh-audit/models.csv'
if (Test-Path -LiteralPath $modelTable) {
    $groups['simplify'] = [ordered]@{}
    $groups['placed-cost'] = [ordered]@{}
    $report = Import-Csv $modelTable
    foreach ($model in $report) {
        if ($model.visual -eq 'Simplify') {
            $groups['simplify'][$model.model] = $model | Select-Object model,triangles
        }
    }
    $ranked = $report | Where-Object { $_.geometry -eq 'Reduce' -and [int]$_.placements -gt 0 } |
        Sort-Object { [int]$_.weighted_triangles } -Descending | Select-Object -First 36
    foreach ($model in $ranked) {
        $groups['placed-cost'][$model.model] = $model | Select-Object model,triangles
    }
}
$pages = [ordered]@{}
foreach ($name in $groups.Keys) {
    $items = @($groups[$name].Values)
    $page = 1
    for ($i = 0; $i -lt $items.Count; $i += 36) {
        $last = [Math]::Min($i + 35, $items.Count - 1)
        $pages[$name + $page] = $items[$i..$last]
        $page++
    }
}
$pages | ConvertTo-Json -Depth 5 | Set-Content (Join-Path $visuals 'sheets.json') -Encoding UTF8

$ink = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(31, 55, 48))
$secondary = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(115, 91, 66))
$align = [Drawing.StringFormat]::new()
$align.Alignment = [Drawing.StringAlignment]::Center
$normal = [Drawing.Font]::new('Segoe UI Semibold', 11.5, [Drawing.GraphicsUnit]::Pixel)
$small = [Drawing.Font]::new('Segoe UI Semibold', 9.2, [Drawing.GraphicsUnit]::Pixel)
$w = 223
$h = 203
foreach ($name in $pages.Keys) {
    $models = $pages[$name]
    $width = 6 * $w + 10
    $height = [int][Math]::Ceiling($models.Count / 6.0) * $h + 10
    $bmp = [Drawing.Bitmap]::new($width, $height)
    $graphics = [Drawing.Graphics]::FromImage($bmp)
    try {
        $graphics.Clear([Drawing.Color]::FromArgb(245, 244, 238))
        $graphics.TextRenderingHint = [Drawing.Text.TextRenderingHint]::AntiAliasGridFit
        $graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        for ($i = 0; $i -lt $models.Count; $i++) {
            $model = $models[$i]
            $x = [int](($i % 6 + .5) * $w + 5)
            $y = [int]([Math]::Floor($i / 6.0) * $h + 5)
            $image = [Drawing.Image]::FromFile((Join-Path $visuals ($model.model + '.png')))
            try { $graphics.DrawImage($image, [int]($x - 80), $y, 160, 160) }
            finally { $image.Dispose() }

            $label = $model.model -replace '^(Scenery|TileDecoration)', ''
            $font = if ($graphics.MeasureString($label, $normal).Width -gt $w - 6) { $small } else { $normal }
            $count = '{0:N0} tris' -f [int]$model.triangles
            $graphics.DrawString($label, $font, $ink, [float]$x, [float]($y + 158), $align)
            $graphics.DrawString($count, $normal, $secondary, [float]$x, [float]($y + 174), $align)
        }
        $bmp.Save((Join-Path $output ($name + '.png')), [Drawing.Imaging.ImageFormat]::Png)
    }
    finally {
        $graphics.Dispose()
        $bmp.Dispose()
    }
}
$ink.Dispose()
$secondary.Dispose()
$align.Dispose()
$normal.Dispose()
$small.Dispose()
Write-Output "Wrote $($pages.Count) sheets to $output"
