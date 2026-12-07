using System.Drawing;
using System.Drawing.Imaging;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace DatPipe;

/// <summary>
/// Exports ADR 0023's explicit cursor catalog. Retail DIDs are provenance, not
/// semantics: the checked-in product fixture names every mapping we support and
/// leaves every other client enum visibly unknown with one bounded fallback.
/// </summary>
internal static class Cursors
{
    private sealed class Catalog
    {
        [JsonPropertyName("schema")] public string Schema { get; set; } = "";
        [JsonPropertyName("platform_dpi")] public List<int> PlatformDpi { get; set; } = [];
        [JsonPropertyName("accessibility_scale_percent")] public List<int> Scales { get; set; } = [];
        [JsonPropertyName("fallback_mapping")] public string FallbackMapping { get; set; } = "";
        [JsonPropertyName("client_enum_dids")] public List<EnumDid> ClientEnums { get; set; } = [];
        [JsonPropertyName("mappings")] public List<Mapping> Mappings { get; set; } = [];
        [JsonPropertyName("generated_artwork")] public List<GeneratedArtwork> GeneratedArtwork { get; set; } = [];
        [JsonPropertyName("animated_artwork")] public List<object> AnimatedArtwork { get; set; } = [];
    }

    private sealed class EnumDid
    {
        [JsonPropertyName("enum")] public int Enum { get; set; }
        [JsonPropertyName("did")] public string Did { get; set; } = "";
    }

    private sealed class Mapping
    {
        [JsonPropertyName("key")] public string Key { get; set; } = "";
        [JsonPropertyName("source_did")] public string? SourceDid { get; set; }
        [JsonPropertyName("generated_artwork")] public string? GeneratedArtwork { get; set; }
        [JsonPropertyName("client_enum")] public int? ClientEnum { get; set; }
        [JsonPropertyName("mode")] public string? Mode { get; set; }
        [JsonPropertyName("role")] public string Role { get; set; } = "";
        [JsonPropertyName("classification")] public string Classification { get; set; } = "";
        [JsonPropertyName("hotspot")] public List<int> Hotspot { get; set; } = [];
    }

    private sealed class GeneratedArtwork
    {
        [JsonPropertyName("key")] public string Key { get; set; } = "";
        [JsonPropertyName("width")] public int Width { get; set; }
        [JsonPropertyName("height")] public int Height { get; set; }
        [JsonPropertyName("palette")] public Dictionary<string, string> Palette { get; set; } = [];
        [JsonPropertyName("rows")] public List<string> Rows { get; set; } = [];
    }

    private readonly record struct AlphaBounds(int MinX, int MinY, int MaxX, int MaxY)
    {
        public object ToManifest() => new
        {
            min_x = MinX,
            min_y = MinY,
            max_x = MaxX,
            max_y = MaxY,
        };
    }

    private static readonly JsonSerializerOptions InputJson = new()
    {
        PropertyNameCaseInsensitive = false,
    };

    private static readonly JsonSerializerOptions OutputJson = new()
    {
        WriteIndented = true,
    };

