using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace ACSetupWizard;

/// <summary>What Setup needs to know about the drive a folder is on.</summary>
internal sealed record InstallDrive(string Label, DriveType Type, string Format, bool HardLinks, long FreeBytes);

/// <summary>
/// The folder the player chooses for Mattekar (#10392): which folders Setup may install into, why not in plain
/// words, and where an install of a channel already is. Nothing here writes, except the last check that
/// Windows lets Setup write there, which leaves nothing behind.
/// </summary>
internal static class InstallFolder
{
    /// <summary>The player's own state at an install root, which an uninstall can keep.</summary>
    private static readonly string[] SettingsNames =
    [
        Uninstaller.SavedDirectoryName, Uninstaller.LobbyDirectoryName, PlayerMods.FolderName,
        PlayerLayout.HostConfigName,
    ];

    /// <summary>The folders of an install that an update or an uninstall empties.</summary>
    private static string[] RemovedFolders => ["versions", "cache", UpdateHandoff.StagingFolderName];

    /// <summary>The files Setup and the game write at an install root. Each may have a set-aside or unfinished copy beside
    /// it, named after it.</summary>
    private static readonly string[] OwnFiles =
    [
        .. Uninstaller.RootFiles, PlayerLayout.FrontDoorName,
        PlayerLayout.LockFileName, PlayerLayout.BackgroundLockFileName, PlayerLayout.FoldersLockFileName,
    ];

    /// <summary>The folder name Setup suggests for a channel on a drive the player picked.</summary>
    internal static string NameFor(string channel) => $"Mattekar-{channel}";

    /// <summary>Why Mattekar cannot go in this folder, or null. Room on the drive is separate
    /// (<see cref="DiskSpace"/>): the player can make some.</summary>
    internal static string? Problem(string folder, string channel, Func<string, InstallDrive?>? driveOf = null,
                                    bool? longPathsEnabled = null)
    {
        if (string.IsNullOrWhiteSpace(folder))
        {
            return @"Choose a folder, for example D:\Mattekar.";
        }
        string full;
        try
        {
            if (!Path.IsPathFullyQualified(folder) || folder.IndexOfAny(['"', '%', '<', '>', '|', '?', '*']) >= 0)
            {
                return @"That is not a full folder path. Write it with its drive, for example D:\Mattekar.";
            }
            full = Uninstaller.FullRoot(folder);
        }
        catch (Exception exception) when (exception is ArgumentException or IOException or NotSupportedException)
        {
            return @"That is not a full folder path. Write it with its drive, for example D:\Mattekar.";
        }
        if (full.StartsWith(@"\\", StringComparison.Ordinal))
        {
            return "That folder is on a network. Mattekar needs a drive in this computer.";
        }
        string driveRoot = Path.GetPathRoot(full)!;
        InstallDrive? drive = (driveOf ?? DriveOf)(driveRoot);
        if (drive is null)
        {
            return $"Windows cannot read {driveRoot}. Choose a folder on another drive.";
        }
        if (drive.Type is not (DriveType.Fixed or DriveType.Removable))
        {
            return drive.Type == DriveType.Network
                ? "That folder is on a network drive. Mattekar needs a drive in this computer."
                : $"Mattekar cannot be installed on {drive.Label}. Choose a hard drive or an SSD.";
        }
        if (!drive.HardLinks)
        {
            return $"{Capital(drive.Label)} is formatted as {drive.Format}, which Mattekar cannot use. Choose a drive formatted as NTFS.";
        }
        if (full.Length <= driveRoot.Length)
        {
            return $"Choose a folder on the drive, not the whole drive: for example {Path.Combine(driveRoot, NameFor(channel))}.";
        }
        if (LinkOnTheWay(full) is string link)
        {
            return $"{link} is a link to another place (or a folder a cloud service manages). Choose a plain folder.";
        }
        if (FileOnTheWay(full) is string file)
        {
            return $"{file} is a file, not a folder.";
        }
        if (InstallPathLimit.Problem(full, "2000.01.01.1", [], longPathsEnabled ?? InstallPathLimit.LongPathsEnabled()) is string tooLong)
        {
            return tooLong;
        }
        return OwnerProblem(full, channel);
    }

    /// <summary>Why an install may not go in the folder, or null. Every run asks this before it writes anything, whoever named
    /// the folder (the page, `--root`, `--move-to`). An install that is already there keeps working where it is, and the
    /// default folder is Setup's own choice: for those only what is in them counts.</summary>
    internal static string? InstallProblem(string folder, string channel, Func<string, InstallDrive?>? driveOf = null) =>
        IsDefault(folder) || PlayerLayout.CurrentVersion(folder) is not null ? OwnerProblem(folder, channel)
            : Problem(folder, channel, driveOf);

    private static bool IsDefault(string folder) =>
        PlayerLayout.IsLegacyRoot(folder) || PlayerLayout.DefaultRootChannel(folder) is not null;

