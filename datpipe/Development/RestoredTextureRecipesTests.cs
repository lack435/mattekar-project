using System.Drawing.Imaging;
using System.Security.Cryptography;

namespace DatPipe;

internal static class RestoredTextureRecipesTests
{
    internal static int Run(string outDir)
    {
        Directory.CreateDirectory(outDir);
        // BGRA8 results from the Python/Pillow reference on these synthetic inputs.
        // No DAT pixels are fixtures. These exercise EPX and both Lanczos arithmetic paths.
        var referenceHashes = new Dictionary<string, string>
        {
            ["icon-square"] = "1364AEDB02CEB98A25D0BD3DB9DAB822558D4321994843BA0CA91DAEAD815EBE",
            ["icon-rect"] = "A6C2ED274145E6E9EA2A05FB27A39372D5EFA875E7B756DCA1525C5132EC3F13",
            ["particle"] = "98F4B31EEB8B54EF386A4551E3388B9B8F44983531DC56C318E3597CFAEF3981",
            ["particle-black"] = "5CC55EF7B9FC57A83CAEAF377F5B1A56B938DB5058A38B416BA3C9A306F7412D",
        };
        foreach (var (name, width, height, particle) in new[]
            { ("icon-square", 32, 32, false), ("icon-rect", 17, 9, false),
              ("particle", 17, 13, true), ("particle-black", 8, 8, true) })
        {
            var source = new byte[width * height * 4];
            for (var y = 0; y < height; ++y)
            {
                for (var x = 0; x < width; ++x)
                {
                    var p = (y * width + x) * 4;
                    source[p] = name == "particle-black" ? (byte)0 : (byte)(x * 29 + y * 11);
                    source[p + 1] = name == "particle-black" ? (byte)0 : (byte)(x * 7 + y * 31);
                    source[p + 2] = name == "particle-black" ? (byte)0 : (byte)(x * 17 + y * 3);
                    source[p + 3] = (byte)(x % 3 == 0 ? 0 : y % 3 == 0 ? 128 : 255);
                }
            }
            var restored = particle
                ? (Pixels: RestoredTextureRecipes.RestoreParticle(source, width, height), Width: 256, Height: 256)
                : RestoredTextureRecipes.RestoreIcon(source, width, height);
            if (Math.Max(restored.Width, restored.Height) != 256) { throw new InvalidDataException("Restored extent"); }
            if (Convert.ToHexString(SHA256.HashData(restored.Pixels)) != referenceHashes[name])
            {
                throw new InvalidDataException($"Restored {name} differs from the Pillow reference");
            }
            if (particle)
            {
                for (var c = 0; c < 3; ++c)
                {
                    double Mean(byte[] pixels) => Enumerable.Range(0, pixels.Length / 4)
                        .Average(i => RestoredTextureRecipes.Linear(pixels[i * 4 + c]));
                    if (Math.Abs(Mean(source) - Mean(restored.Pixels)) > 0.001)
                    {
                        throw new InvalidDataException("Restored particle changed mean linear energy");
                    }
                }
            }
            using var before = RuntimeContentArchive.RestoredBitmap(source, width, height);
            using var after = RuntimeContentArchive.RestoredBitmap(restored.Pixels, restored.Width, restored.Height);
            before.Save(Path.Combine(outDir, $"restored-{name}-source.png"), ImageFormat.Png);
            after.Save(Path.Combine(outDir, $"restored-{name}-result.png"), ImageFormat.Png);
        }
        // An isolated diagonal's concave corner takes its equal neighbours, while
        // alpha participates in equality (colour alone must not fill a transparent edge).
        var corner = new byte[3 * 3 * 4];
        foreach (var p in new[] { 1, 3 }) { corner[p * 4] = 200; corner[p * 4 + 3] = 255; }
        var doubled = RestoredTextureRecipes.RestoreIcon(corner, 3, 3, 6).Pixels;
        if (doubled[(2 * 6 + 2) * 4] != 200 || doubled[(3 * 6 + 3) * 4 + 3] != 0)
        {
            throw new InvalidDataException("EPX corner decision changed");
        }
        RunStars();
        Console.WriteLine("Restored texture recipe self-test: PASS (EPX, aspect, transparency, particle energy/black, " +
            "star centroid/energy/wrap/growth/dim/companion/determinism)");
        return 0;
    }

