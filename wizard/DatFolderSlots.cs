using System.IO;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace ACSetupWizard;

internal sealed record DatWorldInput(string DatDirectory, string? Overlay, string? PreparedSourceIdentity = null);

/// <summary>A server's patches that no prepared content matches: they changed since, or are new.</summary>
internal sealed record ServerPatches(string DatDirectory, string Overlay, string Server);

internal static class DatFolderSlots
{
    private static readonly string[] PatchFiles =
        ["client_portal.ovl", "client_cell_1.ovl", "client_local_English.ovl"];

    private static readonly string[] SourceFiles =
        ["client_portal.dat", "client_cell_1.dat", "client_local_English.dat", "client_highres.dat"];

    private static string SourceIndex(string tools) => Path.Combine(Path.GetDirectoryName(tools)!,
        "game", "Mattekar", "Content", "Mattekar", "Rendition", "Local", "sources.json");

    internal static bool IsPrepared(string tools) => File.Exists(SourceIndex(tools));

    internal static bool SamePath(string first, string second) =>
        Path.TrimEndingDirectorySeparator(Path.GetFullPath(first)).Equals(
            Path.TrimEndingDirectorySeparator(Path.GetFullPath(second)), StringComparison.OrdinalIgnoreCase);

    /// <summary>Keep the previous export input eligible for the cache when converting a legacy install.</summary>
    internal static string? LegacyOverlay(string cache, string dat, string? installedDat)
    {
        if (string.IsNullOrWhiteSpace(installedDat) || !SamePath(dat, installedDat)
            || File.Exists(Path.Combine(cache, "dat-overlay", ".legacy-dat-source")))
        {
            return null;
        }
        string? overlay = MapSourceIdentityProcess.LastServerOverlay(cache);
        return overlay is not null && HasPatches(overlay) ? overlay : null;
    }

    internal static bool HasPatches(string directory) =>
        PatchFiles.Any(name => File.Exists(Path.Combine(directory, name)));

    internal static string ScopedOverlay(string endpointDirectory, string baseKey) =>
        Path.Combine(endpointDirectory, "dat-sources", baseKey);

    private static readonly byte[] OverlayHeader = "MKDO\x01\0\0\0"u8.ToArray();

    internal static string? PreparedBaseKey(string tools, string dat) =>
        PreparedSlotKey(tools, dat, overlay: null);

