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
    /// an installed generation holds; this counts an object as reused when either file is present at
    /// the right size. Of a world set file it counts only the block list and the blocks no installed
    /// set lists. It does not hash installed files (staging does), so one damaged in place still
    /// reads as reused: the prompt can only understate by such a file.</summary>
    internal async Task<long> PendingWorldComponentBytesAsync(Uri releaseBase, WorldComponentEntry entry,
        string gameDirectory, CancellationToken ct)
    {
        byte[] bytes = await FetchWorldComponentManifestAsync(releaseBase, entry, ct);
        IEnumerable<ReleaseFile> files;
        string destination;
        IReadOnlyDictionary<string, string>? installed;
        BlockFetch? blocks = null;
        if (entry.Kind == "world-set")
        {
            WorldSetManifest manifest = WorldSetManifest.Read(bytes);
            files = manifest.Files;
            destination = Path.Combine(WorldSetRoot(gameDirectory), manifest.Id);
            IReadOnlyList<InstalledWorldSet> sets = ReadInstalledWorldSets(gameDirectory, null, entry.SourceIdentity);
            installed = CombinedSeed(sets).PathBySha256;
            blocks = new BlockFetch(sets);
        }
        else
        {
            files = WorldMapFiles(WorldMapManifest.Read(bytes, entry.SourceIdentity));
            destination = Path.Combine(WorldMapRoot(gameDirectory, entry.SourceIdentity), entry.ManifestSha256);
            installed = TryReadInstalledMap(gameDirectory, entry.SourceIdentity)?.Seed.PathBySha256;
        }

        return await PendingBytesAsync(ComponentsBase(releaseBase), files, destination, installed, blocks, new(), ct);
    }

    /// <summary>The bytes a pass over files would download. The block lists it reads for this are kept in
    /// blocks, so the pass itself does not fetch them again.</summary>
    private async Task<long> PendingBytesAsync(Uri baseUri, IEnumerable<ReleaseFile> files, string destination,
        IReadOnlyDictionary<string, string>? installed, BlockFetch? blocks, TransferMeter meter, CancellationToken ct)
    {
        static bool Present(string path, long size)
        {
            FileInfo file = new(path);
            return file.Exists && file.Length == size;
        }
        bool Reused(IGrouping<string, ReleaseFile> group) =>
            group.Any(file => Present(TargetPath(destination, file.Path), file.Size))
            || (installed is not null && installed.TryGetValue(group.Key, out string? seeded)
                && Present(seeded, group.First().Size));
        ReleaseFile[] pending = files.GroupBy(file => file.Sha256, StringComparer.Ordinal)
            .Where(group => !Reused(group)).Select(group => group.First()).ToArray();
        if (blocks is null)
        {
            return pending.Sum(file => file.StoredSize);
        }
        long total = 0;
        await Parallel.ForEachAsync(pending,
            new ParallelOptions { MaxDegreeOfParallelism = BlockRequestWorkers, CancellationToken = ct },
            async (file, token) => Interlocked.Add(ref total,
                await PendingBlockBytesAsync(baseUri, file, blocks, meter, token)));
        return total;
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

    /// <summary>Every installed set a new one can take files and blocks from: the same DAT source's
    /// first, then other worlds', because most of a server's land is retail's.</summary>
    private static IReadOnlyList<InstalledWorldSet> ReadInstalledWorldSets(string gameDirectory,
        string? previousGameDirectory, string sourceIdentity)
    {
        var sets = new List<InstalledWorldSet>();
        string[] roots = [.. new[] { gameDirectory, previousGameDirectory }.OfType<string>().Select(WorldSetRoot)
            .Where(Directory.Exists)];
        foreach (string source in roots.SelectMany(ActiveWorldSources).Distinct(StringComparer.Ordinal)
                     .OrderBy(source => source != sourceIdentity).ThenBy(source => source, StringComparer.Ordinal))
        {
            sets.AddRange(roots.Select(root => ReadInstalledWorldSet(root, source)).OfType<InstalledWorldSet>());
        }
        return sets;
    }

    private static string[] ActiveWorldSources(string root) =>
        [.. Directory.EnumerateFiles(root, "active-*.json").Select(Path.GetFileNameWithoutExtension)
            .Select(name => name!["active-".Length..]).Where(WorldSetManifest.IsSourceIdentity)];

    private static InstallSeed CombinedSeed(IReadOnlyList<InstalledWorldSet> sets)
    {
        var byHash = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach ((string hash, string path) in sets.SelectMany(set => set.Seed.PathBySha256))
        {
            byHash.TryAdd(hash, path);
        }
        return new InstallSeed("installed world sets", "", "", byHash);
    }

    /// <summary>Remove the sets of DAT sources no installed game files use any more, and generations a
    /// newer one replaced, so a server that updates often does not fill the disk. Retail's set always
    /// stays: the sets of servers that patch retail are built from its blocks. While a source in use has no usable set
    /// of its own (its server updated and ours is not published yet), the game falls back per landblock to an older
    /// set of the server's patches, so those stay too. Nothing is removed while a game of this version runs: it opens its set's files as the player travels.</summary>
    internal static void RemoveUnusedWorldSets(string gameDirectory, IReadOnlySet<string> sourcesInUse,
        Action<string>? note = null)
    {
        string root = WorldSetRoot(gameDirectory);
        string gameLock = Path.Combine(gameDirectory, "install.lock");
        try
        {
            if (!Directory.Exists(root)
                || (File.Exists(gameLock) && RunningGame.Check(gameLock) != InstallLockState.Free))
            {
                return;
            }
            RequireNoReparsePoint(root);
            var kept = new HashSet<string>(StringComparer.Ordinal);
            var unused = new List<string>();
            string[] installed = ActiveWorldSources(root);
            WorldSetManifest?[] setsInUse =
                [.. sourcesInUse.Select(source => ReadInstalledWorldSet(root, source)?.Manifest)];
            foreach (string source in installed)
            {
                string pointer = WorldSetPointer(root, source);
                if (source != RetailWorldSource && !sourcesInUse.Contains(source)
                    && !(ReadInstalledWorldSet(root, source) is { } older && setsInUse.Any(older.Manifest.CanStandInBeside)))
                {
                    unused.Add(pointer);
                    continue;
                }
                using JsonDocument active = JsonDocument.Parse(File.ReadAllBytes(pointer));
                kept.Add(active.RootElement.GetProperty("set_id").GetString()
                    ?? throw new InvalidDataException($"{pointer} names no world set"));
            }
            // Pointers first: a set that is only partly removed is then never active.
            unused.ForEach(File.Delete);
            foreach (string directory in Directory.EnumerateDirectories(root))
            {
                string id = Path.GetFileName(directory);
                if (PlayerRelease.IsSha256(id) && !kept.Contains(id)
                    && !File.GetAttributes(directory).HasFlag(FileAttributes.ReparsePoint))
                {
                    Directory.Delete(directory, recursive: true);
                    note?.Invoke($"world set: removed {id}, which nothing uses any more");
                }
            }
        }
        catch (Exception exception) when (IsWorldComponentFailure(exception))
        {
            note?.Invoke($"world set: could not remove unused sets yet: {exception.Message}");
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
        await InstallWorldSetAsync(releaseBase, gameDirectory, manifest, bytes, entry.ManifestSha256,
            ReadInstalledWorldSets(gameDirectory, previousGameDirectory, entry.SourceIdentity), ct);
        await RetainFallbackWorldSetsAsync(releaseBase, manifest, gameDirectory, previousGameDirectory, ct);
    }

    internal async Task<bool> RetainWorldSetAsync(Uri releaseBase, string sourceIdentity,
        string gameDirectory, string? previousGameDirectory, CancellationToken ct)
    {
        InstalledWorldSet? own = ReadInstalledWorldSet(WorldSetRoot(gameDirectory), sourceIdentity);
        if (own is not { Manifest.Compatible: true } && previousGameDirectory is not null
            && ReadInstalledWorldSet(WorldSetRoot(previousGameDirectory), sourceIdentity)
                is { Manifest.Compatible: true } previous)
        {
            await InstallWorldSetAsync(releaseBase, gameDirectory, previous.Manifest, previous.Bytes,
                previous.Digest, [previous], ct);
            own = previous;
        }
        await RetainFallbackWorldSetsAsync(releaseBase, own?.Manifest, gameDirectory, previousGameDirectory, ct);
        return own is { Manifest.Compatible: true };
    }

    /// <summary>Carry over the sets the game falls back to per landblock beside a source's own set.</summary>
    private async Task RetainFallbackWorldSetsAsync(Uri releaseBase, WorldSetManifest? own, string gameDirectory,
        string? previousGameDirectory, CancellationToken ct)
    {
        string previousRoot = previousGameDirectory is null ? "" : WorldSetRoot(previousGameDirectory);
        foreach (string source in Directory.Exists(previousRoot) ? ActiveWorldSources(previousRoot) : [])
        {
            if (ReadInstalledWorldSet(previousRoot, source) is { } older && older.Manifest.CanStandInBeside(own)
                && ReadInstalledWorldSet(WorldSetRoot(gameDirectory), source) is null)
            {
                await InstallWorldSetAsync(releaseBase, gameDirectory, older.Manifest, older.Bytes, older.Digest, [older], ct);
            }
        }
    }

    private async Task InstallWorldSetAsync(Uri releaseBase, string gameDirectory, WorldSetManifest manifest,
        byte[] bytes, string manifestDigest, IReadOnlyList<InstalledWorldSet> installed, CancellationToken ct)
    {
        string root = WorldSetRoot(gameDirectory);
        string directory = Path.Combine(root, manifest.Id);
        var checkedFolders = new ConcurrentDictionary<string, bool>(StringComparer.OrdinalIgnoreCase);
        string activePath = WorldSetPointer(root, manifest.SourceIdentity);
        CreateParents(gameDirectory, activePath, checkedFolders);
        BlockFetch blocks = new(installed);
        DownloadSummary summary = await DownloadFilesAsync(ComponentsBase(releaseBase), manifest.Files, directory,
            DefaultWorkers, ct, CombinedSeed(installed), blocks: blocks, countDownload: true);
        Note?.Invoke($"world set: {summary.Kept + summary.Linked:N0} files were already here, {blocks.FilesBuilt:N0} built "
            + $"from installed blocks, {summary.Fetched - blocks.FilesBuilt:N0} fetched whole; {blocks.RequestCount:N0} "
            + $"part requests, {summary.ReceivedBytes / 1e6:N1} MB received in {summary.Elapsed.TotalSeconds:N0} s");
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
