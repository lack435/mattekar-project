using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Security;
using System.Security.Cryptography;
using System.Text;
using Microsoft.Win32;

namespace ACSetupWizard;

/// <summary>
/// The install's per-user Apps &amp; Features entry (ADR 0047), under
/// HKCU\Software\Microsoft\Windows\CurrentVersion\Uninstall. Every install that commits
/// current.json writes it again (so DisplayVersion and EstimatedSize follow updates) before any
/// version is retired; the uninstaller removes it. Its UninstallString runs the current version's
/// own setup with --uninstall, which retirement never removes (it keeps the current version).
/// </summary>
public sealed class UninstallEntry
{
    /// <summary>Where Windows lists per-user programs.</summary>
    public const string WindowsParent = @"Software\Microsoft\Windows\CurrentVersion\Uninstall";

    /// <summary>An HKCU key path that replaces <see cref="WindowsParent"/>: the release rehearsal and
    /// scratch installs set it so they never add a program to the real Apps &amp; Features list.</summary>
    public const string ParentVariable = "MATTEKAR_UNINSTALL_REGISTRY";

    private const string DefaultKeyName = "Mattekar";

    private readonly string _parent;

    public UninstallEntry(string parent)
    {
        string trimmed = parent.Trim().Trim('\\');
        if (trimmed.Length == 0 || trimmed.Contains(':') || trimmed.StartsWith("HKEY", StringComparison.OrdinalIgnoreCase))
        {
            throw new ArgumentException($"not a key path under HKEY_CURRENT_USER: {parent}", nameof(parent));
        }
        _parent = trimmed;
    }

    /// <summary>The entry for this user: Apps &amp; Features, unless <see cref="ParentVariable"/>
    /// redirects it.</summary>
    public static UninstallEntry ForThisUser()
    {
        string? redirected = Environment.GetEnvironmentVariable(ParentVariable);
        return new UninstallEntry(string.IsNullOrWhiteSpace(redirected) ? WindowsParent : redirected);
    }

    /// <summary>"Mattekar" for the default root; an install anywhere else gets its own name
    /// (Mattekar-&lt;8 hex of its path&gt;), so it never replaces the player's main entry.</summary>
    public static string KeyName(string root)
    {
        string full = Uninstaller.FullRoot(root);
        if (PlayerLayout.IsLegacyRoot(full))
        {
            return DefaultKeyName;
        }
        byte[] hash = SHA256.HashData(Encoding.UTF8.GetBytes(full.ToUpperInvariant()));
        return $"{DefaultKeyName}-{Convert.ToHexString(hash, 0, 4).ToLowerInvariant()}";
    }

    private string KeyPath(string root) => $@"{_parent}\{KeyName(root)}";

    /// <summary>Write (or refresh) the entry for the install at root, whose current version's
    /// setup is setupPath.</summary>
    public void Write(string root, string version, string setupPath, long estimatedBytes)
    {
        string full = Uninstaller.FullRoot(root);
        string? channel = PlayerLayout.CurrentChannel(full) ?? PlayerLayout.DefaultRootChannel(full);
        string product = channel is null ? "Mattekar" : $"Mattekar ({PlayerRelease.ChannelTitle(channel)})";
        string command = $"{Quote(setupPath)} --uninstall --root {Quote(full)}";
        using RegistryKey key = Registry.CurrentUser.CreateSubKey(KeyPath(full), writable: true);
        key.SetValue("DisplayName", PlayerLayout.IsLegacyRoot(full) || PlayerLayout.DefaultRootChannel(full) is not null
            ? product : $"{product} ({full})");
        key.SetValue("DisplayVersion", version);
        key.SetValue("Publisher", "Mattekar");
        key.SetValue("InstallLocation", full);
        key.SetValue("DisplayIcon", Path.Combine(full, PlayerLayout.FrontDoorName));
        key.SetValue("UninstallString", command);
        key.SetValue("QuietUninstallString", command + " --quiet");
        key.SetValue("EstimatedSize", (int)Math.Clamp(estimatedBytes / 1024, 0, int.MaxValue), RegistryValueKind.DWord);
        key.SetValue("ModifyPath", $"{Quote(Path.Combine(full, PlayerLayout.FrontDoorName))} {StartMenuShortcut.SetupCommand}");
        key.DeleteValue("NoModify", throwOnMissingValue: false);
        key.SetValue("NoRepair", 1, RegistryValueKind.DWord);
        if (key.GetValue("InstallDate") is null)
        {
            key.SetValue("InstallDate", DateTime.Now.ToString("yyyyMMdd", System.Globalization.CultureInfo.InvariantCulture));
        }
    }

