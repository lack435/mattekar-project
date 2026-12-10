using System.Buffers.Binary;
using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// The palette indices a worn item's surfaces draw, for the garment survey's palette ranges (tools/garments/survey.py
/// `ranges`, #4913; ADR 0056 "Region tint"). A garment's palette.json zone follows the retail palette ranges its
/// feature is painted in; this lists, for each part the item's ClothingTable swaps on a Setup, the surfaces the drawn
/// GfxObj (its closest drawn degrade level, as the live part swap reports it) draws, each with the texture the table's
/// texture changes put on it and its texel count per palette index. The counts are the runtime's
/// (AcCountPaletteIndices, as UAcRestoredOutfits::AddGarmentTint feeds AcWornGarments::MeasureTints): every texel of the
/// texture's first present image, clip-map key indices (below 8) left out on a Base1ClipMap surface. Also lists every
/// palette template's sub-palettes (a PaletteSet and the ranges it recolours), which the survey groups the counts by.
///
///   datpipe item-palette-ranges <clothing_base 0x10> <setup 0x02>
///
/// prints one JSON object. Generated from the player's DATs; never committed.
/// </summary>
internal static class ItemPaletteRanges
{
    /// <summary>The live palette's size (AC_PALETTE_MAX_COLORS): an index past it counts as the last entry.</summary>
    private const int PaletteSize = 2048;

