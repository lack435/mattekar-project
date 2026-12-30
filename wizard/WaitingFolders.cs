using System.IO;
using System.Text.Json;

namespace ACSetupWizard;

/// <summary>What is known about one game data folder that is not ready: only such folders have an entry.
/// <paramref name="State"/> is waiting, preparing or failed; <paramref name="FailedAt"/> tells one failure from the next.</summary>
internal sealed record WaitingFolder(string Path, string State, int Percent = 0, string? Step = null,
                                     string? Reason = null, int Failures = 0, string? Identity = null,
                                     string? FailedAt = null)
{
    internal const string Waiting = "waiting";
    internal const string Preparing = "preparing";
    internal const string Failed = "failed";
}

/// <summary>
/// The configured game data folders the installed version has not prepared yet (#10296). The list is worked
/// out from the prepared slots, so nothing is lost when the PC stops in the middle. Each version's own
/// prepare-folders.json adds what the slots cannot say: progress, failures, and that a folder whose slot is complete still lacks its
/// world set or maps. A folder with an entry there is not ready. The game reads the file and never writes it;
/// it names the folder it wants first in prepare-folders.wanted.
/// </summary>
internal static class WaitingFolders
{
    internal const string StatusFileName = "prepare-folders.json";
    internal const string WantedFileName = "prepare-folders.wanted";
    internal const string DoneSuffix = ".done";
    private const int MaximumFailures = 2;

    /// <summary>Whether folders may be prepared after the player is let in: the test channel only
    /// (release-runbook "Risky features behind a switch").</summary>
    internal static bool IsOn(string root) =>
        (PlayerLayout.CurrentChannel(root) ?? PlayerLayout.ReadUpdateSettings(root)?.Channel) == "test";

    /// <summary>Whether to prepare folders no login waits for: not where the player turned background
    /// updates off. The one the player waits for is always prepared.</summary>
    internal static bool WorksUnasked(string root) => PlayerLayout.ReadUpdateSettings(root)?.BackgroundUpdates == true;

    /// <summary>The folders that are not ready in the installed version, the last used server's first.</summary>
    internal static IReadOnlyList<WaitingFolder> List(string root)
    {
        if (PlayerLayout.CurrentVersion(root) is not string version
            || PlayerLayout.ReadUpdateSettings(root)?.DatFolders is not { } folders)
        {
            return [];
        }
        string tools = Tools(root, version);
        IReadOnlyList<WaitingFolder> entries = ReadEntries(root, version);
        string? lastUsed = DatFolderSlots.LastUsedFolderId(root) ?? PlayerDatFolders.Default(folders)?.Id;
        List<WaitingFolder> waiting = [];
        foreach (PlayerDatFolder folder in folders.OrderByDescending(folder => folder.Id == lastUsed))
        {
            WaitingFolder? entry = entries.FirstOrDefault(known => DatFolderSlots.SamePath(known.Path, folder.Path));
            if (entry is not null)
            {
                waiting.Add(entry);
            }
            else if (DatFolderSlots.PreparedBaseKey(tools, folder.Path) is null)
            {
                waiting.Add(new(folder.Path, WaitingFolder.Waiting));
            }
        }
        return waiting;
    }

    /// <summary>The next folder to prepare: the one the player waits for, else the first that has not failed
    /// too often. Null when nothing is left to do.</summary>
    internal static WaitingFolder? Next(string root, string version)
    {
        IReadOnlyList<WaitingFolder> waiting = List(root);
        string? wanted = ReadWanted(root);
        return waiting.FirstOrDefault(folder => wanted is not null && DatFolderSlots.SamePath(folder.Path, wanted))
            ?? waiting.FirstOrDefault(folder => folder.Failures < MaximumFailures
                || folder.Identity != Identity(folder.Path, version));
    }

    /// <summary>The newest other version that has this folder ready. Its files are the folder's last ready
    /// content, and the world set and map the new version takes over from it. A version that never became the
    /// installed one, or stopped halfway through this folder, does not count: its slot says nothing about them.</summary>
    internal static string? LastReadyVersion(string root, string current, string folder)
    {
        string versions = Path.Combine(root, "versions");
        return !Directory.Exists(versions) ? null : Directory.EnumerateDirectories(versions).Select(Path.GetFileName)
            .Where(name => PlayerRelease.IsVersion(name) && name != current
                && (File.Exists(StatusFile(root, name!)) || name == PlayerLayout.PreviousVersion(root))
                && !ReadEntries(root, name!).Any(known => DatFolderSlots.SamePath(known.Path, folder))
                && DatFolderSlots.PreparedBaseKey(Tools(root, name!), folder) is not null)
            .OrderByDescending(name => name, Comparer<string?>.Create((left, right) =>
                PlayerRelease.CompareVersions(left!, right!))).FirstOrDefault();
    }