    /// <summary>One value of the entry for root, or null when there is no entry (or no such value).</summary>
    public object? Read(string root, string name)
    {
        using RegistryKey? key = Registry.CurrentUser.OpenSubKey(KeyPath(root));
        return key?.GetValue(name);
    }

    /// <summary>The folders of the installs listed here (one may be gone since).</summary>
    internal IReadOnlyList<string> InstallLocations()
    {
        using RegistryKey? parent = Registry.CurrentUser.OpenSubKey(_parent);
        List<string> roots = [];
        foreach (string name in parent?.GetSubKeyNames() ?? [])
        {
            if (name == DefaultKeyName || name.StartsWith(DefaultKeyName + "-", StringComparison.OrdinalIgnoreCase))
            {
                using RegistryKey? entry = parent!.OpenSubKey(name);
                if (entry?.GetValue("InstallLocation") is string root && Path.IsPathFullyQualified(root))
                {
                    roots.Add(root);
                }
            }
        }
        return roots;
    }

    /// <summary>Whether <see cref="ParentVariable"/> keeps this run off the player's own lists.</summary>
    internal static bool IsScratch => !string.IsNullOrWhiteSpace(Environment.GetEnvironmentVariable(ParentVariable));

    /// <summary>The entry's full key, for messages.</summary>
    public string Describe(string root) => $@"HKEY_CURRENT_USER\{KeyPath(root)}";

    public void Remove(string root) => Registry.CurrentUser.DeleteSubKeyTree(KeyPath(root), throwOnMissingSubKey: false);

    /// <summary>A command-line argument in quotes; a trailing backslash is doubled so it does not
    /// escape the closing quote.</summary>
    private static string Quote(string argument) =>
        "\"" + (argument.EndsWith('\\') ? argument + "\\" : argument) + "\"";

    /// <summary>What the entry's EstimatedSize says: the release's own size plus the shared DAT
    /// export cache (the Local set hardlinks from it, so it is counted once).</summary>
    public static long EstimateBytes(string root, long releaseBytes)
    {
        long cache = 0;
        string directory = PlayerLayout.CacheDirectory(root);
        if (Directory.Exists(directory))
        {
            EnumerationOptions walk = new()
            {
                RecurseSubdirectories = true,
                AttributesToSkip = FileAttributes.ReparsePoint,
                IgnoreInaccessible = true,
            };
            HashSet<(uint, ulong)> counted = [];
            foreach (FileInfo file in new DirectoryInfo(directory).EnumerateFiles("*", walk))
            {
                // A further folder's cache names the default folder's archives too (SharedArchives).
                if (file.Extension != ".accontent" || SharedArchives.FileIdentity(file.FullName) is not { } identity || counted.Add(identity))
                {
                    cache += SharedArchives.BytesOnDisk(file);
                }
            }
        }
        return releaseBytes + cache;
    }

    /// <summary>Register the committed install; never fails it (the entry is a convenience, and the
    /// next commit writes it again). Returns what went wrong, or null.</summary>
    public string? TryRegister(string root, string version, long releaseBytes)
    {
        try
        {
            string setup = Path.Combine(PlayerLayout.VersionDirectory(root, version), "setup", "MattekarSetup.exe");
            Write(root, version, setup, EstimateBytes(root, releaseBytes));
            return null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or SecurityException or ArgumentException)
        {
            return exception.Message;
        }
    }
}

