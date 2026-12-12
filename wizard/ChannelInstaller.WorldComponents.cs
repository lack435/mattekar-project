using System.Collections.Concurrent;
using System.IO;
using System.Text.Json;

namespace ACSetupWizard;

internal sealed record WorldComponentEntry(string Kind, string SourceIdentity, string ManifestSha256);

public sealed partial class ChannelInstaller
{
    private const string ComponentsSchema = "mattekar.world-components.v1";

    private static Uri ComponentsBase(Uri releaseBase) => new(releaseBase, "world-components/");

    internal async Task<IReadOnlyList<WorldComponentEntry>> FetchWorldComponentsAsync(Uri releaseBase,
        string channel, byte[] publicKey, CancellationToken ct)
    {
        byte[] bytes;
        try
        {
            bytes = await GetDocumentAsync(new Uri(ComponentsBase(releaseBase), $"channels/{channel}.json"), ct);
        }
        catch (DocumentNotFoundException)
        {
            return [];
        }
        if (bytes.Length > 1 << 20)
        {
            throw new InvalidDataException("world component catalog exceeds 1 MiB");
        }
        using JsonDocument document = JsonDocument.Parse(
            PlayerRelease.VerifySignedPointer(bytes, publicKey, ComponentsSchema));
        JsonElement root = document.RootElement;
        JsonElement entries = root.GetProperty("entries");
        if (root.GetProperty("schema").GetString() != ComponentsSchema
            || root.GetProperty("channel").GetString() != channel || entries.GetArrayLength() > 4096)
        {
            throw new InvalidDataException("world component catalog is malformed");
        }
        var keys = new HashSet<(string, string)>();
        var result = new List<WorldComponentEntry>();
        foreach (JsonElement row in entries.EnumerateArray())
        {
            string? kind = row.GetProperty("kind").GetString();
            string? source = row.GetProperty("source_identity").GetString();
            string? hash = row.GetProperty("manifest_sha256").GetString();
            bool validSource = kind switch
            {
                "world-set" or "world-map" => WorldSetManifest.IsSourceIdentity(source),
                _ => false,
            };
            if (!validSource || !PlayerRelease.IsSha256(hash) || !keys.Add((kind!, source!)))
            {
                throw new InvalidDataException("world component catalog has an invalid or duplicate source");
            }
            result.Add(new WorldComponentEntry(kind!, source!, hash!));
        }
        return result;
    }

    internal async Task<byte[]> FetchWorldComponentManifestAsync(Uri releaseBase,
        WorldComponentEntry entry, CancellationToken ct)
    {
        byte[] bytes = await GetDocumentAsync(
            new Uri(ComponentsBase(releaseBase), $"objects/{entry.ManifestSha256}"), ct);
        if (PlayerRelease.Sha256Hex(bytes) != entry.ManifestSha256)
        {
            throw new InvalidDataException("world component manifest failed its SHA-256 check");
        }
        return bytes;
    }

    /// <summary>The bytes staging this component would download, for the launch prompt. Staging
    /// keeps an object already in the new generation's folder (an interrupted update) and links one
    /// the active generation of the same DAT source holds; this counts an object as reused when
    /// either file is present at the right size. It does not hash them (staging does), so a file
    /// damaged in place still reads as reused: the prompt can only understate by such a file.</summary>
    internal async Task<long> PendingWorldComponentBytesAsync(Uri releaseBase, WorldComponentEntry entry,
        string gameDirectory, CancellationToken ct)
    {
        byte[] bytes = await FetchWorldComponentManifestAsync(releaseBase, entry, ct);
        IEnumerable<ReleaseFile> files;
        string destination;
        IReadOnlyDictionary<string, string>? installed;
        if (entry.Kind == "world-set")
        {
            WorldSetManifest manifest = WorldSetManifest.Read(bytes);
            files = manifest.Files;
            destination = Path.Combine(WorldSetRoot(gameDirectory), manifest.Id);
            installed = ReadInstalledWorldSet(WorldSetRoot(gameDirectory), entry.SourceIdentity)?.Seed.PathBySha256;
        }
        else
        {
            files = WorldMapFiles(WorldMapManifest.Read(bytes, entry.SourceIdentity));
            destination = Path.Combine(WorldMapRoot(gameDirectory, entry.SourceIdentity), entry.ManifestSha256);
            installed = TryReadInstalledMap(gameDirectory, entry.SourceIdentity)?.Seed.PathBySha256;
        }

        static bool Present(string path, long size)
        {
            FileInfo file = new(path);
            return file.Exists && file.Length == size;
        }
        bool Reused(IGrouping<string, ReleaseFile> group) =>
            group.Any(file => Present(TargetPath(destination, file.Path), file.Size))
            || (installed is not null && installed.TryGetValue(group.Key, out string? seeded)
                && Present(seeded, group.First().Size));
        return files.GroupBy(file => file.Sha256, StringComparer.Ordinal)
            .Where(group => !Reused(group))
            .Sum(group => group.First().StoredSize);
    }

    private static string WorldSetRoot(string gameDirectory) =>
        Path.Combine(gameDirectory, "Mattekar", "Content", "Mattekar", "Rendition", "WorldSets");

    private static string WorldSetPointer(string root, string sourceIdentity) =>
        Path.Combine(root, $"active-{sourceIdentity}.json");

