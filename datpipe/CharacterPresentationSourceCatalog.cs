using System.Security.Cryptography;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Exact retail record-id catalog used to compare ADR 0032 source records with
/// generated and imported presentation manifests. The larger raw-byte identity
/// remains owned by CharacterPresentationInventory.
/// </summary>
internal static class CharacterPresentationSourceCatalog
{
    private const string Schema = "mattekar.character-presentation-source-catalog.v1";

    public static int Export(string outDir)
    {
        SortedDictionary<string, object> inventory = CharacterPresentationInventory.Compute();
        var domains = new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["animation"] = CharacterPresentationInventory.RecordIds(0x03).Select(HexId).ToArray(),
            ["motion-table"] = CharacterPresentationInventory.RecordIds(0x09).Select(HexId).ToArray(),
            ["physics-script"] = CharacterPresentationInventory.RecordIds(0x33).Select(HexId).ToArray(),
            ["setup"] = CharacterPresentationInventory.RecordIds(0x02).Select(HexId).ToArray(),
        };
        var report = new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["domains"] = domains,
            ["normalization"] = "ascending uint32 record id encoded as uppercase 0xXXXXXXXX",
            ["schema"] = Schema,
            ["source_identity_sha256"] = inventory["source_identity_sha256"],
            ["source_report_identity_sha256"] = inventory["report_identity_sha256"],
        };
        report["report_identity_sha256"] = Convert.ToHexString(
            SHA256.HashData(CharacterPresentationInventory.CanonicalJsonBytes(report)))
            .ToLowerInvariant();

        Directory.CreateDirectory(outDir);
        string path = Path.Combine(outDir, "source_catalog_v1.json");
        CharacterPresentationInventory.WriteJsonAtomic(path, report);
        Console.WriteLine(
            $"export-character-presentation-source-catalog: source={report["source_identity_sha256"]} -> {path}");
        return 0;
    }

    private static string HexId(uint id) => $"0x{id:X8}";
}
