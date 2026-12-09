using System.Globalization;
using System.IO;
using System.Text.Json;

namespace ACSetupWizard;

internal sealed record WorldSetManifest(string Id, string SourceIdentity, bool Compatible,
    IReadOnlyList<ReleaseFile> Files)
{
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
        return new WorldSetManifest(id!, source!, minimum <= RuntimeAbi && RuntimeAbi <= maximum, files);
    }
}
