using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace ACSetupWizard;

/// <summary>
/// Caches <c>datpipe map-terrain-identity</c> results keyed on the SHA-256 digests of the
/// slot's committed <c>terrain_world.bin</c> and <c>terrain_control.bin</c> files.
///
/// Verifies the slot's <c>active.json</c> (<c>MattekarActivePackV1</c> checksum) and binds it
/// to the raw bytes of <c>install.json</c> via <c>install_record_sha256</c> and
/// <c>local_content_id</c>. Trusts that the verified committed slot matches the current DATs
/// (guarded by <c>sources.json</c> DAT/overlay stamps) and that <c>MapSourceIdentity</c> v1
/// normalization matches those exported terrain binaries. Setup repair
/// (<paramref name="bypassCache"/> = true) always recomputes directly.
/// </summary>
internal static class MapTerrainIdentityCache
{
    private const string CacheDirectoryName = "map-terrain-identity";
    private const string CacheSchema = "mattekar.map-terrain-identity-cache.v1";
    private const string ActiveSchema = "mattekar.rendition-active.v1";
    private const string ActiveChecksumDomain = "MattekarActivePackV1";
    private const int MaximumCacheBytes = 64 * 1024;
    private const int MaximumRecordBytes = 1 << 20;
    private const string TerrainWorldRelativeName = "AcAssets/terrain_world.bin";
    private const string TerrainControlRelativeName = "AcAssets/terrain_control.bin";

    private sealed record CacheEntry(
        [property: JsonPropertyName("schema")] string Schema,
        [property: JsonPropertyName("terrainWorldSha256")] string TerrainWorldSha256,
        [property: JsonPropertyName("terrainControlSha256")] string TerrainControlSha256,
        [property: JsonPropertyName("terrain")] string Terrain,
        [property: JsonPropertyName("control")] string Control);

    internal static async Task<(string Terrain, string Control)> GetOrComputeAsync(
        string toolsDirectory, string gameDirectory, string cacheDirectory,
        string datDirectory, string? overlayDirectory, bool bypassCache,
        Func<CancellationToken, Task<(string Terrain, string Control)>> compute,
        Action<string> log, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        (string TerrainWorld, string TerrainControl)? keyBefore =
            TryReadSlotTerrainDigests(toolsDirectory, gameDirectory, datDirectory, overlayDirectory);
        string? cachePath = keyBefore is { } before
            ? EntryPath(cacheDirectory, before.TerrainWorld, before.TerrainControl)
            : null;
        if (!bypassCache && keyBefore is { } lookup && cachePath is not null
            && TryRead(cachePath, lookup.TerrainWorld, lookup.TerrainControl, log) is { } cached)
        {
            log("[wizard] map: reused cached terrain identity for verified terrain files");
            return cached;
        }

        (string Terrain, string Control) observed = await compute(ct);

        if (keyBefore is { } expected && cachePath is not null)
        {
            (string TerrainWorld, string TerrainControl)? keyAfter =
                TryReadSlotTerrainDigests(toolsDirectory, gameDirectory, datDirectory, overlayDirectory);
            if (keyAfter == expected)
            {
                CacheEntry entry = new(
                    CacheSchema, expected.TerrainWorld, expected.TerrainControl,
                    observed.Terrain, observed.Control);
                byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(entry);
                if (!CacheAccess.TryWriteFile(cachePath, bytes, out string? error))
                {
                    log($"[wizard] map: could not cache terrain identity: {error}");
                }
            }
        }
        return observed;
    }

