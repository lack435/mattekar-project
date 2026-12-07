using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// ADR 0025 P1: exports the retail 0x20 SoundTable records to a stable JSON manifest.
///
/// Unreal never selects sounds from this file -- the client already does that at
/// runtime (its GetSound die-roll across a table's candidates). It is the coverage
/// denominator for ADR 0025 certification: every sound type a table can play, with
/// the priority/probability/volume the client resolves against.
///
/// Deterministic: sorted enumeration + SortedDictionary containers + 0x{id:X8} keys
/// + culture-invariant JSON, so the manifest reproduces byte-identically across runs.
/// </summary>
internal static class SoundTables
{
    private const byte SoundTableType = 0x20;
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);

        var tables = new SortedDictionary<string, object>(StringComparer.Ordinal);
        var ids = Dats.Portal.Ids
            .Where(k => (k >> 24) == SoundTableType)
            .OrderBy(k => k)
            .ToArray();

        var candidateCount = 0;
        foreach (var id in ids)
        {
            var table = Dats.Portal.Get<DatSoundTable>(id);

            var soundTypes = new SortedDictionary<string, object>(StringComparer.Ordinal);
            foreach (var (soundType, data) in table.Data.OrderBy(p => p.Key))
            {
                var candidates = data.Entries.Select(c => (object)new Dictionary<string, object>
                {
                    ["sound_id"] = HexId(c.SoundId),
                    ["priority"] = c.Priority,
                    ["probability"] = c.Probability,
                    ["volume"] = c.Volume,
                }).ToList();
                candidateCount += candidates.Count;

                soundTypes[TypeKey(soundType)] = new Dictionary<string, object>
                {
                    ["sound_type"] = soundType,
                    ["sound_type_name"] = SoundTypeName(soundType),
                    ["candidates"] = candidates,
                };
            }

            tables[HexId(id)] = new Dictionary<string, object>
            {
                ["table_id"] = HexId(id),
                ["sound_type_count"] = soundTypes.Count,
                ["sound_types"] = soundTypes,
            };
        }

        var document = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["schema_version"] = 1,
            ["source"] = "client_portal.dat 0x20 SoundTable records",
            ["table_count"] = tables.Count,
            ["candidate_count"] = candidateCount,
            ["tables"] = tables,
        };

        var path = Path.Combine(outDir, "sound_tables.json");
        File.WriteAllText(path, JsonSerializer.Serialize(document, Json));
        Console.WriteLine($"sound tables: {tables.Count} tables, {candidateCount} candidates -> {path}");
        return 0;
    }

    // Sound-type keys are retail SoundType values (not DIDs). Format as 8-hex for
    // stable ordinal sorting, matching the DID-key convention used elsewhere.
    private static string TypeKey(uint soundType) => $"0x{soundType:X8}";

    private static string SoundTypeName(uint soundType)
    {
        // The client's name (SoundTypes, retail SoundType); an unnamed value is "Unknown_<n>".
        return SoundTypes.Name(soundType) ?? $"Unknown_{soundType}";
    }

    private static string HexId(uint id) => $"0x{id:X8}";
}
