using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// A loot palette composed as the game composes it, for the item studio's palette preview (#3208). The server
/// builds an item's ObjDesc from its weenie: the ClothingBase table's entry for the palette template lists
/// sub-palettes, each a PaletteSet (one Palette picked by the shade) and the colour ranges it covers; the
/// client then copies each range onto the weenie's PaletteBase at the same indices (Palette::Modify, 0x53EEC0)
/// and draws every palette-indexed surface of the item with the result. The weenie's ids are server data (the
/// ACE world database), not DAT data, so the caller passes them (tools/items/loot_palette.py looks them up).
/// The same table's entry for the item's Setup lists the texture changes the client applies with the palette
/// (ClothingTable::BuildObjDesc 0x5A89B0): per part, an old SurfaceTexture the client draws the new one in
/// place of.
///
///   datpipe item-palette <palette_base 0x04> <clothing_base 0x10> <palette_template> <shade 0..1> <setup 0x02>
///
/// prints one JSON object: the ids, the sub-palettes, the composed ARGB colours and the texture changes.
/// </summary>
internal static class ItemPalettes
{
    internal sealed record SubPalette(uint Palette, uint Offset, uint Count);

    public static int Compose(IReadOnlyList<string> args)
    {
        if (args.Count != 5 || !double.TryParse(args[3], System.Globalization.NumberStyles.Float,
                System.Globalization.CultureInfo.InvariantCulture, out var shade))
        {
            Console.Error.WriteLine("usage: datpipe item-palette <palette_base 0x04> <clothing_base 0x10> <palette_template> <shade 0..1> <setup 0x02>");
            return 1;
        }
        var paletteBase = Program.ParseId(args[0]);
        var clothingBase = Program.ParseId(args[1]);
        var template = Program.ParseId(args[2]);
        var setup = Program.ParseId(args[4]);
        if ((paletteBase >> 24) != 0x04 || (clothingBase >> 24) != 0x10 || (setup >> 24) != 0x02)
        {
            Console.Error.WriteLine($"item-palette takes a Palette (0x04), a ClothingTable (0x10) and a Setup (0x02); " +
                                    $"got 0x{paletteBase:X8}, 0x{clothingBase:X8}, 0x{setup:X8}");
            return 1;
        }
        var portal = Dats.Portal;
        if (!portal.Contains(paletteBase) || !portal.Contains(clothingBase))
        {
            Console.Error.WriteLine($"0x{paletteBase:X8} or 0x{clothingBase:X8} is not in client_portal.dat");
            return 1;
        }
        var table = portal.Get<DatClothingTable>(clothingBase);
        if (!table.ClothingSubPalEffects.TryGetValue(template, out var effect))
        {
            var known = string.Join(", ", table.ClothingSubPalEffects.Keys.Order());
            Console.Error.WriteLine($"clothing table 0x{clothingBase:X8} has no palette template {template} (it has {known})");
            return 1;
        }
        var subPalettes = new List<SubPalette>();
        foreach (var cloSubPalette in effect.CloSubPalettes)
        {
            var set = Dats.Portal.Get<PalSet>(cloSubPalette.PaletteSet);
            var index = PaletteIndex(set.PaletteIds.Count, shade);
            if (index < 0)
            {
                Console.Error.WriteLine($"palette set 0x{cloSubPalette.PaletteSet:X8} has no palette at shade {shade} (shades run 0..1)");
                return 1;
            }
            foreach (var range in cloSubPalette.Ranges)
                subPalettes.Add(new SubPalette(set.PaletteIds[index], range.Offset, range.NumColors));
        }
        var colors = Expand(Dats.Portal.Get<DatPalette>(paletteBase).Colors);
        foreach (var subPalette in subPalettes)
        {
            if (!Overlay(colors, Expand(Dats.Portal.Get<DatPalette>(subPalette.Palette).Colors), subPalette.Offset, subPalette.Count))
            {
                // Retail drops the whole shift when one range does not fit (Palette::Modify fails, so
                // makeModifiedPalette returns null): the item keeps its default palette.
                Console.Error.WriteLine($"sub-palette 0x{subPalette.Palette:X8} range {subPalette.Offset}+{subPalette.Count} " +
                                        $"does not fit the {colors.Length}-colour base 0x{paletteBase:X8}; the client draws no shift");
                return 1;
            }
        }
        var result = new Dictionary<string, object>
        {
            ["palette_base"] = $"0x{paletteBase:X8}",
            ["clothing_base"] = $"0x{clothingBase:X8}",
            ["setup"] = $"0x{setup:X8}",
            ["palette_template"] = template,
            ["shade"] = shade,
            ["sub_palettes"] = subPalettes.Select(subPalette => new Dictionary<string, object>
            {
                ["palette"] = $"0x{subPalette.Palette:X8}",
                ["offset"] = subPalette.Offset,
                ["count"] = subPalette.Count,
            }).ToList(),
            ["colors"] = colors,
            ["texture_changes"] = TextureChanges(table, setup),
        };
        Console.WriteLine(JsonSerializer.Serialize(result));
        return 0;
    }