    private const int StarScale = 8;

    // restored-sky-stars-pinpoint-v1 on synthetic tiles. Positions and energies are read back
    // from the encoded output by the same star detector, so the invariants hold end to end.
    private static void RunStars()
    {
        static byte[] Tile(int size, params (int X, int Y, byte B, byte G, byte R)[] texels)
        {
            var tile = new byte[size * size * 4];
            for (var i = 0; i < size * size; ++i) { tile[i * 4 + 3] = 255; }
            foreach (var (x, y, b, g, r) in texels)
            {
                var p = (y * size + x) * 4;
                (tile[p], tile[p + 1], tile[p + 2]) = (b, g, r);
            }
            return tile;
        }
        static void Require(bool condition, string what)
        {
            if (!condition) { throw new InvalidDataException($"Restored stars: {what}"); }
        }
        // Each star of `source` survives as one star at the same place with the same energy.
        // Output stars are matched to source stars by nearest centroid.
        static RestoredTextureRecipes.StarRender CheckStars(string name, byte[] source, int size, int expected = 1)
        {
            var render = RestoredTextureRecipes.RenderStars(source, size, size, StarScale);
            var before = RestoredTextureRecipes.FindStars(source, size, size);
            var after = RestoredTextureRecipes.FindStars(render.Pixels, render.Width, render.Height);
            Require(before.Count == expected && render.StarCount == expected && after.Count == expected,
                $"{name} star count {before.Count}/{render.StarCount}/{after.Count}, expected {expected}");
            foreach (var star in before)
            {
                // Map output centroids (target texel indices) back to source texel indices.
                var (match, x, y) = after
                    .Select(a => (a, X: (a.X + 0.5) / StarScale - 0.5, Y: (a.Y + 0.5) / StarScale - 0.5))
                    .MinBy(a => TorusDistance(a.X, star.X, size) + TorusDistance(a.Y, star.Y, size));
                Require(TorusDistance(x, star.X, size) < 0.01 && TorusDistance(y, star.Y, size) < 0.01,
                    $"{name} centroid moved ({star.X:F3},{star.Y:F3}) -> ({x:F3},{y:F3})");
                for (var c = 0; c < 3; ++c)
                {
                    var energy = match.Flux[c] / (StarScale * StarScale);
                    Require(Math.Abs(energy - star.Flux[c]) <= 0.01 * star.Flux[c] + 1e-5,
                        $"{name} channel {c} energy {star.Flux[c]:G6} -> {energy:G6}");
                }
            }
            Require(render.PeakLinear <= RestoredTextureRecipes.StarPeakMax + 1e-6, $"{name} clipped");
            return render;
        }

        // (a) A single-texel coloured star keeps its position and per-channel energy.
        CheckStars("single", Tile(16, (5, 7, 40, 120, 200)), 16);

        // (b) A star straddling the tile corner is one star centred on the corner, and the
        // recipe commutes with rolling the tile: no seam at the tile border.
        var corner = Tile(16, (0, 0, 90, 90, 90), (15, 0, 90, 90, 90), (0, 15, 90, 90, 90), (15, 15, 90, 90, 90));
        var cornerStars = RestoredTextureRecipes.FindStars(corner, 16, 16);
        Require(cornerStars.Count == 1 && Math.Abs(cornerStars[0].X - 15.5) < 1e-9 &&
            Math.Abs(cornerStars[0].Y - 15.5) < 1e-9, "corner star centroid does not wrap");
        var cornerRender = CheckStars("corner", corner, 16);
        var rolled = RestoredTextureRecipes.RestoreStars(Roll(corner, 16, 8), 16, 16, StarScale);
        Require(rolled.AsSpan().SequenceEqual(Roll(cornerRender.Pixels, 16 * StarScale, 8 * StarScale)),
            "corner star is not torus-seamless");

        // (c) A bright 3x3 white star (F = 9 per channel) grows instead of clipping.
        var bright = new List<(int, int, byte, byte, byte)>();
        for (var y = 6; y <= 8; ++y) { for (var x = 6; x <= 8; ++x) { bright.Add((x, y, 255, 255, 255)); } }
        var brightRender = CheckStars("bright", Tile(16, bright.ToArray()), 16);
        var expectedSigma = Math.Sqrt(9.0 * StarScale * StarScale / (2.0 * Math.PI * RestoredTextureRecipes.StarPeakMax));
        Require(RadialSigma(brightRender) > 0.9 * expectedSigma, "bright star sigma did not grow");

        // (d) The dimmest retail star value (~11/255) survives 8-bit encoding.
        var dim = RestoredTextureRecipes.RestoreStars(Tile(16, (3, 12, 11, 11, 11)), 16, 16, StarScale);
        Require(RestoredTextureRecipes.FindStars(dim, 16 * StarScale, 16 * StarScale).Count == 1, "dim star vanished");

        // (f) A bright star and a faint companion joined by dim bridge texels are two stars
        // (steepest ascent splits at the valley); each keeps its own energy and position.
        var pair = Tile(32, (10, 10, 255, 255, 255), (11, 11, 30, 30, 30), (12, 12, 25, 25, 25),
            (13, 13, 30, 30, 30), (14, 14, 80, 80, 80));
        var pairStars = RestoredTextureRecipes.FindStars(pair, 32, 32);
        Require(pairStars.Count == 2, "bridged companion merged into the bright star");
        var pairFlux = pairStars.Sum(s => s.Flux[1]);
        Require(Math.Abs(pairFlux - Enumerable.Range(0, 32 * 32).Sum(i => RestoredTextureRecipes.Linear(pair[i * 4 + 1])))
            < 1e-12, "bridged pair lost flux between its stars");
        foreach (var (peakX, peakY) in new[] { (10, 10), (14, 14) })
        {
            Require(pairStars.Any(s => Math.Abs(s.X - peakX) < 0.5 && Math.Abs(s.Y - peakY) < 0.5),
                $"no star centred near its peak ({peakX},{peakY})");
        }
        CheckStars("bridged pair", pair, 32, expected: 2);

        // (e) Deterministic, and a field of separated stars keeps its star count.
        var field = Tile(32, (1, 2, 11, 11, 11), (12, 4, 60, 70, 80), (25, 9, 255, 255, 255), (26, 9, 200, 200, 200),
            (6, 20, 30, 30, 30), (18, 27, 128, 200, 255), (31, 31, 150, 150, 150));
        var first = RestoredTextureRecipes.RenderStars(field, 32, 32, StarScale);
        var second = RestoredTextureRecipes.RestoreStars(field, 32, 32, StarScale);
        Require(first.Pixels.AsSpan().SequenceEqual(second), "output is not deterministic");
        Require(first.StarCount == 6 &&
            RestoredTextureRecipes.FindStars(first.Pixels, first.Width, first.Height).Count == 6, "star field count");
    }