    public static int Export(string outDir, string fixturePath)
    {
        var catalog = LoadAndValidate(fixturePath);
        Directory.CreateDirectory(outDir);
        var cursorRoot = Path.Combine(outDir, "cursors");
        var sourceRoot = Path.Combine(cursorRoot, "source");
        Directory.CreateDirectory(sourceRoot);

        var decodeRoot = Path.Combine(outDir, ".cursor_decode");
        var sources = new SortedDictionary<string, object>();
        var sourcePaths = new Dictionary<string, string>();
        try
        {
            var dids = catalog.ClientEnums.Select(entry => ParseDid(entry.Did))
                .Concat(catalog.Mappings.Where(entry => entry.SourceDid is not null)
                    .Select(entry => ParseDid(entry.SourceDid!)))
                .Distinct()
                .OrderBy(value => value);
            foreach (var did in dids)
            {
                if (!Exporter.ExportTextureById(did, decodeRoot))
                    throw new InvalidDataException($"cursor DID 0x{did:X8} did not decode");
                var decoded = Path.Combine(decodeRoot, "textures", $"{did:X8}.png");
                if (!File.Exists(decoded))
                    throw new InvalidDataException($"cursor DID 0x{did:X8} was not a PNG");
                using var bitmap = Normalize(decoded);
                var key = $"0x{did:X8}";
                var dest = Path.Combine(sourceRoot, $"{did:X8}.png");
                bitmap.Save(dest, ImageFormat.Png);
                sourcePaths[key] = dest;
                sources[key] = DescribeImage(dest, bitmap, outDir);
            }

            foreach (var artwork in catalog.GeneratedArtwork.OrderBy(entry => entry.Key, StringComparer.Ordinal))
            {
                using var bitmap = RenderGenerated(artwork);
                var dest = Path.Combine(sourceRoot, artwork.Key + ".png");
                bitmap.Save(dest, ImageFormat.Png);
                sourcePaths[artwork.Key] = dest;
                sources[artwork.Key] = DescribeImage(dest, bitmap, outDir);
            }
        }
        finally
        {
            if (Directory.Exists(decodeRoot))
                Directory.Delete(decodeRoot, recursive: true);
        }

        var variants = new List<object>();
        foreach (var mapping in catalog.Mappings.OrderBy(entry => entry.Key, StringComparer.Ordinal))
        {
            var artworkKey = mapping.SourceDid ?? mapping.GeneratedArtwork!;
            using var source = new Bitmap(sourcePaths[artworkKey]);
            foreach (var dpi in catalog.PlatformDpi)
            {
                foreach (var scale in catalog.Scales)
                {
                    var numerator = dpi * scale;
                    const int denominator = 96 * 100;
                    var width = ScaleValue(source.Width, numerator, denominator, minimumOne: true);
                    var height = ScaleValue(source.Height, numerator, denominator, minimumOne: true);
                    var hotX = ScaleValue(mapping.Hotspot[0], numerator, denominator, minimumOne: false);
                    var hotY = ScaleValue(mapping.Hotspot[1], numerator, denominator, minimumOne: false);
                    using var scaled = ScaleNearest(source, width, height);
                    VerifyNearest(source, scaled);
                    var relative = Path.Combine("cursors", $"dpi{dpi}", $"scale{scale}", mapping.Key + ".png");
                    var dest = Path.Combine(outDir, relative);
                    Directory.CreateDirectory(Path.GetDirectoryName(dest)!);
                    scaled.Save(dest, ImageFormat.Png);
                    variants.Add(new
                    {
                        mapping = mapping.Key,
                        source_artwork = artworkKey,
                        platform_dpi = dpi,
                        accessibility_scale_percent = scale,
                        path = relative.Replace('\\', '/'),
                        width,
                        height,
                        hotspot = new[] { hotX, hotY },
                        alpha_bounds = FindAlphaBounds(scaled).ToManifest(),
                        sha256 = Sha256(dest),
                    });
                }
            }
        }

        var knownEnums = catalog.Mappings.Where(entry => entry.ClientEnum.HasValue)
            .ToDictionary(entry => entry.ClientEnum!.Value, entry => entry.Key);
        var enumInventory = catalog.ClientEnums.Select(entry => new
        {
            client_enum = entry.Enum,
            source_did = entry.Did,
            classification = knownEnums.ContainsKey(entry.Enum) ? "known" : "unknown",
            mapping = knownEnums.GetValueOrDefault(entry.Enum),
            fallback_mapping = knownEnums.ContainsKey(entry.Enum) ? null : catalog.FallbackMapping,
        }).ToArray();
        var manifest = new
        {
            schema = "mattekar.datpipe.cursor-catalog.v1",
            generator = "datpipe",
            source_fixture = Path.GetFileName(fixturePath),
            fallback_mapping = catalog.FallbackMapping,
            platform_dpi = catalog.PlatformDpi,
            accessibility_scale_percent = catalog.Scales,
            animated_artwork_count = catalog.AnimatedArtwork.Count,
            animated_artwork_status = catalog.AnimatedArtwork.Count == 0
                ? "not_applicable_no_authored_animated_cursor"
                : "authored_ani_required",
            enum_inventory = enumInventory,
            mappings = catalog.Mappings,
            sources,
            variants,
        };
        var manifestPath = Path.Combine(outDir, "cursor_catalog.json");
        File.WriteAllText(manifestPath, JsonSerializer.Serialize(manifest, OutputJson));
        Console.WriteLine($"cursor catalog: {catalog.Mappings.Count} mappings, " +
            $"{sources.Count} sources, {variants.Count} variants -> {manifestPath}");
        return 0;
    }