    /// <summary>
    ///   datpipe item-texture-changes <clothing_base 0x10> <setup 0x02>
    ///
    /// prints the texture changes a ClothingTable makes on a Setup without a palette: what the server sends for a
    /// weenie that sets no palette template (the Totem Buadren, #3254).
    /// </summary>
    public static int ListTextureChanges(IReadOnlyList<string> args)
    {
        if (args.Count != 2)
        {
            Console.Error.WriteLine("usage: datpipe item-texture-changes <clothing_base 0x10> <setup 0x02>");
            return 1;
        }
        var clothingBase = Program.ParseId(args[0]);
        var setup = Program.ParseId(args[1]);
        if ((clothingBase >> 24) != 0x10 || (setup >> 24) != 0x02 || !Dats.Portal.Contains(clothingBase))
        {
            Console.Error.WriteLine($"item-texture-changes takes a ClothingTable (0x10) in client_portal.dat and a Setup (0x02); " +
                                    $"got 0x{clothingBase:X8}, 0x{setup:X8}");
            return 1;
        }
        var result = new Dictionary<string, object>
        {
            ["clothing_base"] = $"0x{clothingBase:X8}",
            ["setup"] = $"0x{setup:X8}",
            ["texture_changes"] = TextureChanges(Dats.Portal.Get<DatClothingTable>(clothingBase), setup),
        };
        Console.WriteLine(JsonSerializer.Serialize(result));
        return 0;
    }

    /// <summary>The texture changes Table's entry for Setup lists, each {part, old, new} (0x05 SurfaceTextures), as
    /// ClothingTable::BuildObjDesc (0x5A89B0) applies them; none when the table has no entry for the Setup. A change to
    /// a texture its part does not draw is left out: the entry for a Setup can list one (the gauntlets' 0x05002040,
    /// #4293), and it changes nothing on that Setup.</summary>
    private static List<Dictionary<string, object>> TextureChanges(DatClothingTable table, uint setup)
    {
        var changes = new List<Dictionary<string, object>>();
        if (!table.ClothingBaseEffects.TryGetValue(setup, out var baseEffect))
            return changes;
        var drawn = PartTextures(setup);
        foreach (var objectEffect in baseEffect.CloObjectEffects)
            foreach (var textureEffect in objectEffect.CloTextureEffects)
                if (Draws(drawn, (int)objectEffect.Index, textureEffect.OldTexture))
                    changes.Add(new Dictionary<string, object>
                    {
                        ["part"] = objectEffect.Index,
                        ["old"] = textureEffect.OldTexture,
                        ["new"] = textureEffect.NewTexture,
                    });
        return changes;
    }

    /// <summary>The SurfaceTextures (0x05) each part of Setup draws, by part index: its GfxObj's surfaces' textures.
    /// Empty when the Setup is not in the portal dat.</summary>
    private static List<HashSet<uint>> PartTextures(uint setup)
    {
        var parts = new List<HashSet<uint>>();
        if (!Dats.Portal.Contains(setup))
            return parts;
        foreach (var part in Dats.Portal.Get<DatSetup>(setup).Parts)
        {
            var textures = new HashSet<uint>();
            if (Dats.Portal.Contains(part))
                foreach (var surface in Dats.Portal.Get<DatGfxObj>(part).Surfaces)
                    if (Dats.Portal.Contains(surface))
                        textures.Add(Dats.Portal.Get<SurfaceMaterial>(surface).OrigTextureId);
            parts.Add(textures);
        }
        return parts;
    }

