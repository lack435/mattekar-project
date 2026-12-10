using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Export the icon each ClothingTable gives each palette template (its ClothingSubPalEffects[template].Icon) as
/// plain JSON. A looted or dyed item takes a palette template from its clothing table, and the client shows that
/// template's icon, not the weenie's default one (#3992), so the icon pipeline (tools/icons) counts these as icons
/// of the item. Generated locally from the player's DATs; never committed or shipped.
/// </summary>
internal static class ClothingIconsExport
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var tables = new List<Dictionary<string, object>>();
        var icons = new HashSet<uint>();
        foreach (var id in Dats.Portal.Ids.Where(key => key >> 24 == 0x10))
        {
            var table = Dats.Portal.Read<DatClothingTable>(id);
            var templates = table.ClothingSubPalEffects
                .Where(pair => pair.Value.Icon >> 24 == 0x06)
                .OrderBy(pair => pair.Key)
                .Select(pair => new Dictionary<string, object> { ["template"] = pair.Key, ["icon"] = pair.Value.Icon })
                .ToList();
            if (templates.Count == 0)
                continue;
            icons.UnionWith(table.ClothingSubPalEffects.Values.Select(effect => effect.Icon).Where(icon => icon >> 24 == 0x06));
            tables.Add(new Dictionary<string, object> { ["clothing_base"] = id, ["templates"] = templates });
        }

        var path = Path.Combine(outDir, "clothing_icons.json");
        File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["schema"] = "mattekar.datpipe.clothing-icons.v1",
            ["generator"] = "datpipe",
            ["source"] = "client_portal.dat ClothingTable 0x10 ClothingSubPalEffects",
            ["table_count"] = tables.Count,
            ["icon_count"] = icons.Count,
            ["tables"] = tables,
        }, Json));
        Console.WriteLine($"clothing icons: {tables.Count} tables, {icons.Count} distinct icons -> {path}");
        return tables.Count > 0 ? 0 : 1;
    }
}