    /// <summary>The replaced versions that must stay because a waiting folder is ready only there. Without them
    /// its world set and map would have to be downloaded again, and its export cache could be cleaned up.</summary>
    internal static IReadOnlyList<string> VersionsInUse(string root)
    {
        if (PlayerLayout.CurrentVersion(root) is not string current)
        {
            return [];
        }
        PlayerLayout.ReadUpdateSettings(root, out bool unreadable);
        if (unreadable && PlayerLayout.CurrentChannel(root) == "test")
        {
            // Which folders wait is unknown for now, so nothing they may need goes.
            return Directory.EnumerateDirectories(Path.Combine(root, "versions")).Select(folder => Path.GetFileName(folder)!)
                .Where(PlayerRelease.IsVersion).ToArray();
        }
        if (!IsOn(root))
        {
            return [];
        }
        return List(root).Select(folder => LastReadyVersion(root, current, folder.Path)).OfType<string>()
            .Distinct().ToArray();
    }

    /// <summary>The DAT files a failure belongs to: other files or another version are tried again.</summary>
    internal static string Identity(string folder, string version) => string.Join("|",
        Directory.Exists(folder)
            ? new DirectoryInfo(folder).EnumerateFiles("client_*.dat").OrderBy(file => file.Name, StringComparer.OrdinalIgnoreCase)
                .Select(file => $"{file.Name}:{file.Length}:{file.LastWriteTimeUtc.Ticks}").Prepend(version)
            : [version, "missing"]);

    /// <summary>Write a status file anew that is lost, damaged or names a folder the player does not have. Which folders were incomplete is lost with it, so all of them
    /// are looked at again; one that is complete takes seconds.</summary>
    internal static void RepairStatus(string root, string version, IReadOnlyList<PlayerDatFolder> folders)
    {
        try
        {
            using JsonDocument status = JsonDocument.Parse(File.ReadAllBytes(StatusFile(root, version)));
            if (status.RootElement.GetProperty("folders").Deserialize<WaitingFolder[]>(JsonOptions) is { } entries
                && entries.All(entry => Path.IsPathFullyQualified(entry?.Path ?? "")
                    && folders.Any(folder => DatFolderSlots.SamePath(folder.Path, entry!.Path))))
            {
                return;
            }
        }
        catch (Exception error) when (error is UnauthorizedAccessException or IOException and not FileNotFoundException)
        {
            return;   // only busy for now
        }
        catch (Exception error) when (error is FileNotFoundException or JsonException or KeyNotFoundException or InvalidOperationException)
        {
        }
        Write(root, version, [.. folders.Select(folder => new WaitingFolder(folder.Path, WaitingFolder.Waiting))]);
    }

    /// <summary>Record a folder's state. It is not ready again until <see cref="Ready"/>.</summary>
    internal static void Record(string root, string version, WaitingFolder folder) => Write(root, version,
        [.. ReadEntries(root, version).Where(known => !DatFolderSlots.SamePath(known.Path, folder.Path)), folder]);

    /// <summary>The folder is complete, its world set and maps included.</summary>
    internal static void Ready(string root, string version, string folder)
    {
        IReadOnlyList<WaitingFolder> entries = ReadEntries(root, version);
        WaitingFolder[] left = entries.Where(known => !DatFolderSlots.SamePath(known.Path, folder)).ToArray();
        if (left.Length < entries.Count)
        {
            Write(root, version, left);
        }
    }

