# Bake the approved Kronex finish from the project's original surface atlas.
param(
    [Parameter(Mandatory)][string]$Source,
    [Parameter(Mandatory)][string]$Destination
)
$ErrorActionPreference = 'Stop'
foreach ($path in @($Source, $Destination, $env:TEMP, $env:TMP)) {
    if (!$path -or ![IO.Path]::IsPathRooted($path) -or
        [IO.Path]::GetPathRoot([IO.Path]::GetFullPath($path)) -ine 'F:\') {
        throw "Kronex surface bake requires F: paths: $path"
    }
}
$code = @'
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;

public static class KronexSurfaceBake
{
    private static double Hash(int x, int y)
    {
        unchecked {
            uint n = (uint)x * 1836648839u ^ (uint)y * 1484987923u ^ 1224511u;
            n = (n ^ (n >> 16)) * 2246822519u;
            return (n ^ (n >> 13)) / (double)uint.MaxValue;
        }
    }

    private static double Noise(double x, double y, int cells)
    {
        x *= cells;
        y *= cells;
        int ix = (int)x;
        int iy = (int)y;
        double u = x - ix;
        double v = y - iy;
        u = u * u * (3 - 2 * u);
        v = v * v * (3 - 2 * v);
        double a = Hash(ix, iy) * (1 - u) + Hash((ix + 1) % cells, iy) * u;
        double b = Hash(ix, (iy + 1) % cells) * (1 - u) + Hash((ix + 1) % cells, (iy + 1) % cells) * u;
        return a * (1 - v) + b * v;
    }

    public static void Bake(string source, string destination)
    {
        const int size = 2048;
        using (var original = new Bitmap(source))
        using (var surface = new Bitmap(size, size, PixelFormat.Format32bppArgb))
        using (var scratches = new Bitmap(size, size, PixelFormat.Format32bppArgb)) {
            using (var g = Graphics.FromImage(surface)) {
                g.InterpolationMode = InterpolationMode.Bilinear;
                using (var attributes = new ImageAttributes()) {
                    attributes.SetWrapMode(WrapMode.Tile);
                    g.DrawImage(original, new Rectangle(0, 0, size, size), 0, 0,
                        original.Width, original.Height, GraphicsUnit.Pixel, attributes);
                }
            }
            using (var g = Graphics.FromImage(scratches)) {
                g.Clear(Color.Black);
                g.SmoothingMode = SmoothingMode.AntiAlias;
                var random = new Random(52820);
                for (int i = 0; i < 8300; i++) {
                    float x = (float)(random.NextDouble() * size);
                    float y = (float)(random.NextDouble() * size);
                    if (Noise(x / size, y / size, 31) < .42) continue;
                    float length = (float)(2 + 22 * Math.Pow(random.NextDouble(), 2.8));
                    float angle = (float)(random.NextDouble() * Math.PI * 2);
                    int intensity = random.Next(42, 190);
                    using (var pen = new Pen(Color.FromArgb(intensity, intensity, intensity), random.Next(4) == 0 ? 1.5f : .85f))
                        g.DrawLine(pen, x, y, x + length * (float)Math.Cos(angle), y + length * (float)Math.Sin(angle));
                }
            }
            var rect = new Rectangle(0, 0, size, size);
            var dst = surface.LockBits(rect, ImageLockMode.ReadWrite, PixelFormat.Format32bppArgb);
            var detail = scratches.LockBits(rect, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
            byte[] row = new byte[dst.Stride];
            byte[] wear = new byte[detail.Stride];
            for (int y = 0; y < size; y++) {
                double v = (y + .5) / size;
                var rowPointer = IntPtr.Add(dst.Scan0, y * dst.Stride);
                Marshal.Copy(rowPointer, row, 0, row.Length);
                Marshal.Copy(IntPtr.Add(detail.Scan0, y * detail.Stride), wear, 0, wear.Length);
                for (int x = 0; x < size; x++) {
                    double u = (x + .5) / size;
                    int offset = x * 4;
                    double luster = .12 + .0147 * row[offset + 1];
                    double grain = (Noise(u, v, 23) - .5) * .18 + (Noise(u, v, 91) - .5) * .16
                        + (Noise(u, v, 283) - .5) * .10 + (Noise(u, v, 768) - .5) * .07;
                    double polish = luster + grain + wear[offset] * (.55 + .34 * luster) / 255;
                    row[offset + 1] = (byte)Math.Round(Math.Max(0, Math.Min(1, polish)) * 255);
                }
                Marshal.Copy(row, 0, rowPointer, row.Length);
            }
            scratches.UnlockBits(detail);
            surface.UnlockBits(dst);
            surface.Save(destination, ImageFormat.Png);
        }
    }
}
'@
Add-Type -TypeDefinition $code -ReferencedAssemblies System.Drawing
[KronexSurfaceBake]::Bake($Source, $Destination)