    /// <summary>Whether part Part draws Texture; true when the parts are unknown, so nothing is dropped blind.</summary>
    internal static bool Draws(IReadOnlyList<HashSet<uint>> parts, int part, uint texture) =>
        parts.Count == 0 || (part >= 0 && part < parts.Count && parts[part].Contains(texture));

    /// <summary>
    ///   datpipe item-palette-templates <clothing_base 0x10>
    ///
    /// prints the palette templates a ClothingTable offers, by id: the choices item-palette takes for an item of
    /// that table. The client carries no names for them (ClothingTable::BuildObjDesc 0x5A89B0 keys them by bare id).
    /// </summary>
    public static int ListTemplates(IReadOnlyList<string> args)
    {
        if (args.Count != 1)
        {
            Console.Error.WriteLine("usage: datpipe item-palette-templates <clothing_base 0x10>");
            return 1;
        }
        var clothingBase = Program.ParseId(args[0]);
        if ((clothingBase >> 24) != 0x10 || !Dats.Portal.Contains(clothingBase))
        {
            Console.Error.WriteLine($"0x{clothingBase:X8} is not a ClothingTable in client_portal.dat");
            return 1;
        }
        var table = Dats.Portal.Get<DatClothingTable>(clothingBase);
        var result = new Dictionary<string, object>
        {
            ["clothing_base"] = $"0x{clothingBase:X8}",
            ["templates"] = table.ClothingSubPalEffects.Keys.Order().Select(template => new Dictionary<string, object>
            {
                ["id"] = template,
            }).ToList(),
        };
        Console.WriteLine(JsonSerializer.Serialize(result));
        return 0;
    }

