using System.IO;
using System.Text.Json;

namespace ACSetupWizard;

internal sealed record DatWorldInput(string DatDirectory, string? Overlay, string? PreparedSourceIdentity = null);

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
                int digest = key.LastIndexOf('-');
                if (digest > 0 && WorldSetManifest.IsSourceIdentity(key[..digest])
                    && key.Length - digest == 65 && key[(digest + 1)..].All(Uri.IsHexDigit)
                    && SourceStampsMatch(dat, slot.GetProperty("dat_files"))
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
            int read = stream.Read(prefix, 0, prefix.Length);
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

    internal static IReadOnlyList<string> ServerOverlays(string root, string baseKey, string folderId, string defaultId)
    {
        string cache = PlayerLayout.CacheDirectory(root);
        string overlays = Path.Combine(cache, "dat-overlay");
        if (!IsPlainDirectory(cache) || !IsPlainDirectory(overlays))
            return [];

        var assigned = ReadEndpointFolders(root, defaultId);
        try
        {
            return Directory.EnumerateDirectories(overlays, "*", new EnumerationOptions
                {
                    AttributesToSkip = FileAttributes.ReparsePoint,
                    IgnoreInaccessible = true,
                })
                .Where(endpoint => assigned.GetValueOrDefault(Path.GetFileName(endpoint), defaultId) == folderId)
                .Where(endpoint => IsPlainDirectory(Path.Combine(endpoint, "dat-sources")))
                .Select(endpoint => ScopedOverlay(endpoint, baseKey))
                .Where(path => IsPlainDirectory(path) && HasPatches(path)).ToArray();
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

    private static Dictionary<string, string> ReadEndpointFolders(string root, string defaultId)
    {
        Dictionary<string, string> assignments = new(StringComparer.OrdinalIgnoreCase);
        string path = Path.Combine(root, "Login", "lobby.json");
        if (!File.Exists(path))
            return assignments;
        try
        {
            if (new FileInfo(path).Length > 1024 * 1024)
                return assignments;
            using JsonDocument lobby = JsonDocument.Parse(File.ReadAllBytes(path));
            if (!lobby.RootElement.TryGetProperty("servers", out JsonElement servers) ||
                servers.ValueKind != JsonValueKind.Array)
            {
                return assignments;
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
                string id = row.TryGetProperty("dat_folder", out JsonElement folder)
                    && folder.ValueKind == JsonValueKind.String && folder.GetString() is { Length: > 0 } named
                    ? named : defaultId;
                assignments.TryAdd($"{server}_{portNumber}", id);
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return assignments;
        }
        return assignments;
    }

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