    internal static (string TerrainWorld, string TerrainControl)? TryReadSlotTerrainDigests(
        string toolsDirectory, string gameDirectory, string datDirectory, string? overlayDirectory)
    {
        string? slotKey = DatFolderSlots.PreparedSlotKey(toolsDirectory, datDirectory, overlayDirectory);
        if (slotKey is null)
        {
            return null;
        }
        try
        {
            string localRoot = Path.Combine(gameDirectory, "Mattekar", "Content", "Mattekar", "Rendition", "Local");
            string slotRoot = Path.Combine(localRoot, slotKey);
            string activePath = Path.Combine(slotRoot, "active.json");
            MapArtifactDownloader.EnsureNoReparsePoints(gameDirectory, activePath);
            if (!File.Exists(activePath) || new FileInfo(activePath).Length > MaximumRecordBytes)
            {
                return null;
            }
            using JsonDocument active = JsonDocument.Parse(File.ReadAllBytes(activePath));
            if (!TryVerifyActivePointer(active.RootElement, out string contentId, out string packId,
                    out ulong commitGeneration, out string recordRel, out string expectedRecordSha256))
            {
                return null;
            }
            string recordPath = Path.GetFullPath(Path.Combine(slotRoot, recordRel.Replace('/', Path.DirectorySeparatorChar)));
            string normalizedSlotRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(slotRoot)) + Path.DirectorySeparatorChar;
            if (!recordPath.StartsWith(normalizedSlotRoot, StringComparison.OrdinalIgnoreCase))
            {
                return null;
            }
            MapArtifactDownloader.EnsureNoReparsePoints(slotRoot, recordPath);
            if (!File.Exists(recordPath) || new FileInfo(recordPath).Length > MaximumRecordBytes)
            {
                return null;
            }
            byte[] recordBytes = File.ReadAllBytes(recordPath);
            if (!string.Equals(Convert.ToHexStringLower(SHA256.HashData(recordBytes)),
                    expectedRecordSha256, StringComparison.Ordinal))
            {
                return null;
            }
            using JsonDocument record = JsonDocument.Parse(recordBytes);
            // ADR 0028 v1 active.validate contract (tools/rendition/active_record_v1.py):
            // state == 1 (COMPLETE), local_content_id == content_id, commit_generation == commit_generation,
            // local_pack_id == pack_id, and SHA256(install.json) == install_record_sha256.
            if (!record.RootElement.TryGetProperty("state", out JsonElement stateElement)
                || stateElement.ValueKind != JsonValueKind.Number
                || !stateElement.TryGetInt32(out int state) || state != 1
                || !record.RootElement.TryGetProperty("local_content_id", out JsonElement localContentIdElement)
                || !string.Equals(localContentIdElement.GetString(), contentId, StringComparison.Ordinal)
                || !record.RootElement.TryGetProperty("commit_generation", out JsonElement recordGenElement)
                || recordGenElement.ValueKind != JsonValueKind.Number
                || !recordGenElement.TryGetUInt64(out ulong recordGen) || recordGen != commitGeneration
                || !record.RootElement.TryGetProperty("local_pack_id", out JsonElement recordPackIdElement)
                || !string.Equals(recordPackIdElement.GetString(), packId, StringComparison.Ordinal)
                || !record.RootElement.TryGetProperty("loose", out JsonElement looseElement)
                || looseElement.ValueKind != JsonValueKind.Array)
            {
                return null;
            }
            string? terrainWorld = null;
            string? terrainControl = null;
            foreach (JsonElement row in looseElement.EnumerateArray())
            {
                if (!row.TryGetProperty("name", out JsonElement nameElement)
                    || !row.TryGetProperty("sha256", out JsonElement shaElement))
                {
                    continue;
                }
                string? name = nameElement.GetString();
                string? sha = shaElement.GetString();
                if (!MapSourceIdentityProcess.IsSha256(sha))
                {
                    continue;
                }
                if (name == TerrainWorldRelativeName)
                {
                    terrainWorld = sha;
                }
                else if (name == TerrainControlRelativeName)
                {
                    terrainControl = sha;
                }
            }
            return terrainWorld is not null && terrainControl is not null
                ? (terrainWorld, terrainControl)
                : null;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException
                                      or KeyNotFoundException or InvalidOperationException or ArgumentException)
        {
            return null;
        }
    }

    private static bool TryVerifyActivePointer(
        JsonElement root, out string contentId, out string packId, out ulong commitGeneration,
        out string installRecordPath, out string installRecordSha256)
    {
        contentId = "";
        packId = "";
        commitGeneration = 0;
        installRecordPath = "";
        installRecordSha256 = "";
        if (root.ValueKind != JsonValueKind.Object
            || !TryGetString(root, "schema", out string schema) || schema != ActiveSchema
            || !root.TryGetProperty("record_version", out JsonElement versionElement)
            || versionElement.ValueKind != JsonValueKind.Number
            || !versionElement.TryGetUInt32(out uint recordVersion) || recordVersion != 1
            || !root.TryGetProperty("commit_generation", out JsonElement generationElement)
            || generationElement.ValueKind != JsonValueKind.Number
            || !generationElement.TryGetUInt64(out commitGeneration) || commitGeneration == 0
            || !TryGetString(root, "pack_id", out packId) || !IsNonEmptyAscii(packId)
            || !TryGetString(root, "content_id", out contentId) || !MapSourceIdentityProcess.IsSha256(contentId)
            || !TryGetString(root, "set_relative_path", out string setPath) || setPath != $"Sets/{contentId}"
            || !TryGetString(root, "install_record_path", out installRecordPath)
            || installRecordPath != $"Sets/{contentId}/install.json"
            || !TryGetString(root, "install_record_sha256", out installRecordSha256)
            || !MapSourceIdentityProcess.IsSha256(installRecordSha256)
            || !TryGetString(root, "active_checksum", out string activeChecksum)
            || !MapSourceIdentityProcess.IsSha256(activeChecksum))
        {
            return false;
        }
        bool hasPrevious = false;
        byte[] previousIdBytes = new byte[32];
        ulong previousGeneration = 0;
        if (!root.TryGetProperty("previous_content_id", out JsonElement prevIdElement)
            || !root.TryGetProperty("previous_generation", out JsonElement prevGenElement))
        {
            return false;
        }
        if (prevIdElement.ValueKind != JsonValueKind.Null || prevGenElement.ValueKind != JsonValueKind.Null)
        {
            if (prevIdElement.ValueKind != JsonValueKind.String
                || prevGenElement.ValueKind != JsonValueKind.Number
                || prevIdElement.GetString() is not string prevId
                || !MapSourceIdentityProcess.IsSha256(prevId)
                || prevId == contentId
                || !prevGenElement.TryGetUInt64(out previousGeneration)
                || previousGeneration >= commitGeneration)
            {
                return false;
            }
            hasPrevious = true;
            previousIdBytes = Convert.FromHexString(prevId);
        }
        string computed = ComputeActiveChecksum(
            recordVersion, commitGeneration, setPath, packId, contentId,
            installRecordPath, installRecordSha256, hasPrevious, previousIdBytes, previousGeneration);
        return string.Equals(computed, activeChecksum, StringComparison.Ordinal);
    }

    internal static string ComputeActiveChecksum(
        uint recordVersion, ulong commitGeneration, string setRelativePath, string packId,
        string contentId, string installRecordPath, string installRecordSha256,
        bool hasPrevious, byte[] previousIdBytes, ulong previousGeneration)
    {
        byte[] versionField = new byte[4];
        BinaryPrimitives.WriteUInt32LittleEndian(versionField, recordVersion);
        byte[] generationField = new byte[8];
        BinaryPrimitives.WriteUInt64LittleEndian(generationField, commitGeneration);
        byte[] setPathField = LengthPrefixedAscii(setRelativePath);
        byte[] installPathField = LengthPrefixedAscii(installRecordPath);
        byte[] previousField = new byte[1 + 32 + 8];
        previousField[0] = hasPrevious ? (byte)1 : (byte)0;
        Buffer.BlockCopy(previousIdBytes, 0, previousField, 1, 32);
        BinaryPrimitives.WriteUInt64LittleEndian(previousField.AsSpan(33, 8), previousGeneration);

        byte[][] fields =
        [
            Encoding.ASCII.GetBytes(ActiveSchema),
            versionField,
            generationField,
            setPathField,
            Encoding.ASCII.GetBytes(packId),
            Convert.FromHexString(contentId),
            installPathField,
            Convert.FromHexString(installRecordSha256),
            previousField,
        ];

        using IncrementalHash sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        sha.AppendData(Encoding.ASCII.GetBytes(ActiveChecksumDomain));
        sha.AppendData([0]);
        byte[] countBytes = new byte[4];
        BinaryPrimitives.WriteUInt32LittleEndian(countBytes, (uint)fields.Length);
        sha.AppendData(countBytes);
        byte[] lengthBytes = new byte[4];
        foreach (byte[] field in fields)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(lengthBytes, (uint)field.Length);
            sha.AppendData(lengthBytes);
            sha.AppendData(field);
        }
        return Convert.ToHexStringLower(sha.GetHashAndReset());
    }

    private static byte[] LengthPrefixedAscii(string value)
    {
        byte[] payload = Encoding.ASCII.GetBytes(value);
        byte[] result = new byte[4 + payload.Length];
        BinaryPrimitives.WriteUInt32LittleEndian(result, (uint)payload.Length);
        Buffer.BlockCopy(payload, 0, result, 4, payload.Length);
        return result;
    }

    private static bool TryGetString(JsonElement root, string name, out string value)
    {
        value = "";
        if (!root.TryGetProperty(name, out JsonElement element) || element.ValueKind != JsonValueKind.String)
        {
            return false;
        }
        value = element.GetString() ?? "";
        return true;
    }

    private static bool IsNonEmptyAscii(string value)
    {
        if (value.Length == 0)
        {
            return false;
        }
        foreach (char c in value)
        {
            if (c > 0x7F)
            {
                return false;
            }
        }
        return true;
    }

    private static string EntryPath(string cacheDirectory, string terrainWorldSha256, string terrainControlSha256)
    {
        string keyHash = Convert.ToHexStringLower(
            SHA256.HashData(Encoding.ASCII.GetBytes($"{terrainWorldSha256}:{terrainControlSha256}")));
        return Path.Combine(cacheDirectory, CacheDirectoryName, $"{keyHash[..24]}.json");
    }

    private static (string Terrain, string Control)? TryRead(
        string path, string terrainWorldSha256, string terrainControlSha256, Action<string> log)
    {
        try
        {
            using FileStream stream = File.OpenRead(path);
            if (stream.Length > MaximumCacheBytes)
            {
                return null;
            }
            CacheEntry? entry = JsonSerializer.Deserialize<CacheEntry>(stream);
            if (entry is null
                || entry.Schema != CacheSchema
                || entry.TerrainWorldSha256 != terrainWorldSha256
                || entry.TerrainControlSha256 != terrainControlSha256
                || !MapSourceIdentityProcess.IsSha256(entry.Terrain)
                || !MapSourceIdentityProcess.IsSha256(entry.Control))
            {
                return null;
            }
            return (entry.Terrain, entry.Control);
        }
        catch (Exception error) when (CacheAccess.IsAccessDenied(error))
        {
            log($"[wizard] map: cached terrain identity cannot be read ({error.Message}); rebuilding it");
            CacheAccess.SetAsideFile(path);
            return null;
        }
        catch (Exception error) when (error is IOException or JsonException)
        {
            return null;
        }
    }
}