    public static int List(IReadOnlyList<string> args)
    {
        if (args.Count != 2)
        {
            Console.Error.WriteLine("usage: datpipe item-palette-ranges <clothing_base 0x10> <setup 0x02>");
            return 1;
        }
        var clothingBase = Program.ParseId(args[0]);
        var setup = Program.ParseId(args[1]);
        if ((clothingBase >> 24) != 0x10 || (setup >> 24) != 0x02 || !Dats.Portal.Contains(clothingBase))
        {
            Console.Error.WriteLine($"item-palette-ranges takes a ClothingTable (0x10) in client_portal.dat and a Setup (0x02); " +
                                    $"got 0x{clothingBase:X8}, 0x{setup:X8}");
            return 1;
        }
        var table = Dats.Portal.Get<DatClothingTable>(clothingBase);
        if (!table.ClothingBaseEffects.TryGetValue(setup, out var baseEffect))
        {
            Console.Error.WriteLine($"clothing table 0x{clothingBase:X8} has no entry for Setup 0x{setup:X8}");
            return 1;
        }
        var parts = new List<Dictionary<string, object>>();
        foreach (var objectEffect in baseEffect.CloObjectEffects.OrderBy(effect => effect.Index))
        {
            var drawn = Dats.Portal.Contains(objectEffect.ModelId) ? DegradeVisibility.ClosestDrawnGfxObj(objectEffect.ModelId) : 0u;
            var changes = new Dictionary<uint, uint>();
            foreach (var change in objectEffect.CloTextureEffects)
                changes[change.OldTexture] = change.NewTexture;
            parts.Add(new Dictionary<string, object>
            {
                ["part"] = objectEffect.Index,
                ["gfxobj"] = objectEffect.ModelId,
                ["drawn"] = drawn,
                ["surfaces"] = drawn != 0 && Dats.Portal.Contains(drawn) ? Surfaces(drawn, changes) : new List<Dictionary<string, object>>(),
            });
        }
        var templates = table.ClothingSubPalEffects.OrderBy(pair => pair.Key).Select(pair => new Dictionary<string, object>
        {
            ["template"] = pair.Key,
            ["sub_palettes"] = pair.Value.CloSubPalettes.Select(subPalette => new Dictionary<string, object>
            {
                ["palette_set"] = subPalette.PaletteSet,
                ["ranges"] = subPalette.Ranges.Select(range => new[] { range.Offset, range.NumColors }).ToList(),
            }).ToList(),
        }).ToList();
        Console.WriteLine(JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["clothing_base"] = clothingBase,
            ["setup"] = setup,
            ["parts"] = parts,
            ["templates"] = templates,
        }));
        return 0;
    }

    /// <summary>Each surface GfxObj draws, with the texture Changes puts on it (old 0x05 -> new) and, for a
    /// palette-indexed image, its texel counts by palette index.</summary>
    private static List<Dictionary<string, object>> Surfaces(uint gfxObj, IReadOnlyDictionary<uint, uint> changes)
    {
        var surfaces = new List<Dictionary<string, object>>();
        foreach (var surfaceId in Dats.Portal.Get<DatGfxObj>(gfxObj).Surfaces)
        {
            if (!Dats.Portal.Contains(surfaceId))
                continue;
            var surface = Dats.Portal.Get<SurfaceMaterial>(surfaceId);
            if (surface.OrigTextureId == 0)
                continue;
            var texture = changes.TryGetValue(surface.OrigTextureId, out var changed) ? changed : surface.OrigTextureId;
            var clipMap = surface.Type.HasFlag(SurfaceFlags.Base1ClipMap);
            var entry = new Dictionary<string, object>
            {
                ["surface"] = surfaceId,
                ["texture"] = texture,
                ["changed"] = texture != surface.OrigTextureId,
                ["clip_map"] = clipMap,
            };
            var image = IndexedImage(texture);
            if (image != null)
            {
                entry["image"] = image.Id;
                // An override's index map carries no surface palette (the runtime's binding for new_tex has none),
                // so a changed texture is the image's own default; the surface's palette otherwise.
                var basePalette = surface.OrigPaletteId != 0 && texture == surface.OrigTextureId
                    ? surface.OrigPaletteId : image.DefaultPaletteId ?? 0u;
                entry["base_palette"] = basePalette;
                // Without a palette family the archive writes no index map, and the runtime counts nothing for it.
                if (basePalette != 0)
                    entry["counts"] = CountIndices(image.SourceData, image.Format, clipMap)
                        .Select(pair => new[] { pair.Key, pair.Value }).ToList();
            }
            surfaces.Add(entry);
        }
        return surfaces;
    }

    /// <summary>The palette-indexed (P8 or INDEX16) image a texture draws, as the runtime content archive resolves an
    /// index map: a 0x06 image itself, or a 0x05 texture's first image present in the portal or high-res dat; null
    /// otherwise.</summary>
    private static RenderSurface? IndexedImage(uint texture)
    {
        var imageId = texture;
        if ((texture >> 24) == 0x05)
        {
            if (!Dats.Portal.Contains(texture))
                return null;
            imageId = Dats.Portal.Get<ImgTex>(texture).Textures.FirstOrDefault(id =>
                (id >> 24) == 0x06 && (Dats.Portal.Contains(id) || (Dats.HighRes?.Contains(id) ?? false)));
        }
        var image = (imageId >> 24) == 0x06 ? Dats.FindImage(imageId) : null;
        return image is { IsIndexed: true } ? image : null;
    }

    /// <summary>Texels per palette index (ascending) of an image's raw P8 or INDEX16 data: AcCountPaletteIndices, which
    /// skips the clip-map key indices (below 8) on a clip-map surface and counts an index past the palette as its last
    /// entry. Empty for any other format or a truncated buffer.</summary>
    internal static SortedDictionary<int, long> CountIndices(ReadOnlySpan<byte> data, PixelFormatId format, bool clipMap)
    {
        var counts = new SortedDictionary<int, long>();
        var stride = format switch
        {
            PixelFormatId.PFID_INDEX16 => 2,
            PixelFormatId.PFID_P8 => 1,
            _ => 0,
        };
        if (stride == 0 || data.Length % stride != 0)
            return counts;
        for (var offset = 0; offset < data.Length; offset += stride)
        {
            int index = stride == 2 ? BinaryPrimitives.ReadUInt16LittleEndian(data.Slice(offset, 2)) : data[offset];
            if (clipMap && index < RuntimeContentArchive.ClipMapKeyIndexLimit)
                continue;
            index = Math.Min(index, PaletteSize - 1);
            counts[index] = counts.GetValueOrDefault(index) + 1;
        }
        return counts;
    }

    public static int SelfTest()
    {
        var failures = 0;
        void Check(bool condition, string what)
        {
            if (!condition)
            {
                Console.Error.WriteLine($"FAIL: {what}");
                ++failures;
            }
        }
        // INDEX16 texels 3, 320, 320, 4000 (little-endian).
        var wide = new byte[] { 3, 0, 0x40, 0x01, 0x40, 0x01, 0xA0, 0x0F };
        var plain = CountIndices(wide, PixelFormatId.PFID_INDEX16, false);
        Check(plain.Count == 3 && plain[3] == 1 && plain[320] == 2, "INDEX16 texels count per index");
        Check(plain.GetValueOrDefault(PaletteSize - 1) == 1, "an index past the palette counts as its last entry");
        var clipped = CountIndices(wide, PixelFormatId.PFID_INDEX16, true);
        Check(!clipped.ContainsKey(3) && clipped[320] == 2, "a clip-map surface leaves out the key indices below 8");
        var narrow = CountIndices(new byte[] { 7, 8, 8 }, PixelFormatId.PFID_P8, true);
        Check(narrow.Count == 1 && narrow[8] == 2, "P8 texels count, index 8 is the first a clip map keeps");
        Check(CountIndices(new byte[] { 1, 2, 3 }, PixelFormatId.PFID_INDEX16, false).Count == 0,
            "a truncated INDEX16 buffer counts nothing");
        Check(CountIndices(new byte[] { 1, 2, 3, 4 }, PixelFormatId.PFID_DXT1, false).Count == 0,
            "a non-indexed format counts nothing");
        Console.WriteLine(failures == 0 ? "item-palette-ranges-self-test: ok" : $"item-palette-ranges-self-test: {failures} failed");
        return failures == 0 ? 0 : 1;
    }
}