    // Discovery compares only the bounded activation pointers. Install still verifies each object.
    internal static string? ReadActiveWorldComponentDigest(string gameDirectory, WorldComponentEntry entry)
    {
        string path = entry.Kind == "world-set"
            ? WorldSetPointer(WorldSetRoot(gameDirectory), entry.SourceIdentity)
            : Path.Combine(WorldMapRoot(gameDirectory, entry.SourceIdentity), "active.json");
        try
        {
            MapArtifactDownloader.EnsureNoReparsePoints(gameDirectory, path);
            using FileStream stream = File.OpenRead(path);
            if (stream.Length > 1024)
            {
                return null;
            }
            byte[] bytes = new byte[(int)stream.Length];
            stream.ReadExactly(bytes);
            using JsonDocument document = JsonDocument.Parse(bytes);
            string? digest = document.RootElement.GetProperty("manifest_sha256").GetString();
            return PlayerRelease.IsSha256(digest) ? digest : null;
        }
        catch (Exception exception) when (IsWorldComponentFailure(exception))
        {
            return null;
        }
    }

    private sealed record ActiveWorldSet(string SetId, string ManifestSha256);

    private sealed record InstalledWorldSet(WorldSetManifest Manifest, byte[] Bytes, string Digest, InstallSeed Seed);

    private static InstalledWorldSet? ReadInstalledWorldSet(string root, string sourceIdentity)
    {
        try
        {
            string activePath = WorldSetPointer(root, sourceIdentity);
            using JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(activePath));
            JsonElement active = document.RootElement;
            string? id = active.GetProperty("set_id").GetString();
            string? hash = active.GetProperty("manifest_sha256").GetString();
            if (!PlayerRelease.IsSha256(id) || !PlayerRelease.IsSha256(hash))
            {
                return null;
            }
            string directory = Path.Combine(root, id!);
            RequireNoReparsePoint(root);
            RequireNoReparsePoint(directory);
            byte[] bytes = File.ReadAllBytes(Path.Combine(directory, WorldSetManifest.FileName));
            if (PlayerRelease.Sha256Hex(bytes) != hash)
            {
                return null;
            }
            WorldSetManifest manifest = WorldSetManifest.Read(bytes);
            if (manifest.Id != id || manifest.SourceIdentity != sourceIdentity)
            {
                return null;
            }
            var byHash = new Dictionary<string, string>(StringComparer.Ordinal);
            foreach (ReleaseFile file in manifest.Files)
            {
                byHash.TryAdd(file.Sha256, TargetPath(directory, file.Path));
            }
            var seed = new InstallSeed(manifest.Id, directory, "", byHash);
            return new InstalledWorldSet(manifest, bytes, hash!, seed);
        }
        catch (Exception error) when (IsWorldComponentFailure(error))
        {
            return null;
        }
    }

    internal async Task StageWorldSetAsync(Uri releaseBase, WorldComponentEntry entry,
        string gameDirectory, string? previousGameDirectory, CancellationToken ct)
    {
        byte[] bytes = await FetchWorldComponentManifestAsync(releaseBase, entry, ct);
        WorldSetManifest manifest = WorldSetManifest.Read(bytes);
        if (manifest.SourceIdentity != entry.SourceIdentity || !manifest.Compatible)
        {
            throw new InvalidDataException("world set does not match the selected DAT source or runtime");
        }
        InstallSeed? seed = ReadInstalledWorldSet(WorldSetRoot(gameDirectory), entry.SourceIdentity)?.Seed;
        if (seed is null && previousGameDirectory is not null)
        {
            seed = ReadInstalledWorldSet(WorldSetRoot(previousGameDirectory), entry.SourceIdentity)?.Seed;
        }
        await InstallWorldSetAsync(releaseBase, gameDirectory, manifest, bytes, entry.ManifestSha256, seed, ct);
    }

    internal async Task<bool> RetainWorldSetAsync(Uri releaseBase, string sourceIdentity,
        string gameDirectory, string? previousGameDirectory, CancellationToken ct)
    {
        InstalledWorldSet? existing = ReadInstalledWorldSet(WorldSetRoot(gameDirectory), sourceIdentity);
        if (existing is not null && existing.Manifest.Compatible)
        {
            return true;
        }
        if (previousGameDirectory is null)
        {
            return false;
        }
        InstalledWorldSet? previous = ReadInstalledWorldSet(WorldSetRoot(previousGameDirectory), sourceIdentity);
        if (previous is null || !previous.Manifest.Compatible)
        {
            return false;
        }
        await InstallWorldSetAsync(releaseBase, gameDirectory, previous.Manifest, previous.Bytes,
            previous.Digest, previous.Seed, ct);
        return true;
    }

    private async Task InstallWorldSetAsync(Uri releaseBase, string gameDirectory, WorldSetManifest manifest,
        byte[] bytes, string manifestDigest, InstallSeed? seed, CancellationToken ct)
    {
        string root = WorldSetRoot(gameDirectory);
        string directory = Path.Combine(root, manifest.Id);
        var checkedFolders = new ConcurrentDictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
        string activePath = WorldSetPointer(root, manifest.SourceIdentity);
        CreateParents(gameDirectory, activePath, checkedFolders);
        await DownloadFilesAsync(ComponentsBase(releaseBase), manifest.Files, directory, DefaultWorkers, ct, seed);
        ct.ThrowIfCancellationRequested();
        PlayerLayout.WriteAtomically(Path.Combine(directory, WorldSetManifest.FileName), bytes);
        byte[] pointer = JsonSerializer.SerializeToUtf8Bytes(new ActiveWorldSet(manifest.Id, manifestDigest),
            new JsonSerializerOptions { PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower });
        PlayerLayout.WriteAtomically(activePath, pointer);
    }

    internal static bool IsWorldComponentFailure(Exception error) =>
        error is IOException or InvalidDataException or UnauthorizedAccessException or JsonException or KeyNotFoundException
            or InvalidOperationException or FormatException or OverflowException or TimeoutException;
}