/// <summary>What an uninstall did.</summary>
/// <param name="Refusal">Why nothing was removed (something runs from the install, or it is not
/// one), or null.</param>
/// <param name="Left">Paths that could not be removed.</param>
/// <param name="Foreign">Entries at the root that are not Mattekar's: never touched.</param>
/// <param name="SettingsKept">Saved\ or MattekarHost.cfg stayed at the root, as asked.</param>
/// <param name="Pending">The folder this uninstaller runs from, removed once it exits, or null.</param>
/// <param name="PasswordsKept">Windows still has, or may have, passwords saved for this install.</param>
public sealed record UninstallResult(string? Refusal, IReadOnlyList<string> Left, IReadOnlyList<string> Foreign,
                                     bool SettingsKept, string? Pending, bool PasswordsKept = false)
{
    public bool Complete => Refusal is null && Left.Count == 0;
}

/// <summary>
/// Removes an ADR 0047 install (setup --uninstall). Only what Mattekar puts at the root is
/// removed -- the front door, current.json, update.json, the logs, versions\ (sealed and
/// hardlinked Local sets included) and cache\ -- plus, when asked, the player's Saved\,
/// Login\, MattekarHost.cfg and the passwords Windows keeps for this install; anything else at the root is left, and the root goes only once it is empty.
/// The Apps &amp; Features entry goes too, and the Start-menu shortcut while it still starts this install.
/// The Asheron's Call install and its DATs are never under the root, so they are never touched.
/// Nothing is removed while setup, the game, a host or anything else runs from the install.
/// </summary>
public static class Uninstaller
{
    /// <summary>Files Mattekar writes at the root (the setup.lock this run holds goes when it closes).</summary>
    internal static readonly string[] RootFiles =
    [
        PlayerLayout.CurrentFileName, PlayerLayout.CurrentFileName + ".tmp",
        PlayerLayout.UpdateFileName, PlayerLayout.UpdateFileName + ".tmp",
        PreparedUpdate.FileName, PreparedUpdate.FileName + ".tmp",
        PlayerLayout.LogFileName, PlayerLayout.PreviousLogFileName,
        PlayerLayout.BackgroundLogFileName, PlayerLayout.PreviousBackgroundLogFileName,
        PlayerLayout.FoldersLogFileName, PlayerLayout.PreviousFoldersLogFileName,
        WaitingFolders.WantedFileName, WaitingFolders.WantedFileName + WaitingFolders.DoneSuffix,
        "update-check.log", "frontdoor.log", SystemCheck.CacheFileName,
        InstallMove.FileName, InstallMove.FileName + ".tmp", InstallMove.LogFileName, InstallMove.PlayedFileName,
        PlayerLayout.FrontDoorName + ".new",
    ];

    /// <summary>The player's own state at the root: kept unless the player asks to remove it.</summary>
    public const string SavedDirectoryName = "Saved";
    internal const string LobbyDirectoryName = "Login";

    public static string FullRoot(string root) => Path.TrimEndingDirectorySeparator(Path.GetFullPath(root));

    /// <summary>Whether root holds a Mattekar install (or what is left of one): current.json, the
    /// front door, or a versions\ folder with a release version in it. A folder that merely has a
    /// "versions" or "cache" folder of its own is not one.</summary>
    public static bool IsInstall(string root)
    {
        if (!Directory.Exists(root))
        {
            return false;
        }
        if (File.Exists(Path.Combine(root, PlayerLayout.CurrentFileName))
            || File.Exists(Path.Combine(root, PlayerLayout.FrontDoorName)))
        {
            return true;
        }
        string versions = Path.Combine(root, "versions");
        return Directory.Exists(versions)
               && Directory.EnumerateDirectories(versions).Any(folder => PlayerRelease.IsVersion(Path.GetFileName(folder)));
    }

