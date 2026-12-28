using System.Buffers.Binary;
using System.Globalization;
using System.IO;
using System.Text.Json;

namespace ACSetupWizard;

/// <param name="PatchedSource">The DATs a server's patches apply to; null for a set of whole DATs.</param>
internal sealed record WorldSetManifest(string Id, string SourceIdentity, bool Compatible, string? PatchedSource,
    IReadOnlyList<ReleaseFile> Files)
{
    /// <summary>The game may fall back to this set beside a source's own set: that one is missing or unusable, or
    /// patches other DATs, which the game then refuses.</summary>
    internal bool CanStandInBeside(WorldSetManifest? own) => Compatible && PatchedSource is not null
        && (own is not { Compatible: true } || (own.PatchedSource is not null && own.PatchedSource != PatchedSource));

    internal const string Schema = "mattekar.world-set.v1";
    internal const string FileName = "world-set.json";
    private const int RuntimeAbi = 1;
    private static readonly string[] RequiredTiers =
        ["BiomeCoverage", "BiomeFamilyDressing", "BiomeGroundFields", "BiomeTownWear"];

    internal static bool IsSourceIdentity(string? value)
    {
        string[]? parts = value?.Split('-');
        return parts is { Length: 3 } && parts[0] != "0" && parts[1] != "0"
            && parts.All(part => uint.TryParse(part, NumberStyles.None, CultureInfo.InvariantCulture, out uint iteration)
                && iteration.ToString(CultureInfo.InvariantCulture) == part);
    }

    // Empty when the member is damaged: the game refuses such a set, and it matches no other one.
    private static string ReadPatchedSource(JsonElement overlay) => overlay.ValueKind == JsonValueKind.Object
        && overlay.TryGetProperty("base_source_identity", out JsonElement source)
        && source.ValueKind == JsonValueKind.String
        && overlay.TryGetProperty("land_records", out JsonElement records) && records.ValueKind == JsonValueKind.String
        && records.TryGetBytesFromBase64(out byte[]? list) && IsRecordList(list) ? source.GetString()! : "";

    // "MKOP", version 1, then for each of three DAT files a count and that many ids with their SHA-256.
    private static bool IsRecordList(ReadOnlySpan<byte> list)
    {
        if (!list.StartsWith("MKOP\x01\0\0\0"u8))
        {
            return false;
        }
        list = list[8..];
        for (int file = 0; file < 3; ++file)
        {
            if (list.Length < 4 || BinaryPrimitives.ReadUInt32LittleEndian(list) > (list.Length - 4) / 36)
            {
                return false;
            }
            list = list[(4 + 36 * (int)BinaryPrimitives.ReadUInt32LittleEndian(list))..];
        }
        return list.IsEmpty;
    }

    internal static WorldSetManifest Read(byte[] bytes)
    {
        using JsonDocument document = JsonDocument.Parse(bytes);
        JsonElement root = document.RootElement;
        string? id = root.GetProperty("set_id").GetString();
        string? source = root.GetProperty("source_identity").GetString();
        int minimum = root.GetProperty("runtime_min").GetInt32();
        int maximum = root.GetProperty("runtime_max").GetInt32();
        if (root.GetProperty("schema").GetString() != Schema || !PlayerRelease.IsSha256(id)
            || !IsSourceIdentity(source) || minimum < 1 || maximum < minimum)
        {
            throw new InvalidDataException("world-set manifest is malformed");
        }

        var files = new List<ReleaseFile>();
        var tiers = new HashSet<string>(StringComparer.Ordinal);
        foreach (JsonProperty property in root.GetProperty("tiers").EnumerateObject())
        {
            string tier = property.Name;
            JsonElement index = property.Value;
            if ((!RequiredTiers.Contains(tier) && tier != "MeshRepCache") || !tiers.Add(tier)
                || index.GetProperty("directory").GetString() != tier)
            {
                throw new InvalidDataException("world set has an unexpected tier");
            }
            JsonElement rows = index.GetProperty("entries");
            if (rows.GetArrayLength() == 0)
            {
                throw new InvalidDataException($"world set has an empty {tier} tier");
            }
            foreach (JsonElement row in rows.EnumerateArray())
            {
                string? name = row.GetProperty("name").GetString();
                string? hash = row.GetProperty("sha256").GetString();
                long size = row.GetProperty("bytes").GetInt64();
                if (string.IsNullOrEmpty(name) || name.Contains('/') || !PlayerRelease.IsSha256(hash)
                    || size <= 0 || size > int.MaxValue)
                {
                    throw new InvalidDataException($"world set has an invalid {tier} file");
                }
                files.Add(new ReleaseFile($"{tier}/{name}", size, hash!, false, size));
            }
        }
        if (!RequiredTiers.All(tiers.Contains))
        {
            throw new InvalidDataException("world set is missing a required biome tier");
        }
        PlayerRelease.CheckReleasePaths(files.Select(file => file.Path));
        return new WorldSetManifest(id!, source!, minimum <= RuntimeAbi && RuntimeAbi <= maximum,
            root.TryGetProperty("overlay", out JsonElement overlay) ? ReadPatchedSource(overlay) : null, files);
    }
}
