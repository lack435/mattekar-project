using System.Text.Json;
using System.Drawing;
using System.Drawing.Imaging;
using System.Security.Cryptography;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Export the complete retail 0x06 texture namespace used by structural item
/// base, underlay, and overlay DIDs. Runtime code resolves only DIDs published
/// by the client; exporting the namespace avoids guessing which decorations a
/// server or character can expose.
/// </summary>
internal static class ItemIcons
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    /// <summary>
    /// Retail 32x32 item art uses exact white as the default-transparent state contour.
    /// The separate client-authored type and effect chrome textures must retain their
    /// original alpha and colors, so callers exclude those DIDs from this transform.
    /// </summary>
    private static void ApplyDefaultWhiteKey(string path)
    {
        var changed = false;
        var temp = path + ".white-key.tmp";
        {
            using var source = new Bitmap(path);
            if (source.Width != 32 || source.Height != 32)
                return;
            using var keyed = source.Clone(
                new Rectangle(0, 0, source.Width, source.Height), PixelFormat.Format32bppArgb);
            for (var y = 0; y < keyed.Height; ++y)
            {
                for (var x = 0; x < keyed.Width; ++x)
                {
                    var pixel = keyed.GetPixel(x, y);
                    if (pixel.A != 0 && pixel.R == 255 && pixel.G == 255 && pixel.B == 255)
                    {
                        keyed.SetPixel(x, y, Color.FromArgb(0, 255, 255, 255));
                        changed = true;
                    }
                }
            }
            if (changed)
            {
                if (File.Exists(temp))
                    File.Delete(temp);
                keyed.Save(temp, ImageFormat.Png);
            }
        }
        if (!changed)
            return;
        File.Move(temp, path, overwrite: true);
    }

    private static void VerifyWhiteKeyTransform(string outDir)
    {
        var path = Path.Combine(outDir, ".item-white-key-self-test.png");
        try
        {
            using (var fixture = new Bitmap(32, 32, PixelFormat.Format32bppArgb))
            {
                fixture.SetPixel(0, 0, Color.FromArgb(255, 255, 255, 255));
                fixture.SetPixel(1, 0, Color.FromArgb(128, 255, 255, 255));
                fixture.SetPixel(2, 0, Color.FromArgb(255, 254, 255, 255));
                fixture.SetPixel(3, 0, Color.FromArgb(0, 255, 255, 255));
                fixture.Save(path, ImageFormat.Png);
            }
            ApplyDefaultWhiteKey(path);
            using (var result = new Bitmap(path))
            {
                if (result.GetPixel(0, 0).A != 0 || result.GetPixel(1, 0).A != 0 ||
                    result.GetPixel(2, 0).A != 255 || result.GetPixel(3, 0).A != 0)
                    throw new InvalidDataException("item icon exact-white alpha transform failed");
            }
            var first = SHA256.HashData(File.ReadAllBytes(path));
            ApplyDefaultWhiteKey(path);
            var second = SHA256.HashData(File.ReadAllBytes(path));
            if (!first.SequenceEqual(second))
                throw new InvalidDataException("item icon exact-white transform is not idempotent");
        }
        finally
        {
            File.Delete(path);
            File.Delete(path + ".white-key.tmp");
        }
    }

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        VerifyWhiteKeyTransform(outDir);
        var typeBackgrounds = Dats.Portal.Get<DatDidMapper>(0x25000008)
            .ClientEnumToID
            .Where(pair => pair.Value != 0)
            .ToDictionary(pair => pair.Key, pair => pair.Value);
        var effectIcons = Dats.Portal.Get<DatDidMapper>(0x25000009)
            .ClientEnumToID
            .Where(pair => pair.Value != 0)
            .ToDictionary(pair => pair.Key, pair => pair.Value);
        const uint playerIcon = 0x0600127E;
        var clientChrome = typeBackgrounds.Values
            .Concat(effectIcons.Values)
            .Append(playerIcon)
            .ToHashSet();
        var iconIds = new SortedSet<uint>(
            Dats.Portal.Ids.Where(id => (id >> 24) == 0x06));
        if (Dats.HighRes is not null)
        {
            foreach (var id in Dats.HighRes.Ids.Where(id => (id >> 24) == 0x06))
                iconIds.Add(id);
        }

        var icons = new SortedDictionary<string, string>();
        var failed = new List<string>();
        foreach (var iconId in iconIds)
        {
            try
            {
                if (!Exporter.ExportTextureById(iconId, outDir))
                {
                    failed.Add($"0x{iconId:X8}");
                    continue;
                }
                var stem = $"{iconId:X8}";
                var png = Path.Combine(outDir, "textures", stem + ".png");
                var jpg = Path.Combine(outDir, "textures", stem + ".jpg");
                if (File.Exists(png) && !clientChrome.Contains(iconId))
                    ApplyDefaultWhiteKey(png);
                var relative = File.Exists(png)
                    ? $"textures/{stem}.png"
                    : File.Exists(jpg) ? $"textures/{stem}.jpg" : null;
                if (relative is null)
                {
                    failed.Add($"0x{iconId:X8}");
                    continue;
                }
                icons[$"0x{iconId:X8}"] = relative;
            }
            catch (Exception ex)
            {
                failed.Add($"0x{iconId:X8}");
                Console.Error.WriteLine($"  item icon 0x{iconId:X8}: {ex.Message}");
            }
        }

        var path = Path.Combine(outDir, "item_icons.json");
        File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["schema"] = "mattekar.datpipe.item-icons.v1",
            ["generator"] = "datpipe",
            ["source"] = "retail portal/highres 0x06 texture namespace",
            ["declared_icon_count"] = iconIds.Count,
            ["exported_icon_count"] = icons.Count,
            ["failed_icon_count"] = failed.Count,
            ["failed_icons"] = failed,
            ["item_type_backgrounds"] = typeBackgrounds.ToDictionary(
                pair => pair.Key.ToString(), pair => $"0x{pair.Value:X8}"),
            ["ui_effect_icons"] = effectIcons.ToDictionary(
                pair => pair.Key.ToString(), pair => $"0x{pair.Value:X8}"),
            ["player_icon"] = $"0x{playerIcon:X8}",
            ["icons"] = icons,
        }, Json));

        Console.WriteLine($"item icons: {icons.Count}/{iconIds.Count} textures -> {path}");
        if (failed.Count > 0)
            Console.Error.WriteLine($"item icons: {failed.Count} decode failures recorded in the manifest");
        return icons.Count > 0 ? 0 : 1;
    }
}