    /// <summary>Whether the player has settings at the root that an uninstall would keep.</summary>
    public static bool HasSettings(string root) =>
        Directory.Exists(Path.Combine(root, SavedDirectoryName))
        || Directory.Exists(Path.Combine(root, LobbyDirectoryName))
        || File.Exists(Path.Combine(root, PlayerLayout.HostConfigName));

    /// <summary>Why the install cannot be removed now (with the programs to close), or null.</summary>
    public static string? WhyNot(string root)
    {
        if (!IsInstall(root))
        {
            return $"There is no Mattekar install in {root}.";
        }
        IReadOnlyList<string> running = ProgramsUsing(root);
        return running.Count == 0 ? null
            : "Mattekar is running. Close it first (and Asheron's Call, if it is open), then try again. Still "
              + $"running: {string.Join(", ", running)}.";
    }

    /// <summary>
    /// Remove the install at root. setupDirectory is the folder this uninstaller runs from: when it is
    /// inside the root it cannot be removed while the uninstaller runs, so it is left for
    /// <see cref="RemovalAfterExit"/> (named in <see cref="UninstallResult.Pending"/>).
    /// </summary>
    public static UninstallResult Remove(string root, bool removeSettings, UninstallEntry entry,
                                         StartMenuShortcut shortcut, string? setupDirectory, Action<string> log)
    {
        root = FullRoot(root);
        if (WhyNot(root) is string early)
        {
            return new UninstallResult(early, [], [], false, null);
        }
        string? running = setupDirectory is not null && IsUnder(FullRoot(setupDirectory), root)
            ? FullRoot(setupDirectory) : null;
        List<string> left = new();
        string? channel;
        bool keepLegacyChannel;
        using (FileStream? held = PlayerLayout.TryLock(root, out string? lockRefusal))
        {
            if (held is null)
            {
                return new UninstallResult(lockRefusal ?? "Mattekar setup is running (an install or an update). "
                                           + "Let it finish, then try again.", [], [], false, null);
            }
            // Checked again under the lock: nothing can have started an update since.
            if (WhyNot(root) is string refusal)
            {
                return new UninstallResult(refusal, [], [], false, null);
            }
            // Every version is set aside first: Windows refuses to rename a folder while any file in
            // it is open (the runtime's install leases, a running game or host), so an install in
            // use is refused whole, never half-removed.
            if (SetAsideVersions(root, running, log) is string inUse)
            {
                return new UninstallResult(inUse, [], [], false, null);
            }
            channel = PlayerLayout.RecordedChannel(root) ?? PlayerLayout.DefaultRootChannel(root);
            // Reinstall the same channel into the old root if there are settings to recover.
            keepLegacyChannel = !removeSettings && PlayerLayout.IsLegacyRoot(root) && HasSettings(root)
                && channel is not null && PlayerLayout.ReadUpdateSettings(root)?.Channel == channel;
            // current.json first: from here on the front door reports the install as gone.
            DeleteFile(Path.Combine(root, PlayerLayout.CurrentFileName), left);
            DeleteTree(Path.Combine(root, "versions"), running, left);
            DeleteTree(PlayerLayout.CacheDirectory(root), null, left);
            DeleteTree(UpdateHandoff.StagingRoot(root), null, left);
            foreach (string name in RootFiles)
            {
                if (!keepLegacyChannel || name != PlayerLayout.UpdateFileName)
                {
                    DeleteFile(Path.Combine(root, name), left);
                }
            }
            foreach (string frontDoor in Directory.EnumerateFiles(root, PlayerLayout.FrontDoorName + "*"))
            {
                string name = Path.GetFileName(frontDoor);
                if (name.Equals(PlayerLayout.FrontDoorName, StringComparison.OrdinalIgnoreCase)
                    || name.StartsWith(PlayerLayout.FrontDoorName + ".old", StringComparison.OrdinalIgnoreCase))
                {
                    DeleteFile(frontDoor, left);
                }
            }
            if (removeSettings)
            {
                DeleteTree(Path.Combine(root, SavedDirectoryName), null, left);
                DeleteTree(Path.Combine(root, LobbyDirectoryName), null, left);
                DeleteFile(Path.Combine(root, PlayerLayout.HostConfigName), left);
            }
        }
        // The lock is closed (setup.lock is gone with it); the root goes once nothing is left in it.
        bool settingsKept = !removeSettings && HasSettings(root);
        List<string> foreign = new();
        foreach (string other in Directory.EnumerateFileSystemEntries(root))
        {
            string name = Path.GetFileName(other);
            bool kept = !removeSettings && (name.Equals(SavedDirectoryName, StringComparison.OrdinalIgnoreCase)
                                              || name.Equals(LobbyDirectoryName, StringComparison.OrdinalIgnoreCase)
                                            || name.Equals(PlayerLayout.HostConfigName, StringComparison.OrdinalIgnoreCase));
            kept |= keepLegacyChannel && name.Equals(PlayerLayout.UpdateFileName, StringComparison.OrdinalIgnoreCase);
            bool pending = running is not null && name.Equals("versions", StringComparison.OrdinalIgnoreCase);
            if (!kept && !pending && !left.Any(path => SamePath(path, other) || IsUnder(path, other)))
            {
                foreign.Add(other);   // not Mattekar's: never touched
            }
        }
        if (running is null && !Directory.EnumerateFileSystemEntries(root).Any())
        {
            TryDeleteDirectory(root, left);
        }
        if (removeSettings)
        {
            try
            {
                int passwords = LoginCredentials.RemoveAll(root);
                log($"removed {passwords:N0} saved password{(passwords == 1 ? "" : "s")}");
            }
            catch (IOException exception)
            {
                log(exception.Message);
                left.Add("your saved passwords (in Windows Credential Manager)");
            }
        }
        try
        {
            entry.Remove(root);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or SecurityException)
        {
            log($"the Apps & Features entry could not be removed: {exception.Message}");
            left.Add(entry.Describe(root));
        }
        // Only while it still starts this install: one the player repointed is theirs.
        void RemoveShortcut(string path, Func<string, bool> remove)
        {
            try
            {
                if (remove(root))
                {
                    log($"removed the Start-menu shortcut {path}");
                }
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                log($"the Start-menu shortcut could not be removed: {exception.Message}");
                left.Add(path);
            }
        }
        RemoveShortcut(shortcut.LinkPath, shortcut.RemoveFor);
        RemoveShortcut(shortcut.SetupLinkPath, shortcut.RemoveSetupFor);
        RemoveShortcut(shortcut.SupportLinkPath, shortcut.RemoveSupportFor);
        if (channel is not null)
        {
            StartMenuShortcut channelShortcut = shortcut.ForChannel(channel);
            RemoveShortcut(channelShortcut.LinkPath, channelShortcut.RemoveFor);
            RemoveShortcut(channelShortcut.SetupLinkPath, channelShortcut.RemoveSetupFor);
            RemoveShortcut(channelShortcut.SupportLinkPath, channelShortcut.RemoveSupportFor);
        }
        foreach (string path in left)
        {
            log($"could not remove {path}");
        }
        foreach (string path in foreign)
        {
            log($"left {path}: not Mattekar's");
        }
        return new UninstallResult(null, left, foreign, settingsKept, running, !removeSettings && LoginCredentials.MayHaveAny(root));
    }