    internal static string? PreparedSlotKey(string tools, string dat, string? overlay)
    {
        try
        {
            string path = SourceIndex(tools);
            if (new FileInfo(path).Length > 1024 * 1024)
                return null;
            string[] activeOverlayFiles = overlay is null ? [] : ActiveOverlayFiles(overlay);
            bool expectOverlay = activeOverlayFiles.Length > 0;
            using JsonDocument index = JsonDocument.Parse(File.ReadAllBytes(path));
            foreach (JsonElement slot in index.RootElement.GetProperty("slots").EnumerateArray())
            {
                bool hasSlotOverlay = slot.GetProperty("overlay").ValueKind != JsonValueKind.Null;
                if (hasSlotOverlay != expectOverlay)
                {
                    continue;
                }
                if (expectOverlay && (slot.GetProperty("overlay").GetString() is not string slotOverlay
                                      || !SamePath(slotOverlay, overlay!)))
                {
                    continue;
                }
                if (slot.GetProperty("dat").GetString() is not string slotDat || !SamePath(slotDat, dat) ||
                    slot.GetProperty("key").GetString() is not string key)
                {
                    continue;
                }
                if (IsSlotKey(key)
                    && SourceStampsMatch(dat, slot.GetProperty("dat_files"))
                    && SharedArchives.AreComplete(Path.Combine(Path.GetDirectoryName(path)!, key))
                    && (!expectOverlay || OverlayStampsMatch(overlay!, activeOverlayFiles, slot.GetProperty("overlay_files"))))
                {
                    return key;
                }
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException
            or KeyNotFoundException or InvalidOperationException or ArgumentException)
        {
            return null;
        }
        return null;
    }

    private static bool IsSlotKey(string key)
    {
        int digest = key.LastIndexOf('-');
        return digest > 0 && WorldSetManifest.IsSourceIdentity(key[..digest])
            && key.Length - digest == 65 && key[(digest + 1)..].All(Uri.IsHexDigit);
    }

    /// <summary>The patches of joined servers that wait to be prepared, the last used server first. A server
    /// has patches only once the player joined it. A folder whose own DAT files changed is left to Prepare now.</summary>
    internal static IReadOnlyList<ServerPatches> UnpreparedServerPatches(string root, string tools,
        IReadOnlyList<PlayerDatFolder> folders)
    {
        if (PlayerDatFolders.Default(folders) is not PlayerDatFolder defaultFolder)
        {
            return [];
        }
        Lobby lobby = ReadLobby(root);
        List<(ServerPatches Patches, bool LastUsed, DateTime Written)> found = [];
        foreach (DatWorldInput input in WorldInputs(root, tools, folders, defaultFolder.Id))
        {
            if (input.Overlay is not string overlay)
            {
                continue;
            }
            try
            {
                if (ActiveOverlayFiles(overlay).Length == 0 || PreparedSlotKey(tools, input.DatDirectory, overlay) is not null)
                {
                    continue;
                }
                string endpoint = Directory.GetParent(overlay)!.Parent!.Name;
                string name = lobby.Servers.GetValueOrDefault(endpoint)?.Name is { Length: > 0 } named
                    ? named : Regex.Replace(endpoint, @"_(\d+)$", ":$1");
                found.Add((new(input.DatDirectory, overlay, name),
                    endpoint.Equals(lobby.LastEndpoint, StringComparison.OrdinalIgnoreCase),
                    PatchFiles.Max(file => File.GetLastWriteTimeUtc(Path.Combine(overlay, file)))));
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException)
            {
                // Unreadable patches wait for a later run.
            }
        }
        return found.OrderByDescending(entry => entry.LastUsed).ThenByDescending(entry => entry.Written)
            .Select(entry => entry.Patches).ToArray();
    }

    private const int MaximumPrepareFailures = 2;

    /// <summary>Whether these patches already failed to prepare as often as this version tries them. Changed
    /// patches, DAT files or another version are tried again.</summary>
    internal static bool HasGivenUp(ServerPatches server, string version) =>
        PrepareFailures(server, version) >= MaximumPrepareFailures;

    /// <summary>Remember one more failed prepare of these patches.</summary>
    internal static void RecordPrepareFailure(ServerPatches server, string version)
    {
        try
        {
            int failures = PrepareFailures(server, version) + 1;
            File.WriteAllText(PrepareFailurePath(server), $"{failures} {PatchesIdentity(server, version)}");
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            // Not remembered: the next run tries once more.
        }
    }

    private static int PrepareFailures(ServerPatches server, string version)
    {
        try
        {
            string[] recorded = File.ReadAllText(PrepareFailurePath(server)).Split(' ', 2);
            return recorded.Length == 2 && recorded[1] == PatchesIdentity(server, version)
                && int.TryParse(recorded[0], out int failures) ? failures : 0;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return 0;
        }
    }

    private static string PrepareFailurePath(ServerPatches server) =>
        Path.Combine(Directory.GetParent(server.Overlay)!.Parent!.FullName, "prepare-failures.txt");

    // The overlay folder is named after the DAT files it applies to.
    private static string PatchesIdentity(ServerPatches server, string version) => string.Join("|",
        PatchFiles.Select(name => new FileInfo(Path.Combine(server.Overlay, name)))
            .Select(file => file.Exists ? $"{file.Length}:{file.LastWriteTimeUtc.Ticks}" : "-")
            .Prepend(Path.GetFileName(server.Overlay)).Prepend(version));

    /// <summary>Whether a prepared slot or its export cache is left that nothing uses any more, as after its
    /// server's patches were prepared again. The processor decides what goes (remove_superseded_slots).</summary>
    internal static bool HasSupersededSlots(string root, string tools)
    {
        try
        {
            string index = SourceIndex(tools);
            HashSet<string> used = SlotKeys(index);
            if (Directory.EnumerateDirectories(Path.GetDirectoryName(index)!).Select(Path.GetFileName)
                .Any(name => IsSlotKey(name!) && !used.Contains(name!)))
            {
                return true;
            }
            foreach (string version in Directory.EnumerateDirectories(Path.Combine(root, "versions")))
            {
                string other = SourceIndex(Path.Combine(version, "tools"));
                if (File.Exists(other))
                {
                    used.UnionWith(SlotKeys(other));
                }
            }
            // The export caches' folder and its alternates (dat_source_v1.py).
            return new[] { "dat-sources", "dat-src-1", "dat-src-2" }
                .Select(name => Path.Combine(PlayerLayout.CacheDirectory(root), name)).Where(Directory.Exists)
                .SelectMany(caches => Directory.EnumerateDirectories(caches))
                .Select(cache => Path.Combine(cache, "slot-key.txt")).Where(File.Exists)
                .Select(marker => File.ReadAllText(marker).Trim()).Any(key => IsSlotKey(key) && !used.Contains(key));
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException
            or KeyNotFoundException or InvalidOperationException)
        {
            return false;
        }
    }

    private static HashSet<string> SlotKeys(string index)
    {
        using JsonDocument sources = JsonDocument.Parse(File.ReadAllBytes(index));
        return sources.RootElement.GetProperty("slots").EnumerateArray()
            .Select(slot => slot.GetProperty("key").GetString()!).ToHashSet();
    }

    private static string[] ActiveOverlayFiles(string overlayDirectory)
    {
        List<string> active = [];
        foreach (string name in SourceFiles)
        {
            string ovlName = Path.ChangeExtension(name, ".ovl");
            string path = Path.Combine(overlayDirectory, ovlName);
            if (!File.Exists(path))
            {
                continue;
            }
            using FileStream stream = File.OpenRead(path);
            byte[] prefix = new byte[OverlayHeader.Length + 1];
            int read = stream.ReadAtLeast(prefix, prefix.Length, throwOnEndOfStream: false);
            if (read > 0 && !(read == OverlayHeader.Length && prefix.AsSpan(0, read).SequenceEqual(OverlayHeader)))
            {
                active.Add(ovlName);
            }
        }
        return active.ToArray();
    }

    private static bool OverlayStampsMatch(string overlayDirectory, string[] activeFiles, JsonElement stamps)
    {
        if (stamps.ValueKind != JsonValueKind.Object)
        {
            return false;
        }
        int recordedCount = 0;
        foreach (JsonProperty _ in stamps.EnumerateObject())
        {
            recordedCount++;
        }
        if (recordedCount != activeFiles.Length)
        {
            return false;
        }
        foreach (string name in activeFiles)
        {
            FileInfo file = new(Path.Combine(overlayDirectory, name));
            if (!file.Exists
                || !stamps.TryGetProperty(name, out JsonElement stamp)
                || file.Length != stamp.GetProperty("bytes").GetInt64()
                || !decimal.TryParse(stamp.GetProperty("mtime_ns").GetString(), out decimal written)
                || written != ((decimal)file.LastWriteTimeUtc.Ticks - DateTime.UnixEpoch.Ticks) * 100)
            {
                return false;
            }
        }
        return true;
    }

    private static bool SourceStampsMatch(string dat, JsonElement stamps)
    {
        foreach (string name in SourceFiles)
        {
            FileInfo file = new(Path.Combine(dat, name));
            if (!file.Exists ||
                !stamps.TryGetProperty(name, out JsonElement stamp) ||
                file.Length != stamp.GetProperty("bytes").GetInt64() ||
                !decimal.TryParse(stamp.GetProperty("mtime_ns").GetString(), out decimal written) ||
                written != ((decimal)file.LastWriteTimeUtc.Ticks - DateTime.UnixEpoch.Ticks) * 100)
            {
                return false;
            }
        }
        return true;
    }

    /// <summary>Whether a server's patch files hold any record. The game writes files with only a header for
    /// a server that patches nothing; the processor reads those as the folder's own DATs, so the server
    /// uses the folder's slot and a pass of its own would only check that slot again (#8044).</summary>
    private static bool HasPatchRecords(string overlayDirectory)
    {
        try
        {
            return ActiveOverlayFiles(overlayDirectory).Length > 0;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return HasPatches(overlayDirectory);   // unreadable now: let the processor decide
        }
    }

    /// <summary>The folders of this base's servers that patch it.</summary>
    internal static IReadOnlyList<string> ServerOverlays(string root, string baseKey, string folderId, string defaultId)
    {
        string cache = PlayerLayout.CacheDirectory(root);
        string overlays = Path.Combine(cache, "dat-overlay");
        if (!IsPlainDirectory(cache) || !IsPlainDirectory(overlays))
            return [];

        Dictionary<string, LobbyServer> assigned = ReadLobby(root).Servers;
        try
        {
            return Directory.EnumerateDirectories(overlays, "*", new EnumerationOptions
                {
                    AttributesToSkip = FileAttributes.ReparsePoint,
                    IgnoreInaccessible = true,
                })
                .Where(endpoint => (assigned.GetValueOrDefault(Path.GetFileName(endpoint))?.FolderId ?? defaultId) == folderId)
                .Where(endpoint => IsPlainDirectory(Path.Combine(endpoint, "dat-sources")))
                .Select(endpoint => ScopedOverlay(endpoint, baseKey))
                .Where(path => IsPlainDirectory(path) && HasPatchRecords(path)).ToArray();
        }
        catch (Exception error) when (CacheAccess.IsAccessDenied(error))
        {
            return [];
        }
    }

    private static bool IsPlainDirectory(string path)
    {
        try
        {
            FileAttributes attributes = File.GetAttributes(path);
            return attributes.HasFlag(FileAttributes.Directory)
                && !attributes.HasFlag(FileAttributes.ReparsePoint);
        }
        catch (Exception error) when (error is FileNotFoundException or DirectoryNotFoundException
                                      || CacheAccess.IsAccessDenied(error))
        {
            return false;
        }
    }

    /// <summary>What an install refreshes besides dat, the folder it installs from: the other
    /// configured folders and every server's patches. Each gets its own generated files.</summary>
    internal static DatWorldInput[] ExtraInputs(string root, string tools,
        IReadOnlyList<PlayerDatFolder>? configured, string dat)
    {
        PlayerDatFolder? previousDefault = PlayerDatFolders.Default(configured);
        string defaultId = previousDefault?.Id ?? PlayerDatFolders.LegacyId;
        PlayerDatFolder[] folders = [new(defaultId, previousDefault?.Name ?? "Game data", dat),
            .. (configured ?? []).Where(folder => folder.Id != defaultId)];
        return WorldInputs(root, tools, folders, defaultId).Distinct()
            .Where(input => input.Overlay is not null || !SamePath(input.DatDirectory, dat)).ToArray();
    }

    internal static IEnumerable<DatWorldInput> WorldInputs(string root, string tools,
        IReadOnlyList<PlayerDatFolder> folders, string defaultId)
    {
        foreach (PlayerDatFolder folder in folders)
        {
            string? key = PreparedBaseKey(tools, folder.Path);
            string? source = key is null ? null : key[..key.LastIndexOf('-')];
            yield return new(folder.Path, null, source);
            if (key is null)
            {
                continue;
            }
            foreach (string overlay in ServerOverlays(root, key, folder.Id, defaultId))
            {
                yield return new(folder.Path, overlay);
            }
        }
    }

    private sealed record LobbyServer(string? FolderId, string? Name);

    /// <summary>The player's server list by overlay folder name, and the server last used.</summary>
    private sealed record Lobby(Dictionary<string, LobbyServer> Servers, string? LastEndpoint);

    private static Lobby ReadLobby(string root)
    {
        Dictionary<string, LobbyServer> assignments = new(StringComparer.OrdinalIgnoreCase);
        string? lastEndpoint = null;
        string path = Path.Combine(root, "Login", "lobby.json");
        if (!File.Exists(path))
            return new(assignments, lastEndpoint);
        try
        {
            if (new FileInfo(path).Length > 1024 * 1024)
                return new(assignments, lastEndpoint);
            using JsonDocument lobby = JsonDocument.Parse(File.ReadAllBytes(path));
            if (!lobby.RootElement.TryGetProperty("servers", out JsonElement servers) ||
                servers.ValueKind != JsonValueKind.Array)
            {
                return new(assignments, lastEndpoint);
            }
            foreach (JsonElement row in servers.EnumerateArray())
            {
                if (row.ValueKind != JsonValueKind.Object ||
                    !row.TryGetProperty("host", out JsonElement host) || host.ValueKind != JsonValueKind.String ||
                    !row.TryGetProperty("port", out JsonElement port) || port.ValueKind != JsonValueKind.Number ||
                    !port.TryGetInt32(out int portNumber) || portNumber is <= 0 or > 65535)
                {
                    continue;
                }
                string server = new(host.GetString()!.ToLowerInvariant()
                    .Select(c => c is >= 'a' and <= 'z' or >= '0' and <= '9' or '.' or '-' ? c : '_').ToArray());
                if (server.All(c => c == '.'))
                    server = "server" + server;
                string endpoint = $"{server}_{portNumber}";
                assignments.TryAdd(endpoint, new(ReadText(row, "dat_folder"), ReadText(row, "name")));
                if (ReadText(row, "id") is string id
                    && id.Equals(ReadText(lobby.RootElement, "last_server_id"), StringComparison.OrdinalIgnoreCase))
                {
                    lastEndpoint = endpoint;
                }
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return new(assignments, lastEndpoint);
        }
        return new(assignments, lastEndpoint);
    }

    /// <summary>The game data folder of the server the player last used, or null when it names none.</summary>
    internal static string? LastUsedFolderId(string root)
    {
        Lobby lobby = ReadLobby(root);
        return lobby.LastEndpoint is string endpoint ? lobby.Servers.GetValueOrDefault(endpoint)?.FolderId : null;
    }

    private static string? ReadText(JsonElement row, string name) =>
        row.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.String
        && value.GetString() is { Length: > 0 } text ? text : null;

    /// <summary>Scope the old endpoints to the one DAT source that was installed before this setup.</summary>
    internal static void ImportLegacyOverlays(string cache, string dat, string? installedDat, string baseKey)
    {
        if (string.IsNullOrWhiteSpace(installedDat) || !SamePath(dat, installedDat))
        {
            return;
        }
        string root = Path.Combine(cache, "dat-overlay");
        string marker = Path.Combine(root, ".legacy-dat-source");
        if (!Directory.Exists(root) || File.Exists(marker))
        {
            return;
        }
        RequirePlainPath(root);
        string[] servers;
        try
        {
            servers = Directory.EnumerateDirectories(root).ToArray();
        }
        catch (Exception error) when (CacheAccess.IsAccessDenied(error))
        {
            return;
        }
        foreach (string server in servers)
        {
            if (!HasPatches(server))
            {
                continue;
            }
            RequirePlainPath(server);
            string? pending = null;
            try
            {
                DirectoryInfo sources = Directory.CreateDirectory(Path.Combine(server, "dat-sources"));
                RequirePlainPath(sources.FullName);
                string target = ScopedOverlay(server, baseKey);
                if (Directory.Exists(target))
                {
                    RequirePlainPath(target);
                    continue;
                }
                // Publish each endpoint as a complete snapshot. Never hardlink live append-only patches.
                pending = Path.Combine(sources.FullName, ".import-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(pending);
                foreach (string name in PatchFiles)
                {
                    string original = Path.Combine(server, name);
                    if (File.Exists(original))
                    {
                        RequirePlainPath(original);
                        File.Copy(original, Path.Combine(pending, name));
                    }
                }
                Directory.Move(pending, target);
                pending = null;
            }
            catch (Exception error) when (CacheAccess.IsAccessDenied(error))
            {
                if (pending is not null)
                {
                    CacheAccess.TryDeleteDirectory(pending);
                }
            }
        }
        CacheAccess.TryWriteFile(marker, System.Text.Encoding.ASCII.GetBytes(baseKey + "\n"), out _);
    }

    private static void RequirePlainPath(string path)
    {
        if ((File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
        {
            throw new IOException($"The DAT overlay path redirects to a different folder: {path}");
        }
    }
}
