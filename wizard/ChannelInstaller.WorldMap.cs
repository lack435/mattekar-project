using System.Collections.Concurrent;
using System.IO;
using System.Text.Json;

namespace ACSetupWizard;

internal sealed record WorldMapManifest(
    string SourceIdentity, string FullSourceSha256, string TerrainSha256, string ControlSha256,
    int Format, ReleaseFile Pack, ReleaseFile Identity, ReleaseFile? Poi)
{
    internal const string FileName = "world-map.json";
    internal const string PoiName = "server-pois.json";

    internal static WorldMapManifest Read(byte[] bytes, string sourceIdentity)
    {
        if (bytes.Length > 4096)
        {
            throw new InvalidDataException("server map manifest exceeds 4 KiB");
        }
        using JsonDocument document = JsonDocument.Parse(bytes);
        JsonElement root = document.RootElement;
        if (root.GetProperty("schema").GetString() != "mattekar.world-map-component.v1"
            || root.GetProperty("source_identity").GetString() != sourceIdentity
            || !WorldSetManifest.IsSourceIdentity(sourceIdentity))
        {
            throw new InvalidDataException("server map manifest has the wrong DAT iterations");
        }
        int format = root.GetProperty("map_format").GetInt32();
        if (format is < MapArtifactDownloader.MinimumCompiledMapFormat or > MapArtifactDownloader.MaximumCompiledMapFormat)
        {
            throw new InvalidDataException("server map is incompatible with this release");
        }
        return new WorldMapManifest(sourceIdentity, ReadDigest(root, "full_source_sha256"),
            ReadDigest(root, "terrain_sha256"), ReadDigest(root, "control_sha256"), format,
            ReadFile(root.GetProperty("pack"), MapArtifactDownloader.PackFileName, MapArtifactDownloader.MaximumPackBytes),
            ReadFile(root.GetProperty("identity"), MapArtifactDownloader.IdentityFileName, MapArtifactDownloader.MaximumIdentityBytes),
            root.TryGetProperty("poi", out JsonElement poi) ? ReadFile(poi, PoiName, 5 << 20) : null);
    }

    private static ReleaseFile ReadFile(JsonElement row, string name, long maximum)
    {
        long size = row.GetProperty("bytes").GetInt64();
        if (size <= 0 || size > maximum)
        {
            throw new InvalidDataException($"server map {name} exceeds its size bounds");
        }
        return new ReleaseFile(name, size, ReadDigest(row, "sha256"), false, size);
    }

    private static string ReadDigest(JsonElement root, string name)
    {
        string? digest = root.GetProperty(name).GetString();
        return PlayerRelease.IsSha256(digest) ? digest!
            : throw new InvalidDataException($"server map manifest has an invalid {name}");
    }
}

public sealed partial class ChannelInstaller
{
    internal const string RetailWorldSource = "2072-982-994";

    internal static string WorldMapRoot(string gameDirectory, string sourceIdentity) =>
        Path.Combine(gameDirectory, "world-maps", sourceIdentity);

    private static IEnumerable<ReleaseFile> WorldMapFiles(WorldMapManifest manifest)
    {
        yield return manifest.Pack;
        yield return manifest.Identity;
        if (manifest.Poi is ReleaseFile poi)
        {
            yield return poi;
        }
    }

    internal async Task StageWorldMapAsync(Uri releaseBase, WorldComponentEntry entry, string gameDirectory,
        string? previousGame, (string Terrain, string Control) terrain, IMapPairValidator validator, CancellationToken ct)
    {
        byte[] bytes = await FetchWorldComponentManifestAsync(releaseBase, entry, ct);
        WorldMapManifest manifest = WorldMapManifest.Read(bytes, entry.SourceIdentity);
        if (manifest.TerrainSha256 != terrain.Terrain || manifest.ControlSha256 != terrain.Control)
        {
            throw new InvalidDataException("server map does not match the installed terrain and roads");
        }
        InstallSeed? seed = TryReadInstalledMap(gameDirectory, entry.SourceIdentity)?.Seed;
        if (seed is null && previousGame is not null)
        {
            seed = TryReadInstalledMap(previousGame, entry.SourceIdentity)?.Seed;
        }
        await InstallWorldMapAsync(releaseBase, gameDirectory, entry.ManifestSha256, bytes, manifest, seed, validator, ct);
    }

    private sealed record InstalledMap(string Digest, byte[] Bytes, WorldMapManifest Manifest, InstallSeed Seed);

