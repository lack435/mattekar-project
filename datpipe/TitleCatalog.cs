using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>Exports retail-native character-title ids and localized display strings.</summary>
internal static class TitleCatalog
{
    private static string NormalizeRetailText(string value)
    {
        const string keepSpaces = "{{keepspaces}}";
        if (value.StartsWith(keepSpaces, StringComparison.Ordinal))
            value = value[keepSpaces.Length..];
        var result = new System.Text.StringBuilder(value.Length);
        for (var index = 0; index < value.Length; ++index)
        {
            if (value[index] == '\\' && index + 1 < value.Length)
                ++index;
            result.Append(value[index]);
        }
        return result.ToString();
    }

    /// <summary>DAT-independent checks of the retail markup normalizer.</summary>
    public static int SelfTest()
    {
        Require(NormalizeRetailText("Cuddly Kitten >^..^<") == "Cuddly Kitten >^..^<",
            "plain text passes through");
        Require(NormalizeRetailText("\\$imiu\\$") == "$imiu$", "backslash escapes are removed");
        Require(NormalizeRetailText("a\\\\b") == "a\\b", "an escaped backslash survives once");
        Require(NormalizeRetailText("trailing\\") == "trailing\\", "a trailing backslash is kept");
        Require(NormalizeRetailText("{{keepspaces}}Lore Master  Quiz Night") == "Lore Master  Quiz Night",
            "the keepspaces marker is dropped and the spacing kept");
        Require(NormalizeRetailText("Quiz {{keepspaces}}") == "Quiz {{keepspaces}}",
            "only a leading keepspaces marker is markup");
        Console.WriteLine("title-catalog-self-test: ok");
        return 0;
    }

    private static void Require(bool condition, string label)
    {
        if (!condition)
            throw new InvalidDataException($"title catalog self-test failed: {label}");
    }

    public static int Export(string outDir)
    {
        const uint mapperId = 0x22000041u;
        const uint stringTableId = 0x2300000Eu;
        var mapper = Dats.Portal.Get<DatEnumMapper>(mapperId);
        var strings = Dats.Language!.Get<DatStringTable>(stringTableId)
            .StringTableData.ToDictionary(row => row.Id);
        var titles = new List<object>();
        foreach (var pair in mapper.IdToStringMap.OrderBy(pair => pair.Key))
        {
            // Retail's id 0 is a presentation sentinel ("Unknown"), never an
            // earnable CharacterTitleTable entry or a selectable display title.
            if (pair.Key == 0u)
                continue;
            var hash = DatSpellTable.Hash(pair.Value);
            if (!strings.TryGetValue(hash, out var row) || row.Strings.Count == 0 ||
                string.IsNullOrWhiteSpace(row.Strings[0]))
            {
                if (pair.Value.EndsWith("NullTitle", StringComparison.Ordinal))
                    continue;
                Console.Error.WriteLine($"title 0x{pair.Key:X8} ({pair.Value}) has no localized string");
                return 1;
            }
            titles.Add(new { id = pair.Key, name = NormalizeRetailText(row.Strings[0]) });
        }
        if (titles.Count == 0)
        {
            Console.Error.WriteLine("retail title catalog was empty");
            return 1;
        }
        Directory.CreateDirectory(outDir);
        var path = Path.Combine(outDir, "title_catalog_v1.json");
        var document = new
        {
            schema = "mattekar.character.titles.v1",
            source_mapper = $"0x{mapperId:X8}",
            source_strings = $"0x{stringTableId:X8}",
            titles,
        };
        File.WriteAllText(path, JsonSerializer.Serialize(document, new JsonSerializerOptions
        {
            WriteIndented = true,
        }) + System.Environment.NewLine);
        Console.WriteLine($"export-title-catalog: {titles.Count} titles -> {path}");
        return 0;
    }
}