    /// <summary>
    ///   datpipe item-palette-shades <clothing_base 0x10> <offset> <count>
    ///
    /// prints, for each palette template of a ClothingTable, the colours Offset..Offset+Count of every palette its shade
    /// can pick, in shade order (PaletteIndex): what an item of that table can look like there. A template whose
    /// sub-palettes leave part of the range to the base palette is left out.
    /// </summary>
    public static int ListShades(IReadOnlyList<string> args)
    {
        if (args.Count != 3 || !uint.TryParse(args[1], out var offset) || !uint.TryParse(args[2], out var count) || count == 0)
        {
            Console.Error.WriteLine("usage: datpipe item-palette-shades <clothing_base 0x10> <offset> <count>");
            return 1;
        }
        var clothingBase = Program.ParseId(args[0]);
        if ((clothingBase >> 24) != 0x10 || !Dats.Portal.Contains(clothingBase))
        {
            Console.Error.WriteLine($"0x{clothingBase:X8} is not a ClothingTable in client_portal.dat");
            return 1;
        }
        var templates = new List<Dictionary<string, object>>();
        foreach (var (template, effect) in Dats.Portal.Get<DatClothingTable>(clothingBase).ClothingSubPalEffects.OrderBy(pair => pair.Key))
        {
            var covering = effect.CloSubPalettes.FirstOrDefault(sub => sub.Ranges.Any(
                range => range.Offset <= offset && (ulong)range.Offset + range.NumColors >= (ulong)offset + count));
            if (covering is null)
                continue;
            templates.Add(new Dictionary<string, object>
            {
                ["template"] = template,
                ["shades"] = Dats.Portal.Get<PalSet>(covering.PaletteSet).PaletteIds.Select(id =>
                    Expand(Dats.Portal.Get<DatPalette>(id).Colors).Skip((int)offset).Take((int)count).ToArray()).ToList(),
            });
        }
        Console.WriteLine(JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["clothing_base"] = $"0x{clothingBase:X8}",
            ["range"] = new[] { offset, count },
            ["templates"] = templates,
        }));
        return 0;
    }

    /// <summary>The palette a shade picks from a set of Count: retail's PalSet::GetPaletteID (0x5AD620) splits
    /// 0..1 into Count equal bands; -1 for an empty set or a shade outside 0..1 (retail's null palette).</summary>
    internal static int PaletteIndex(int count, double shade) =>
        count > 0 && shade >= 0.0 && shade <= 1.0 ? (int)((count - 1e-6) * shade) : -1;

    /// <summary>A palette's colours as the client holds them: a 256-colour palette widens to 2048, each colour
    /// repeated eight times (Palette::InitLoad, 0x53EDC0); any other size is kept.</summary>
    internal static uint[] Expand(IReadOnlyList<uint> colors)
    {
        if (colors.Count != 256)
            return colors.ToArray();
        var wide = new uint[2048];
        for (var index = 0; index < wide.Length; ++index)
            wide[index] = colors[index / 8];
        return wide;
    }

    /// <summary>Copy Sub's colours Offset..Offset+Count onto Target at the same indices (Palette::Modify); false,
    /// leaving Target as it is, when the range runs past either palette.</summary>
    internal static bool Overlay(uint[] target, uint[] sub, uint offset, uint count)
    {
        var end = (long)offset + count;
        if (end > target.Length || end > sub.Length)
            return false;
        Array.Copy(sub, offset, target, offset, count);
        return true;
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
        // Four palettes split 0..1 into four bands; 1.0 is still the last one, and 0.8 is the fourth (a
        // (count - 1) scale would pick the third).
        // A change only counts on a part that draws its old texture (#4293); unknown parts drop nothing.
        var drawnParts = new List<HashSet<uint>> { new() { 0x0500203Du }, new() { 0x05002040u } };
        Check(Draws(drawnParts, 0, 0x0500203Du), "a part draws its own texture");
        Check(!Draws(drawnParts, 0, 0x05002040u), "a part does not draw another part's texture");
        Check(!Draws(drawnParts, 2, 0x0500203Du), "a part past the Setup draws nothing");
        Check(Draws(new List<HashSet<uint>>(), 0, 0x05002040u), "unknown parts keep every change");
        Check(PaletteIndex(4, 0.0) == 0, "shade 0 picks the first palette");
        Check(PaletteIndex(4, 0.8) == 3, "shade 0.8 of four picks the fourth");
        Check(PaletteIndex(4, 1.0) == 3, "shade 1 picks the last palette");
        Check(PaletteIndex(4, 0.24) == 0 && PaletteIndex(4, 0.26) == 1, "the bands are equal");
        Check(PaletteIndex(4, -0.1) == -1 && PaletteIndex(4, 1.1) == -1, "a shade outside 0..1 picks nothing");
        Check(PaletteIndex(0, 0.5) == -1, "an empty set picks nothing");

        var narrow = Enumerable.Range(0, 256).Select(index => 0xFF000000u | (uint)index).ToArray();
        var wide = Expand(narrow);
        Check(wide.Length == 2048, "a 256-colour palette widens to 2048");
        Check(wide[8] == narrow[1] && wide[15] == narrow[1] && wide[16] == narrow[2], "each colour repeats eight times");
        Check(Expand(new uint[2048]).Length == 2048, "a 2048-colour palette is kept");

        var target = Enumerable.Repeat(0xFF111111u, 2048).ToArray();
        var sub = Enumerable.Range(0, 2048).Select(index => 0xFF000000u | (uint)index).ToArray();
        Check(Overlay(target, sub, 64, 16), "a range inside both palettes overlays");
        Check(target[63] == 0xFF111111u && target[80] == 0xFF111111u, "colours outside the range are kept");
        Check(target[64] == sub[64] && target[79] == sub[79], "the range takes the sub-palette's colours at the same indices");
        var before = (uint[])target.Clone();
        Check(!Overlay(target, sub, 2040, 16), "a range past the palette is refused");
        Check(target.SequenceEqual(before), "a refused range changes nothing");


        Console.WriteLine(failures == 0 ? "item-palette-self-test: ok" : $"item-palette-self-test: {failures} failed");
        return failures == 0 ? 0 : 1;
    }
}