    public static int SelfTest(string fixturePath)
    {
        var catalog = LoadAndValidate(fixturePath);
        using var source = new Bitmap(3, 4, PixelFormat.Format32bppArgb);
        source.SetPixel(0, 0, Color.FromArgb(255, 255, 0, 0));
        source.SetPixel(2, 3, Color.FromArgb(128, 0, 0, 255));
        using var scaled = ScaleNearest(source, 6, 5);
        VerifyNearest(source, scaled);
        for (var y = 0; y < scaled.Height; ++y)
        {
            for (var x = 0; x < scaled.Width; ++x)
            {
                var expected = x < 2 && y < 2
                    ? Color.FromArgb(255, 255, 0, 0)
                    : x >= 4 && y == 4
                        ? Color.FromArgb(128, 0, 0, 255)
                        : Color.FromArgb(0, 0, 0, 0);
                if (scaled.GetPixel(x, y).ToArgb() != expected.ToArgb())
                    throw new InvalidDataException(
                        "cursor nearest-neighbor handwritten fixture failed");
            }
        }
        if (FindAlphaBounds(scaled) != new AlphaBounds(0, 0, 5, 4))
            throw new InvalidDataException("cursor nearest-neighbor alpha-bound fixture failed");
        if (ScaleValue(16, 125, 100, minimumOne: false) != 20 ||
            ScaleValue(16, 150, 100, minimumOne: false) != 24 ||
            ScaleValue(16, 200, 100, minimumOne: false) != 32)
            throw new InvalidDataException("cursor hotspot scale fixture failed");
        if (catalog.AnimatedArtwork.Count != 0)
            throw new InvalidDataException("animated cursor entries require an authored ANI fixture");
        Console.WriteLine("cursor self-test: PASS");
        return 0;
    }

    private static Catalog LoadAndValidate(string fixturePath)
    {
        var catalog = JsonSerializer.Deserialize<Catalog>(File.ReadAllText(fixturePath), InputJson)
            ?? throw new InvalidDataException("cursor catalog fixture was empty");
        if (catalog.Schema != "mattekar.product.cursor-catalog.v1")
            throw new InvalidDataException($"unsupported cursor catalog schema {catalog.Schema}");
        if (!catalog.PlatformDpi.SequenceEqual(new[] { 96, 120, 144, 192 }) ||
            !catalog.Scales.SequenceEqual(new[] { 100, 125, 150, 200 }))
            throw new InvalidDataException("cursor DPI or accessibility buckets drifted");
        if (catalog.ClientEnums.Count != 41 ||
            !catalog.ClientEnums.Select(entry => entry.Enum).SequenceEqual(Enumerable.Range(1, 41)))
            throw new InvalidDataException("cursor client-enum inventory must cover 1 through 41 in order");
        if (catalog.Mappings.Select(entry => entry.Key).Distinct(StringComparer.Ordinal).Count() != catalog.Mappings.Count)
            throw new InvalidDataException("cursor mapping keys must be unique");
        if (!catalog.Mappings.Any(entry => entry.Key == catalog.FallbackMapping))
            throw new InvalidDataException("cursor fallback mapping is absent");
        var generatedKeys = catalog.GeneratedArtwork.Select(entry => entry.Key).ToHashSet(StringComparer.Ordinal);
        foreach (var mapping in catalog.Mappings)
        {
            if ((mapping.SourceDid is null) == (mapping.GeneratedArtwork is null))
                throw new InvalidDataException($"cursor mapping {mapping.Key} must name exactly one artwork source");
            if (mapping.GeneratedArtwork is not null && !generatedKeys.Contains(mapping.GeneratedArtwork))
                throw new InvalidDataException($"cursor mapping {mapping.Key} names absent generated artwork");
            if (mapping.Hotspot.Count != 2 || mapping.Hotspot.Any(value => value < 0))
                throw new InvalidDataException($"cursor mapping {mapping.Key} has an invalid hotspot");
            if (mapping.Classification is not ("known" or "authored_fallback"))
                throw new InvalidDataException($"cursor mapping {mapping.Key} has an invalid classification");
        }
        foreach (var artwork in catalog.GeneratedArtwork)
        {
            if (artwork.Width <= 0 || artwork.Height <= 0 || artwork.Rows.Count != artwork.Height ||
                artwork.Rows.Any(row => row.Length != artwork.Width))
                throw new InvalidDataException($"generated cursor artwork {artwork.Key} dimensions do not match its rows");
        }
        return catalog;
    }

