using System.Drawing.Imaging;

namespace DatPipe;

// Developer-only visual comparison output. Never part of the Local artifact list or Base.
internal static class RestoredTexturePreview
{
    internal static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        foreach (var (id, particle) in new (uint, bool)[]
            { (0x06003AB4, true), (0x06004438, true), (0x06004D92, true),
              (0x06001034, false), (0x06001CF9, false), (0x060029C7, false),
              (0x06000133, false), (0x0600015D, false) })
        {
            using var source = RuntimeContentArchive.ReadTextureBitmap(id).Bitmap;
            var pixels = RuntimeContentArchive.ReadRestoredPixels(source);
            var restored = particle
                ? (Pixels: RestoredTextureRecipes.RestoreParticle(pixels, source.Width, source.Height), Width: 256, Height: 256)
                : RestoredTextureRecipes.RestoreIcon(pixels, source.Width, source.Height);
            source.Save(Path.Combine(outDir, $"{id:X8}-source.png"), ImageFormat.Png);
            using var result = RuntimeContentArchive.RestoredBitmap(restored.Pixels, restored.Width, restored.Height);
            result.Save(Path.Combine(outDir, $"{id:X8}-datpipe.png"), ImageFormat.Png);
        }
        // The sky star tile, with the numbers the recipe's energy invariant rests on: the
        // retail tile's stars never overlap enough to clip (peak linear <= 1).
        const uint starTexture = RuntimeContentArchive.RestoredStarTextureId;
        using var starSource = RuntimeContentArchive.ReadTextureBitmap(starTexture).Bitmap;
        var starPixels = RuntimeContentArchive.ReadRestoredPixels(starSource);
        var stars = RestoredTextureRecipes.RenderStars(starPixels, starSource.Width, starSource.Height);
        starSource.Save(Path.Combine(outDir, $"{starTexture:X8}-source.png"), ImageFormat.Png);
        using var starResult = RuntimeContentArchive.RestoredBitmap(stars.Pixels, stars.Width, stars.Height);
        starResult.Save(Path.Combine(outDir, $"{starTexture:X8}-datpipe.png"), ImageFormat.Png);
        var restoredStars = RestoredTextureRecipes.FindStars(stars.Pixels, stars.Width, stars.Height).Count;
        double Energy(byte[] pixels, int c) => Enumerable.Range(0, pixels.Length / 4)
            .Sum(i => RestoredTextureRecipes.Linear(pixels[i * 4 + c]));
        var scale2 = (double)(stars.Width / starSource.Width) * (stars.Width / starSource.Width);
        var energy = string.Join(" ", Enumerable.Range(0, 3).Select(c =>
            $"{"BGR"[c]} {Energy(starPixels, c):F4}->{Energy(stars.Pixels, c) / scale2:F4}"));
        Console.WriteLine($"Restored stars {starTexture:X8}: {stars.StarCount} source stars, " +
            $"{restoredStars} restored peaks, peak linear {stars.PeakLinear:F6}, energy {energy}");
        Console.WriteLine($"Restored recipe preview: nine DAT sources and outputs -> {outDir}");
        return 0;
    }
}
