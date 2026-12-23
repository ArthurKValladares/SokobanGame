# Compile the two painted squares to a BC7 block-aligned atlas. Both sides
# of every rotated piece use identical edge texels, including the mip apron.
param([Parameter(Mandatory=$true)][string]$Destination)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

public static class SandstoneAtlas {
    public static void Pack(string source, string destination) {
        const int chart = 1024, gutter = 68;
        using (var src = new Bitmap(source))
        using (var atlas = new Bitmap(2 * chart, chart, PixelFormat.Format24bppRgb)) {
            int n = src.Height;
            if (n != 887 || src.Width != n * 2) throw new ArgumentException("Unexpected source chart");
            var data = atlas.LockBits(new Rectangle(0,0,atlas.Width,chart),
                ImageLockMode.WriteOnly, PixelFormat.Format24bppRgb);
            var pixels = new byte[data.Stride * chart];
            for (int j = 0; j < chart; ++j) {
                int y = Math.Max(0, Math.Min(n-1, j-gutter));
                // One continuous stratum profile on both ends. A cap edge
                // can meet any other edge in either direction.
                Color side = src.GetPixel(55, y);
                Color top = src.GetPixel(n+n/2, n/2);
                for (int i = 0; i < chart*2; ++i) {
                    int x = Math.Max(0, Math.Min(n-1, i%chart-gutter));
                    bool cap = i >= chart;
                    int d = Math.Min(x, n-1-x);
                    if (cap) d = Math.Min(d, Math.Min(y, n-1-y));
                    // Include a full four-texel BC7 block even at mip 5.
                    double t = Math.Min(1, Math.Max(0, (d-64)/72.0));
                    t = t*t*(3-2*t);
                    var edge = cap ? top : side;
                    var paint = src.GetPixel(x + (cap ? n : 0), y);
                    int k = j*data.Stride + i*3;
                    pixels[k]   = (byte)Math.Round(edge.B + t*(paint.B-edge.B));
                    pixels[k+1] = (byte)Math.Round(edge.G + t*(paint.G-edge.G));
                    pixels[k+2] = (byte)Math.Round(edge.R + t*(paint.R-edge.R));
                }
            }
            Marshal.Copy(pixels, 0, data.Scan0, pixels.Length);
            atlas.UnlockBits(data);
            atlas.Save(destination, ImageFormat.Png);
        }
    }
}
'@
[SandstoneAtlas]::Pack((Join-Path $PSScriptRoot 'sandstone_albedo.png'), $Destination)