    private static InstalledMap? TryReadInstalledMap(string gameDirectory, string sourceIdentity)
    {
        try
        {
            string root = WorldMapRoot(gameDirectory, sourceIdentity);
            string pointer = Path.Combine(root, "active.json");
            MapArtifactDownloader.EnsureNoReparsePoints(gameDirectory, pointer);
            if (new FileInfo(pointer).Length > 1024)
            {
                return null;
            }
            using JsonDocument active = JsonDocument.Parse(File.ReadAllBytes(pointer));
            string? digest = active.RootElement.GetProperty("manifest_sha256").GetString();
            if (!PlayerRelease.IsSha256(digest))
            {
                return null;
            }
            string directory = Path.Combine(root, digest!);
            string path = Path.Combine(directory, WorldMapManifest.FileName);
            MapArtifactDownloader.EnsureNoReparsePoints(gameDirectory, path);
            if (new FileInfo(path).Length > 4096)
            {
                return null;
            }
            byte[] bytes = File.ReadAllBytes(path);
            if (PlayerRelease.Sha256Hex(bytes) != digest)
            {
                return null;
            }
            WorldMapManifest manifest = WorldMapManifest.Read(bytes, sourceIdentity);
            var byHash = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (ReleaseFile file in WorldMapFiles(manifest))
            {
                byHash.TryAdd(file.Sha256, Path.Combine(directory, file.Path));
            }
            return new InstalledMap(digest!, bytes, manifest, new InstallSeed(digest!, directory, "", byHash));
        }
        catch (Exception error) when (IsWorldComponentFailure(error))
        {
            return null;
        }
    }

    internal static bool HasInstalledWorldMap(string gameDirectory, string? previousGame, string sourceIdentity) =>
        TryReadInstalledMap(gameDirectory, sourceIdentity) is not null
        || (previousGame is not null && TryReadInstalledMap(previousGame, sourceIdentity) is not null);

    internal async Task<bool> RetainWorldMapAsync(Uri releaseBase, string gameDirectory, string? previousGame,
        string sourceIdentity, Func<Task<(string Terrain, string Control)>> observeTerrain,
        IMapPairValidator validator, CancellationToken ct)
    {
        InstalledMap? current = TryReadInstalledMap(gameDirectory, sourceIdentity);
        InstalledMap? previous = previousGame is null ? null : TryReadInstalledMap(previousGame, sourceIdentity);
        if (current is null && previous is null)
        {
            return false;
        }

        var terrain = await observeTerrain();
        bool damagedCurrent = false;
        if (current is not null && MatchesMapTerrain(current, terrain))
        {
            if (await HasInstalledMapFilesAsync(current, ct))
            {
                return true;
            }
            damagedCurrent = true;
        }
        if (previous is not null && MatchesMapTerrain(previous, terrain)
            && await HasInstalledMapFilesAsync(previous, ct))
        {
            await InstallWorldMapAsync(releaseBase, gameDirectory, previous.Digest, previous.Bytes,
                previous.Manifest, previous.Seed, validator, ct);
            return true;
        }
        // Inputs with the same source identity share this pointer. A map for
        // different terrain can still be valid for another configured folder.
        if (damagedCurrent)
        {
            PlayerLayout.WriteAtomically(Path.Combine(WorldMapRoot(gameDirectory, sourceIdentity), "active.json"), "{}"u8.ToArray());
        }
        return false;
    }

    private static bool MatchesMapTerrain(InstalledMap map, (string Terrain, string Control) terrain) =>
        map.Manifest.TerrainSha256 == terrain.Terrain && map.Manifest.ControlSha256 == terrain.Control;

    private static async Task<bool> HasInstalledMapFilesAsync(InstalledMap map, CancellationToken ct)
    {
        foreach (ReleaseFile file in WorldMapFiles(map.Manifest))
        {
            string path = TargetPath(map.Seed.VersionDirectory, file.Path);
            try
            {
                if (!await HasContentAsync(path, file, ct))
                {
                    return false;
                }
            }
            catch (Exception error) when (IsWorldComponentFailure(error))
            {
                return false;
            }
        }
        return true;
    }

    private async Task InstallWorldMapAsync(Uri releaseBase, string gameDirectory, string digest, byte[] bytes,
        WorldMapManifest manifest, InstallSeed? seed, IMapPairValidator validator, CancellationToken ct)
    {
        string root = WorldMapRoot(gameDirectory, manifest.SourceIdentity);
        string activePath = Path.Combine(root, "active.json");
        string directory = Path.Combine(root, digest);
        CreateParents(gameDirectory, activePath, new ConcurrentDictionary<string, bool>(StringComparer.OrdinalIgnoreCase));
        await DownloadFilesAsync(ComponentsBase(releaseBase), WorldMapFiles(manifest).ToArray(),
            directory, DefaultWorkers, ct, seed, countDownload: true);
        string pack = Path.Combine(directory, manifest.Pack.Path);
        string identity = Path.Combine(directory, manifest.Identity.Path);
        await MapArtifactDownloader.ValidateIdentityBindingAsync(new MapArtifactManifest
        {
            Pack = new MapArtifactFile { Bytes = manifest.Pack.Size, Sha256 = manifest.Pack.Sha256 },
            SourceIdentitySha256 = manifest.FullSourceSha256,
            MinimumMapFormat = manifest.Format,
            MaximumMapFormat = manifest.Format,
        }, identity, ct);
        await validator.ValidateAsync(pack, identity, ct);
        ct.ThrowIfCancellationRequested();
        PlayerLayout.WriteAtomically(Path.Combine(directory, WorldMapManifest.FileName), bytes);
        PlayerLayout.WriteAtomically(activePath,
            JsonSerializer.SerializeToUtf8Bytes(new { manifest_sha256 = digest }));
    }
}