    /// <summary>
    /// What removes the uninstaller's own folder (and then its versions\&lt;v&gt;, versions\ and the root,
    /// each only if empty) once this process has exited: a hidden cmd.exe that retries for up to a minute, so it
    /// is started as the last thing before the exit. Null when the paths cannot be passed to cmd safely (they are
    /// then left).
    /// </summary>
    public static ProcessStartInfo? RemovalAfterExit(string folder, string root)
    {
        folder = FullRoot(folder);
        root = FullRoot(root);
        List<string> parents = new();
        for (string? parent = Path.GetDirectoryName(folder); parent is not null; parent = Path.GetDirectoryName(parent))
        {
            if (!IsUnder(parent, root) && !SamePath(parent, root))
            {
                break;
            }
            parents.Add(parent);
            if (SamePath(parent, root))
            {
                break;
            }
        }
        if (parents.Prepend(folder).Any(path => path.IndexOfAny(['"', '%']) >= 0))
        {
            return null;
        }
        StringBuilder script = new();
        script.Append($"for /l %i in (1,1,60) do @(if exist \"{folder}\" (rd /s /q \"{folder}\" 2>nul & ");
        script.Append($"if exist \"{folder}\" ping -n 2 127.0.0.1 >nul))");
        foreach (string parent in parents)
        {
            script.Append($" & rd \"{parent}\" 2>nul");
        }
        return new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "cmd.exe"), $"/d /q /s /c \"{script}\"")
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            WorkingDirectory = Path.GetTempPath(),
        };
    }

    private static string? SetAsideVersions(string root, string? running, Action<string> log)
    {
        string versions = Path.Combine(root, "versions");
        if (!Directory.Exists(versions) || new DirectoryInfo(versions).Attributes.HasFlag(FileAttributes.ReparsePoint))
        {
            return null;   // nothing, or a link: DeleteTree removes the link and never goes through it
        }
        List<(string From, string To)> moved = new();
        foreach (string folder in Directory.EnumerateDirectories(versions))
        {
            string name = Path.GetFileName(folder);
            if (name.StartsWith(".retiring-", StringComparison.Ordinal)
                || new DirectoryInfo(folder).Attributes.HasFlag(FileAttributes.ReparsePoint)
                || (running is not null && IsUnder(running, folder)))
            {
                continue;
            }
            string aside = Path.Combine(versions, $".retiring-{name}-{Guid.NewGuid():N}");
            try
            {
                Directory.Move(folder, aside);
                moved.Add((folder, aside));
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                log($"{folder} is in use: {exception.Message}");
                // Best effort: one folder that cannot go back must not strand the others.
                foreach ((string from, string to) in Enumerable.Reverse(moved))
                {
                    if (PlayerLayout.TryMoveDirectory(to, from) is Exception stuck)
                    {
                        log($"{to} could not be moved back to {from}: {stuck.Message}");
                    }
                }
                return $"Mattekar {name} is in use (a game or host running from it, or a file open in it). "
                       + RunningGame.CloseFirst;
            }
        }
        return null;
    }

    /// <summary>Remove a folder and everything in it except keep (and keep's parents). A link is
    /// removed, never followed; a read-only file is made writable first, and a sealed Local-set file
    /// (its DACL denies writes, not removal) is removed like any other.</summary>
    private static bool DeleteTree(string directory, string? keep, List<string> left)
    {
        if (!Directory.Exists(directory))
        {
            return true;
        }
        if (new DirectoryInfo(directory).Attributes.HasFlag(FileAttributes.ReparsePoint))
        {
            return TryDeleteDirectory(directory, left);   // the link itself, never its target
        }
        List<FileSystemInfo> entries;
        try
        {
            entries = new DirectoryInfo(directory).EnumerateFileSystemInfos("*", new EnumerationOptions
            {
                AttributesToSkip = 0,
                IgnoreInaccessible = false,
            }).ToList();
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            left.Add(directory);
            return false;
        }
        bool empty = true;
        foreach (FileSystemInfo entry in entries)
        {
            bool link = entry.Attributes.HasFlag(FileAttributes.ReparsePoint);
            if (keep is not null && (SamePath(entry.FullName, keep) || IsUnder(keep, entry.FullName)) && !link)
            {
                if (!SamePath(entry.FullName, keep))
                {
                    DeleteTree(entry.FullName, keep, left);
                }
                empty = false;
            }
            else if (entry is DirectoryInfo && !link)
            {
                empty &= DeleteTree(entry.FullName, keep, left);
            }
            else if (entry is DirectoryInfo)
            {
                empty &= TryDeleteDirectory(entry.FullName, left);
            }
            else
            {
                empty &= DeleteFile(entry.FullName, left);
            }
        }
        return empty && TryDeleteDirectory(directory, left);
    }

    private static bool DeleteFile(string path, List<string> left)
    {
        try
        {
            FileAttributes attributes = File.GetAttributes(path);
            if (attributes.HasFlag(FileAttributes.ReadOnly))
            {
                File.SetAttributes(path, attributes & ~FileAttributes.ReadOnly);
            }
            File.Delete(path);
            return true;
        }
        catch (FileNotFoundException)
        {
            return true;
        }
        catch (DirectoryNotFoundException)
        {
            return true;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            left.Add(path);
            return false;
        }
    }

    private static bool TryDeleteDirectory(string path, List<string> left)
    {
        try
        {
            Directory.Delete(path, recursive: false);
            return true;
        }
        catch (DirectoryNotFoundException)
        {
            return true;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            left.Add(path);
            return false;
        }
    }

    internal static bool SamePath(string left, string right) =>
        string.Equals(FullRoot(left), FullRoot(right), StringComparison.OrdinalIgnoreCase);

    /// <summary>Whether path is strictly inside directory.</summary>
    internal static bool IsUnder(string path, string directory) =>
        FullRoot(path).StartsWith(FullRoot(directory) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase);

    /// <summary>Programs running from the install (the front door, a host, the game, a setup), and
    /// Asheron's Call clients with Mattekar's bridge loaded from it; never this process.</summary>
    /// <param name="except">Processes that do not count: a move's own launchers.</param>
    public static IReadOnlyList<string> ProgramsUsing(string root, IReadOnlySet<int>? except = null)
    {
        root = FullRoot(root);
        List<string> found = new();
        foreach (Process process in Process.GetProcesses())
        {
            using (process)
            {
                if (process.Id == Environment.ProcessId || process.Id <= 4 || except?.Contains(process.Id) == true)
                {
                    continue;
                }
                string? image = ImagePath(process.Id);
                if (image is not null && IsUnder(image, root))
                {
                    found.Add($"{Path.GetFileName(image)} (process {process.Id})");
                }
                else if (process.ProcessName.Equals("acclient", StringComparison.OrdinalIgnoreCase)
                         && HasModuleUnder(process, root))
                {
                    found.Add($"acclient.exe (process {process.Id})");
                }
            }
        }
        return found;
    }

    /// <summary>Whether a client has a module loaded from the install. One this process cannot read
    /// (another user's, or elevated) counts: the bridge could be in it.</summary>
    private static bool HasModuleUnder(Process process, string root)
    {
        try
        {
            foreach (ProcessModule module in process.Modules)
            {
                if (IsUnder(module.FileName, root))
                {
                    return true;
                }
            }
            return false;
        }
        catch (Exception exception) when (exception is Win32Exception or InvalidOperationException
                                                     or NotSupportedException)
        {
            try
            {
                return !process.HasExited;
            }
            catch (Exception unreadable) when (unreadable is Win32Exception or InvalidOperationException)
            {
                return true;
            }
        }
    }

    internal static string? ImagePath(int processId)
    {
        const uint QueryLimitedInformation = 0x1000;
        IntPtr handle = OpenProcess(QueryLimitedInformation, false, (uint)processId);
        if (handle == IntPtr.Zero)
        {
            return null;
        }
        try
        {
            StringBuilder path = new(32768);
            int size = path.Capacity;
            return QueryFullProcessImageNameW(handle, 0, path, ref size) ? path.ToString(0, size) : null;
        }
        finally
        {
            CloseHandle(handle);
        }
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern IntPtr OpenProcess(uint access, [MarshalAs(UnmanagedType.Bool)] bool inherit, uint processId);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool QueryFullProcessImageNameW(IntPtr process, uint flags, StringBuilder name, ref int size);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CloseHandle(IntPtr handle);
}
