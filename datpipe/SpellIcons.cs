using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Export the unique 0x06 texture DIDs referenced by the retail spell table and
/// write a deterministic DID -> source-image manifest for the UE import pass.
/// </summary>
internal static class SpellIcons
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var spells = Dats.Portal.Get<DatSpellTable>(DatSpellTable.FileId).Spells.OrderBy(pair => pair.Key).ToList();
        var iconIds = new SortedSet<uint>();
        var spellMap = new SortedDictionary<string, string>();
        var unsupportedSpellCount = 0;

        foreach (var (spellId, spell) in spells)
        {
            if ((spell.Icon >> 24) != 0x06)
            {
                unsupportedSpellCount++;
                continue;
            }
            iconIds.Add(spell.Icon);
            spellMap[$"0x{spellId:X8}"] = $"0x{spell.Icon:X8}";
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
                Console.Error.WriteLine($"  spell icon 0x{iconId:X8}: {ex.Message}");
            }
        }

        var path = Path.Combine(outDir, "spell_icons.json");
        File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["schema"] = "mattekar.datpipe.spell-icons.v1",
            ["generator"] = "datpipe",
            ["source"] = "client_portal.dat SpellTable 0x0E00000E",
            ["spell_count"] = spells.Count,
            ["supported_spell_count"] = spellMap.Count,
            ["unsupported_spell_count"] = unsupportedSpellCount,
            ["unique_icon_count"] = icons.Count,
            ["failed_icon_count"] = failed.Count,
            ["failed_icons"] = failed,
            ["icons"] = icons,
            ["spells"] = spellMap,
        }, Json));

        Console.WriteLine($"spell icons: {icons.Count}/{iconIds.Count} unique textures for " +
                          $"{spellMap.Count}/{spells.Count} spells -> {path}");
        if (failed.Count > 0)
            Console.Error.WriteLine($"spell icons: failed to decode {failed.Count}: {string.Join(", ", failed)}");
        return failed.Count == 0 && unsupportedSpellCount == 0 &&
               spellMap.Count == spells.Count && icons.Count > 0 ? 0 : 1;
    }
}
