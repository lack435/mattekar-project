using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Export the icons the Character window draws beside its rows (#7662): each skill's icon from the skill table
/// (0x0E000004), and each attribute's and vital's from the enum id maps retail's character pages read (categories
/// 0x10000002 and 0x10000003, named by the master map 0x25000000). The icon pipeline (tools/icons, kind character)
/// remasters them. Generated locally from the player's DATs; never committed or shipped.
/// </summary>
internal static class CharacterIconsExport
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    private const uint MasterEnumMap = 0x25000000;
    private const uint AttributeCategory = 0x10000002;
    private const uint VitalCategory = 0x10000003;

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var skills = Dats.Portal.Get<DatSkillTable>(DatSkillTable.FileId).Skills
            .Where(pair => pair.Value.IconId >> 24 == 0x06)
            .OrderBy(pair => pair.Key)
            .Select(pair => Entry(pair.Key, pair.Value.Name, pair.Value.IconId))
            .ToList();
        var attributes = EnumIcons(AttributeCategory);
        var vitals = EnumIcons(VitalCategory);

        var path = Path.Combine(outDir, "character_icons.json");
        File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["schema"] = "mattekar.datpipe.character-icons.v1",
            ["generator"] = "datpipe",
            ["source"] = "client_portal.dat SkillTable 0x0E000004; EnumIDMap 0x25000000 categories 0x10000002, 0x10000003",
            ["skills"] = skills,
            ["attributes"] = attributes,
            ["vitals"] = vitals,
        }, Json));
        Console.WriteLine($"character icons: {skills.Count} skills, {attributes.Count} attributes, {vitals.Count} vitals -> {path}");
        return skills.Count > 0 && attributes.Count > 0 && vitals.Count > 0 ? 0 : 1;
    }

    private static Dictionary<string, object> Entry(uint id, string name, uint icon) =>
        new() { ["id"] = id, ["name"] = name, ["icon"] = icon };

    /// <summary>A category's enum -> icon entries, named by the category map's own names where it has them.</summary>
    private static List<Dictionary<string, object>> EnumIcons(uint category)
    {
        if (!Dats.Portal.Get<DatDidMapper>(MasterEnumMap).ClientEnumToID.TryGetValue(category, out var mapId) || mapId == 0)
            return new();
        var map = Dats.Portal.Get<DatDidMapper>(mapId);
        return map.ClientEnumToID
            .Where(pair => pair.Value >> 24 == 0x06)
            .OrderBy(pair => pair.Key)
            .Select(pair => Entry(pair.Key, map.ClientEnumToName.GetValueOrDefault(pair.Key, ""), pair.Value))
            .ToList();
    }
}