    private static Bitmap RenderGenerated(GeneratedArtwork artwork)
    {
        var palette = artwork.Palette.ToDictionary(
            pair => pair.Key.Single(), pair => ParseColor(pair.Value));
        var bitmap = new Bitmap(artwork.Width, artwork.Height, PixelFormat.Format32bppArgb);
        for (var y = 0; y < artwork.Height; ++y)
        {
            for (var x = 0; x < artwork.Width; ++x)
            {
                var symbol = artwork.Rows[y][x];
                if (symbol == ' ')
                {
                    bitmap.SetPixel(x, y, Color.Transparent);
                }
                else if (palette.TryGetValue(symbol, out var color))
                {
                    bitmap.SetPixel(x, y, color);
                }
                else
                {
                    throw new InvalidDataException(
                        $"generated cursor artwork {artwork.Key} uses unknown palette symbol {symbol}");
                }
            }
        }
        return bitmap;
    }

    private static Color ParseColor(string value)
    {
        if (value.Length != 9 || value[0] != '#')
            throw new InvalidDataException($"cursor palette color {value} is not #RRGGBBAA");
        var rgba = Convert.ToUInt32(value[1..], 16);
        return Color.FromArgb((byte)rgba, (byte)(rgba >> 24), (byte)(rgba >> 16), (byte)(rgba >> 8));
    }

    private static Bitmap Normalize(string path)
    {
        using var source = new Bitmap(path);
        return source.Clone(new Rectangle(0, 0, source.Width, source.Height), PixelFormat.Format32bppArgb);
    }

    private static Bitmap ScaleNearest(Bitmap source, int width, int height)
    {
        var result = new Bitmap(width, height, PixelFormat.Format32bppArgb);
        for (var y = 0; y < height; ++y)
        {
            var sourceY = Math.Min(source.Height - 1, y * source.Height / height);
            for (var x = 0; x < width; ++x)
            {
                var sourceX = Math.Min(source.Width - 1, x * source.Width / width);
                result.SetPixel(x, y, source.GetPixel(sourceX, sourceY));
            }
        }
        return result;
    }

    private static void VerifyNearest(Bitmap source, Bitmap scaled)
    {
        for (var y = 0; y < scaled.Height; ++y)
        {
            for (var x = 0; x < scaled.Width; ++x)
            {
                var expected = source.GetPixel(
                    Math.Min(source.Width - 1, x * source.Width / scaled.Width),
                    Math.Min(source.Height - 1, y * source.Height / scaled.Height));
                if (scaled.GetPixel(x, y).ToArgb() != expected.ToArgb())
                    throw new InvalidDataException("cursor nearest-neighbor scale verification failed");
            }
        }
    }

    private static AlphaBounds FindAlphaBounds(Bitmap bitmap)
    {
        var minX = bitmap.Width;
        var minY = bitmap.Height;
        var maxX = -1;
        var maxY = -1;
        for (var y = 0; y < bitmap.Height; ++y)
        {
            for (var x = 0; x < bitmap.Width; ++x)
            {
                if (bitmap.GetPixel(x, y).A == 0)
                    continue;
                minX = Math.Min(minX, x);
                minY = Math.Min(minY, y);
                maxX = Math.Max(maxX, x);
                maxY = Math.Max(maxY, y);
            }
        }
        if (maxX < 0)
            throw new InvalidDataException("cursor artwork is fully transparent");
        return new AlphaBounds(minX, minY, maxX, maxY);
    }

    private static object DescribeImage(string path, Bitmap bitmap, string outDir) => new
    {
        path = Path.GetRelativePath(outDir, path).Replace('\\', '/'),
        width = bitmap.Width,
        height = bitmap.Height,
        alpha_bounds = FindAlphaBounds(bitmap).ToManifest(),
        sha256 = Sha256(path),
    };

    private static int ScaleValue(int value, int numerator, int denominator, bool minimumOne)
    {
        var scaled = (value * numerator + denominator / 2) / denominator;
        return minimumOne ? Math.Max(1, scaled) : scaled;
    }

    private static uint ParseDid(string value) => Convert.ToUInt32(value[2..], 16);

    private static string Sha256(string path) =>
        Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(path))).ToLowerInvariant();
}
