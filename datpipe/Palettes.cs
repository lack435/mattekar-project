using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Diagnostic for character-customization palette work (skin/hair color): decode a 0x04
/// Palette, a 0x0F PaletteSet, and preview a SubPalette application. Read-only, needs only
/// client_portal.dat. Motivation + mechanism in
/// re/offsets/objdesc-character-customization.md.
///
/// AC recolor mechanism (ground truth: retail Palette_UnPack 0x53F070 / PalSet_UnPack 0x5AD730 + SubPalette.Unpack):
///   - Palette (0x04): an ARGB color list (the ramp a paletted body texture indexes into).
///   - PaletteSet (0x0F): a list of Palettes indexed by a character-creation HUE in [0,1]
///     (PalSet::GetPaletteID: idx = floor((count - eps) * hue)).
///   - A SubPalette override = { SubID (0x04), Offset (stored byte * 8), NumColors
///     (stored byte * 8; 0 -> 256*8) }: OVERWRITE NumColors entries of the target palette
///     starting at Offset with SubID's colors. This is how skin/hair recolors a range of the
///     body's base palette (0x0400007E). The composed palette then colorizes the paletted
///     body texture.
///
/// Runtime NOTE (why this is only a preview): the ACTUAL per-character choice -- which hue,
/// which subpalette ranges -- is server ObjDesc data, not in the DAT. This verb decodes the
/// DAT palettes and lets you replay a shift by hand to validate the UE palette-LUT path (keep
/// body textures as palette INDICES; apply a 256-entry LUT per character in the material).
///
///   datpipe inspect-palette 0x0400007E                     # dump a palette's colors
///   datpipe inspect-palette 0x0F0007D1                     # a PaletteSet: list + hue samples
///   datpipe inspect-palette 0x0400007E +sub 0x04000F43 4 24  # preview: base, then overwrite
///                                                            #   24 colors at offset 4 from sub
/// (offset/numColors here are in RAW color units, NOT pre-multiplied by 8.)
/// </summary>
internal static class Palettes
{
    public static int Inspect(IReadOnlyList<string> args)
    {
        var id = Program_ParseId(args[0]);
        switch (id >> 24)
        {
            case 0x0F:
                return InspectSet(id);
            case 0x04:
                return InspectPalette(id, args);
            default:
                Console.Error.WriteLine($"inspect-palette expects a Palette (0x04) or PaletteSet (0x0F); got 0x{id:X8}");
                return 1;
        }
    }

    private static int InspectPalette(uint id, IReadOnlyList<string> args)
    {
        if (!Dats.Portal.Contains(id))
        {
            Console.Error.WriteLine($"palette 0x{id:X8} not in client_portal.dat");
            return 1;
        }
        var pal = Dats.Portal.Get<DatPalette>(id);
        var colors = new List<uint>(pal.Colors); // ARGB
        Console.WriteLine($"Palette 0x{id:X8}: {colors.Count} colors (ARGB)");

        // Optional preview: "+sub <0x04 subId> <offset> <numColors>" overwrites a range, as
        // SubPalette application would (values in raw color units here).
        var subAt = IndexOf(args, "+sub");
        if (subAt >= 0 && subAt + 3 < args.Count)
        {
            var subId = Program_ParseId(args[subAt + 1]);
            if (!int.TryParse(args[subAt + 2], out var offset) || !int.TryParse(args[subAt + 3], out var num))
            {
                Console.Error.WriteLine("usage: +sub <0x04 id> <offset> <numColors> (offset/numColors are integers, raw color units)");
                return 1;
            }
            if (!Dats.Portal.Contains(subId))
            {
                Console.Error.WriteLine($"subpalette 0x{subId:X8} not in dat");
                return 1;
            }
            var sub = Dats.Portal.Get<DatPalette>(subId);
            int applied = 0;
            for (var i = 0; i < num; i++)
            {
                int dst = offset + i;
                if (dst < 0 || dst >= colors.Count || i >= sub.Colors.Count) break;
                colors[dst] = sub.Colors[i];
                applied++;
            }
            Console.WriteLine($"  + subpalette 0x{subId:X8}: overwrote {applied} colors at offset {offset}");
        }

        // Print a compact swatch table (index -> ARGB hex) so the ramp is eyeball-checkable.
        for (var i = 0; i < colors.Count; i++)
        {
            if (i % 8 == 0) Console.Write($"\n  [{i,3}] ");
            Console.Write($"{colors[i]:X8} ");
        }
        Console.WriteLine();
        return 0;
    }

    private static int InspectSet(uint id)
    {
        if (!Dats.Portal.Contains(id))
        {
            Console.Error.WriteLine($"paletteset 0x{id:X8} not in client_portal.dat");
            return 1;
        }
        var set = Dats.Portal.Get<PalSet>(id);
        Console.WriteLine($"PaletteSet 0x{id:X8}: {set.PaletteIds.Count} palettes");
        for (var i = 0; i < set.PaletteIds.Count; i++)
            Console.WriteLine($"  [{i,3}] 0x{set.PaletteIds[i]:X8}");
        Console.WriteLine("hue -> palette (PalSet::GetPaletteID):");
        foreach (var hue in new[] { 0.0, 0.25, 0.5, 0.75, 1.0 })
            Console.WriteLine($"  hue {hue:0.00} -> 0x{set.GetPaletteId(hue):X8}");
        return 0;
    }

    private static int IndexOf(IReadOnlyList<string> a, string s)
    {
        for (var i = 0; i < a.Count; i++) if (a[i] == s) return i;
        return -1;
    }

    // Local hex/decimal id parse (mirrors Program.ParseId, which is private there).
    private static uint Program_ParseId(string s) =>
        s.StartsWith("0x", StringComparison.OrdinalIgnoreCase)
            ? Convert.ToUInt32(s, 16)
            : uint.Parse(s);
}