    /// <summary>The one folder an install prepares before it lets the player in: the last used server's, else the
    /// default one. The others wait. Null when every folder is prepared first, as on every channel but test, in a
    /// repair, and where the player turned background updates off: nothing may then go on after the install.</summary>
    internal static PlayerDatFolder? FolderToPlayFirst(string root, string channel, string dat, bool isRepair,
        PlayerLayout.UpdateSettings? settings, Func<string, string?> validate)
    {
        if (channel != "test" || isRepair || settings is not { BackgroundUpdates: true, DatFolders: { } folders }
            || PlayerDatFolders.Default(folders) is not PlayerDatFolder defaultFolder
            // Patches from before there were several folders are taken over by a pass on the default one.
            || DatFolderSlots.LegacyOverlay(PlayerLayout.CacheDirectory(root), dat, settings.DatDirectory) is not null)
        {
            return null;
        }
        defaultFolder = defaultFolder with { Path = dat };   // the player may have just chosen another one
        string? lastUsed = DatFolderSlots.LastUsedFolderId(root);
        PlayerDatFolder first = folders.FirstOrDefault(folder => folder.Id == lastUsed && folder.Id != defaultFolder.Id
            && validate(folder.Path) is null) ?? defaultFolder;
        return folders.Any(folder => folder.Id != defaultFolder.Id && !DatFolderSlots.SamePath(folder.Path, dat)) ? first : null;
    }

    /// <summary>The version is about to become the installed one with these folders still to prepare. Its status
    /// file, empty when there are none, is what later tells it from an update that was never finished.</summary>
    internal static void Installed(string root, string channel, string version, params IReadOnlyList<string> waiting)
    {
        try
        {
            if (channel == "test")
            {
                Write(root, version, [.. waiting.Select(folder => new WaitingFolder(folder, WaitingFolder.Waiting))]);
            }
        }
        // Without the list a folder that waits would count as ready, so then the install does not happen.
        catch (Exception error) when (waiting.Count == 0 && error is (IOException or UnauthorizedAccessException))
        {
            // Entries left from before only make a ready folder be prepared again.
        }
    }

    internal static string? ReadWanted(string root)
    {
        try
        {
            string wanted = File.ReadAllText(Path.Combine(root, WantedFileName)).Trim();
            return Path.IsPathFullyQualified(wanted) ? wanted : null;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    /// <summary>Bring back a request a worker was putting away when it was ended: it may be a newer one.</summary>
    internal static void RestoreWanted(string root)
    {
        string file = Path.Combine(root, WantedFileName);
        try
        {
            if (File.Exists(file + DoneSuffix))
            {
                File.Move(file + DoneSuffix, file);
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            CacheAccess.TryDeleteFile(file + DoneSuffix);   // a newer request is there already
        }
    }

    /// <summary>The wanted folder is done, or failed: a new request asks again. The file is moved aside
    /// first, so a request for another folder that arrives meanwhile is never deleted.</summary>
    internal static void ForgetWanted(string root, string folder)
    {
        string file = Path.Combine(root, WantedFileName);
        string aside = file + DoneSuffix;
        try
        {
            if (ReadWanted(root) is not string wanted || !DatFolderSlots.SamePath(wanted, folder))
            {
                return;
            }
            File.Move(file, aside, overwrite: true);
            if (!DatFolderSlots.SamePath(File.ReadAllText(aside).Trim(), folder))
            {
                File.Move(aside, file);   // refused when a still newer request is there, which is the one to keep
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException)
        {
            // At worst the finished folder is looked at once more.
        }
        CacheAccess.TryDeleteFile(aside);
    }

    private static string StatusFile(string root, string version) =>
        Path.Combine(PlayerLayout.VersionDirectory(root, version), StatusFileName);

    private static string Tools(string root, string version) =>
        Path.Combine(PlayerLayout.VersionDirectory(root, version), "tools");

    private static IReadOnlyList<WaitingFolder> ReadEntries(string root, string version)
    {
        try
        {
            using JsonDocument status = JsonDocument.Parse(File.ReadAllBytes(StatusFile(root, version)));
            return status.RootElement.GetProperty("folders").Deserialize<WaitingFolder[]>(JsonOptions) is { } folders
                ? folders.Where(folder => Path.IsPathFullyQualified(folder?.Path ?? "")).ToArray() : [];
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException
            or KeyNotFoundException or InvalidOperationException or ArgumentException)
        {
            return [];
        }
    }

    private static void Write(string root, string version, IReadOnlyList<WaitingFolder> folders) =>
        PlayerLayout.WriteAtomically(StatusFile(root, version),
            JsonSerializer.SerializeToUtf8Bytes(new { schema = 1, folders }, JsonOptions));

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower,
        WriteIndented = true,
    };
}