    /// <summary>Why Setup may not write in the folder because of what is in it, or null: updates and the uninstaller empty
    /// <see cref="RemovedFolders"/>, so they must be Mattekar's own.</summary>
    internal static string? OwnerProblem(string folder, string channel)
    {
        string full = Uninstaller.FullRoot(folder);
        try
        {
            if (!Directory.Exists(full))
            {
                return null;
            }
            if (HasForeignFiles(full))
            {
                return $"{full} already has other files in it. Choose an empty folder, or type a new one: Setup makes it.";
            }
            // Setup's own lock is always empty, and the file goes with the lock.
            FileInfo setupLock = new(Path.Combine(full, PlayerLayout.LockFileName));
            if (setupLock.Exists && setupLock.Length > 0)
            {
                return $"{setupLock.FullName} is not Setup's file. Move it to another folder, then try again.";
            }
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return $"Windows does not let Setup read {full}. Choose another folder.";
        }
        string? owner = PlayerLayout.RecordedChannel(full);
        return owner is null || owner == channel ? null
            : $"{full} holds Mattekar ({PlayerRelease.ChannelTitle(owner)}). Choose another folder for Mattekar ({PlayerRelease.ChannelTitle(channel)}).";
    }

    /// <summary>Whether the folder holds anything that is not Mattekar's. An install may also have files of the
    /// player's beside it, and so may a default folder, whose name is Mattekar's own; another folder may not.</summary>
    internal static bool HasForeignFiles(string folder)
    {
        string[] names = Directory.EnumerateFileSystemEntries(folder).Select(path => Path.GetFileName(path)).ToArray();
        if (names.Length == 0 || IsRecordedInstall(folder))
        {
            return false;
        }
        // "versions" or "Saved" alone could be anybody's: only Mattekar's own files say that they are its.
        bool setups = File.Exists(Path.Combine(folder, PlayerLayout.LogFileName))
                    || InstallMove.Read(folder) is not null
                    || File.Exists(Path.Combine(folder, SystemCheck.CacheFileName));
        // What an uninstall that kept the settings leaves. It says nothing about a "cache" somebody made there since.
        bool settings = File.Exists(Path.Combine(folder, Uninstaller.LobbyDirectoryName, "lobby.json"))
                    || File.Exists(Path.Combine(folder, PlayerLayout.HostConfigName))
                    || File.Exists(Path.Combine(folder, Uninstaller.SavedDirectoryName, "Logs", "Mattekar.log"));
        if (IsDefault(folder))
        {
            return !setups && !settings
                && names.Any(name => RemovedFolders.Concat(Uninstaller.RootFiles).Contains(name, StringComparer.OrdinalIgnoreCase));
        }
        return (!setups && !settings) || names.Any(name => !SettingsNames.Contains(name, StringComparer.OrdinalIgnoreCase)
            && !(setups && (RemovedFolders.Contains(name, StringComparer.OrdinalIgnoreCase) || IsOwnFile(name))));
    }

    /// <summary>Whether a readable record says that the folder is an install: a file that only has the name of one does not.</summary>
    private static bool IsRecordedInstall(string folder) =>
        (PlayerLayout.CurrentVersion(folder) is not null && PlayerLayout.CurrentChannel(folder) is not null)
        || PlayerLayout.ReadUpdateSettings(folder) is not null;

    private static bool IsOwnFile(string name) => OwnFiles.Any(own =>
        name.Equals(own, StringComparison.OrdinalIgnoreCase) || name.StartsWith(own + ".", StringComparison.OrdinalIgnoreCase));

    /// <summary>What a folder picked in Windows' dialog becomes: a drive or a folder in use gets a Mattekar folder of
    /// its own, so picking "D:" just works.</summary>
    internal static string Suggest(string picked, string channel)
    {
        try
        {
            string full = Path.GetFullPath(picked);
            bool drive = full.Length <= Path.GetPathRoot(full)!.Length;
            return drive || (Directory.Exists(full) && HasForeignFiles(full)) ? Path.Combine(full, NameFor(channel)) : full;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or ArgumentException)
        {
            return picked;
        }
    }

    /// <summary>The folder Setup proposes on the drive in this computer with the most room, never the one in use and a
    /// removable drive only when no other has the room; null when none has.</summary>
    internal static string? SuggestElsewhere(string current, string channel, long needed, IEnumerable<string>? roots = null,
                                             Func<string, InstallDrive?>? driveOf = null)
    {
        string? here = Path.GetPathRoot(Path.GetFullPath(current));
        List<(string Root, InstallDrive Drive)> drives = [];
        foreach (string root in roots ?? Directory.GetLogicalDrives())
        {
            if (!string.Equals(root, here, StringComparison.OrdinalIgnoreCase) && (driveOf ?? DriveOf)(root) is InstallDrive drive
                && drive.FreeBytes >= needed)
            {
                drives.Add((root, drive));
            }
        }
        return drives.OrderBy(entry => entry.Drive.Type == DriveType.Removable)
                     .ThenByDescending(entry => entry.Drive.FreeBytes)
                     .Select(entry => Path.Combine(entry.Root, NameFor(channel)))
                     .FirstOrDefault(folder => Problem(folder, channel, driveOf) is null);
    }