    private static double TorusDistance(double a, double b, int extent)
    {
        var distance = Math.Abs(a - b) % extent;
        return Math.Min(distance, extent - distance);
    }

    private static byte[] Roll(byte[] bgra, int size, int shift)
    {
        var result = new byte[bgra.Length];
        for (var y = 0; y < size; ++y)
        {
            for (var x = 0; x < size; ++x)
            {
                Array.Copy(bgra, (y * size + x) * 4, result, (((y + shift) % size) * size + (x + shift) % size) * 4, 4);
            }
        }
        return result;
    }

    // sqrt(E[r^2] / 2) of the output's green-channel linear light about its centroid.
    private static double RadialSigma(RestoredTextureRecipes.StarRender render)
    {
        double sum = 0.0, sumX = 0.0, sumY = 0.0, sumSquares = 0.0;
        for (var pass = 0; pass < 2; ++pass)
        {
            var centreX = pass == 0 ? 0.0 : sumX / sum;
            var centreY = pass == 0 ? 0.0 : sumY / sum;
            for (var y = 0; y < render.Height; ++y)
            {
                for (var x = 0; x < render.Width; ++x)
                {
                    var value = RestoredTextureRecipes.Linear(render.Pixels[(y * render.Width + x) * 4 + 1]);
                    if (pass == 0) { sum += value; sumX += value * x; sumY += value * y; }
                    else { sumSquares += value * ((x - centreX) * (x - centreX) + (y - centreY) * (y - centreY)); }
                }
            }
        }
        return Math.Sqrt(sumSquares / sum / 2.0);
    }
}