    /// <summary>Whether Windows lets this account write in the folder: null when it does. What the check makes, it
    /// removes.</summary>
    internal static string? WriteProblem(string folder)
    {
        List<string> made = [];
        try
        {
            for (string? missing = folder; missing is not null && !Directory.Exists(missing); missing = Path.GetDirectoryName(missing))
            {
                made.Add(missing);
            }
            Directory.CreateDirectory(folder);
            using FileStream probe = new(Path.Combine(folder, $".mattekar-{Guid.NewGuid():N}"), FileMode.CreateNew,
                                         FileAccess.Write, FileShare.None, 1, FileOptions.DeleteOnClose);
            return null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return $@"Windows does not let Setup write in {folder}. Choose another folder, for example D:\Mattekar.";
        }
        finally
        {
            foreach (string directory in made)
            {
                try
                {
                    Directory.Delete(directory, recursive: false);
                }
                catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
                {
                    break;   // not made after all, or no longer empty
                }
            }
        }
    }

    // ---- where a channel's install is ----

    /// <summary>The root Setup uses for a channel when nobody named one: the install its Start-menu shortcut starts,
    /// else the default folder's, else one Apps &amp; Features lists elsewhere, else the default folder. So a freshly
    /// downloaded Setup finds an install on another drive instead of starting a second one.</summary>
    internal static string RootFor(string channel) => RootFor(
        channel, PlayerLayout.DefaultRootFor(channel), StartMenuShortcut.ForThisUser(channel), UninstallEntry.ForThisUser());

    internal static string RootFor(string channel, string standard, StartMenuShortcut shortcut, UninstallEntry entries)
    {
        if (shortcut.Target() is string target
            && Path.GetFileName(target).Equals(PlayerLayout.FrontDoorName, StringComparison.OrdinalIgnoreCase)
            && Path.GetDirectoryName(target) is string started && IsInstallOf(started, channel))
        {
            return started;
        }
        return PlayerLayout.CurrentVersion(standard) is not null ? standard
            : entries.InstallLocations().FirstOrDefault(root => IsInstallOf(root, channel)) ?? standard;
    }

    /// <summary>A playable install of the channel, from the release host. One a local rehearsal made is nobody's
    /// install to update or to give the Start menu to.</summary>
    internal static bool IsInstallOf(string root, string channel) =>
        PlayerLayout.CurrentVersion(root) is not null && PlayerLayout.CurrentChannel(root) == channel
        && File.Exists(Path.Combine(root, PlayerLayout.FrontDoorName)) && !IsRehearsal(root);

    internal static bool IsRehearsal(string root) =>
        PlayerLayout.ReadUpdateSettings(root) is { } settings
        && (settings.TrustKey is not null
            || (Uri.TryCreate(settings.BaseUrl, UriKind.Absolute, out Uri? host) && ChannelInstaller.IsLoopback(host)));

    // ---- drives and links ----

    internal static InstallDrive? DriveOf(string root)
    {
        try
        {
            DriveInfo drive = new(root);
            if (drive.DriveType is not (DriveType.Fixed or DriveType.Removable))
            {
                return new InstallDrive(DiskSpace.DriveLabel(drive), drive.DriveType, "", false, 0);
            }
            const uint SupportsHardLinks = 0x00400000;
            return !drive.IsReady ? null
                : new InstallDrive(DiskSpace.DriveLabel(drive), drive.DriveType, drive.DriveFormat,
                                   GetVolumeInformationW(root, null, 0, IntPtr.Zero, IntPtr.Zero, out uint flags, null, 0)
                                       && (flags & SupportsHardLinks) != 0,
                                   drive.AvailableFreeSpace);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or ArgumentException)
        {
            return null;
        }
    }

    private static string? LinkOnTheWay(string full) => OnTheWay(full).FirstOrDefault(
        path => Directory.Exists(path) && new DirectoryInfo(path).Attributes.HasFlag(FileAttributes.ReparsePoint));

    private static string? FileOnTheWay(string full) => OnTheWay(full).FirstOrDefault(File.Exists);

    /// <summary>The folder and its parents, below the drive.</summary>
    private static IEnumerable<string> OnTheWay(string full)
    {
        for (string? path = full; path is not null && Path.GetDirectoryName(path) is not null; path = Path.GetDirectoryName(path))
        {
            yield return path;
        }
    }

    private static string Capital(string text) => char.ToUpperInvariant(text[0]) + text[1..];

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetVolumeInformationW(string root, StringBuilder? name, int nameSize, IntPtr serial,
        IntPtr maximumComponent, out uint flags, StringBuilder? format, int formatSize);
}
