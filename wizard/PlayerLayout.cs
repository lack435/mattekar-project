using System.IO;
using System.Runtime.ExceptionServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace ACSetupWizard;

/// <summary>
/// The ADR 0047 install root: %LocalAppData%\Mattekar-<channel> with the Mattekar.exe front door,
/// current.json (the commit point, written last), versions\ and cache\.
/// </summary>
public static class PlayerLayout
{
    public const string FrontDoorName = "Mattekar.exe";
    public const string CurrentFileName = "current.json";
    public const string LockFileName = "setup.lock";
    public const string BackgroundLockFileName = "background-update.lock";
    public const string LogFileName = "MattekarSetup.log";
    public const string PreviousLogFileName = "MattekarSetup.previous.log";
    public const string BackgroundLogFileName = "background-update.log";
    public const string PreviousBackgroundLogFileName = "background-update.previous.log";
    public const string FoldersLockFileName = "prepare-folders.lock";
    public const string FoldersLogFileName = "prepare-folders.log";
    public const string PreviousFoldersLogFileName = "prepare-folders.previous.log";
    public const string UpdateFileName = "update.json";
    /// <summary>The host the front door starts from a version's game\ folder.</summary>
    public const string HostName = "MattekarHost.exe";
    /// <summary>The player's optional host config at the root; setup never writes it (ADR 0047).</summary>
    public const string HostConfigName = "MattekarHost.cfg";
    /// <summary>A folder under versions\ being removed; never a version name.</summary>
    private const string RetiringPrefix = ".retiring-";

    public static string DefaultRoot => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Mattekar");

    /// <summary>Reuse the old root for its installed channel so existing launchers and settings
    /// survive. The optional legacy root lets the installer tests exercise this in a scratch folder.</summary>
    public static string DefaultRootFor(string channel, string? legacyRoot = null)
    {
        legacyRoot ??= DefaultRoot;
        return RecordedChannel(legacyRoot) == channel ? legacyRoot : ChannelRoot(legacyRoot, channel);
    }

    internal static string RootForInstalledCommand(string? root)
    {
        string? packaged = ChannelInstaller.PackagedChannelUrl();
        return root ?? RootOfVersionSetup(AppContext.BaseDirectory)
            ?? (packaged is null ? DefaultRoot : InstallFolder.RootFor(ChannelInstaller.StartingChannel(null, packaged)));
    }

    private static string ChannelRoot(string legacyRoot, string channel)
    {
        if (!PlayerRelease.Channels.Contains(channel))
        {
            throw new InvalidDataException($"not a release channel: {channel}");
        }
        return Uninstaller.FullRoot(legacyRoot) + "-" + channel;
    }

    internal static string? RecordedChannel(string root) => CurrentChannel(root) ?? ReadUpdateSettings(root)?.Channel;

    internal static string? DefaultRootChannel(string root) => PlayerRelease.Channels.FirstOrDefault(channel =>
        string.Equals(Uninstaller.FullRoot(root), ChannelRoot(DefaultRoot, channel), StringComparison.OrdinalIgnoreCase));

    internal static bool IsLegacyRoot(string root) =>
        string.Equals(Uninstaller.FullRoot(root), DefaultRoot, StringComparison.OrdinalIgnoreCase);

    internal static void RequireChannel(string root, string channel)
    {
        string? owner = RecordedChannel(root) ?? DefaultRootChannel(root);
        if (owner is not null && owner != channel)
        {
            throw new SetupRefusalException(
                $"{root} belongs to Mattekar ({PlayerRelease.ChannelTitle(owner)}). Choose a separate folder for {PlayerRelease.ChannelTitle(channel)}.");
        }
    }

    public static string VersionDirectory(string root, string version)
    {
        if (!PlayerRelease.IsVersion(version))
        {
            throw new InvalidDataException($"not a release version: {version}");
        }
        return Path.Combine(root, "versions", version);
    }

    public static string CacheDirectory(string root) => Path.Combine(root, "cache");

    /// <summary>The host in a version folder (see <see cref="HostName"/>), or null when it has
    /// none: such a release cannot be played.</summary>
    public static string? HostPath(string versionDirectory)
    {
        string host = Path.Combine(versionDirectory, "game", HostName);
        return File.Exists(host) ? host : null;
    }

    /// <summary>A version's verified release.json, kept beside (not inside) its folder, so it
    /// can never collide with a release path; a later version hardlinks from what it lists.</summary>
    public static string ReleaseManifestPath(string root, string version) =>
        VersionDirectory(root, version) + ".release.json";

    public static void WriteReleaseManifest(string root, string version, byte[] bytes) =>
        WriteAtomically(ReleaseManifestPath(root, version), bytes);

    internal static string? TryWriteReleaseManifest(string root, string version, byte[] bytes) =>
        CacheAccess.TryWriteFile(ReleaseManifestPath(root, version), bytes, out string? error) ? null : error;

    /// <summary>Hold the root for one setup run; a second setup on the same root fails fast. A
    /// setup.lock this account may not open -- left by a run as an administrator or another account
    /// that did not exit cleanly (#9054) -- is set aside once and the lock taken again. A running
    /// setup's lock is a sharing violation instead, and its open handle keeps it from being moved.</summary>
    public static FileStream Lock(string root)
    {
        Directory.CreateDirectory(root);
        string path = Path.Combine(root, LockFileName);
        try
        {
            return OpenLock(path);
        }
        catch (Exception denied) when (CacheAccess.IsAccessDenied(denied))
        {
            if (CacheAccess.SetAsideFile(path))
            {
                try
                {
                    return OpenLock(path);
                }
                catch (Exception again) when (CacheAccess.IsAccessDenied(again))
                {
                }
            }
            throw new SetupRefusalException(
                $"Setup cannot open {path}, which a run as an administrator or another account left behind "
                + $"({denied.Message}). Delete that file, then try again.");
        }
    }

    private static FileStream OpenLock(string path)
    {
        try
        {
            return new FileStream(path, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None, 1,
                                  FileOptions.DeleteOnClose);
        }
        catch (IOException exception) when (!CacheAccess.IsAccessDenied(exception))
        {
            throw new IOException("another copy of Mattekar setup is already installing here", exception);
        }
    }

    /// <summary>The version current.json names, or null when there is none (or it is damaged).</summary>
    public static string? CurrentVersion(string root) => CurrentField(root, "version");

    /// <summary>The version the current one replaced, or null. Its folder is retired once the update
    /// commits (RetireOlderVersions); the pointer stays for the release tooling.</summary>
    public static string? PreviousVersion(string root) => CurrentField(root, "previous");

    /// <summary>The channel the installed version came from (current.json), or null.</summary>
    public static string? CurrentChannel(string root)
    {
        try
        {
            using JsonDocument current = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(root, CurrentFileName)));
            string? channel = current.RootElement.TryGetProperty("channel", out JsonElement value)
                              && value.ValueKind == JsonValueKind.String ? value.GetString() : null;
            return channel is not null && PlayerRelease.Channels.Contains(channel) ? channel : null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or JsonException or InvalidOperationException)
        {
            return null;
        }
    }

    private static string? CurrentField(string root, string name)
    {
        try
        {
            using JsonDocument current = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(root, CurrentFileName)));
            string? version = current.RootElement.TryGetProperty(name, out JsonElement value)
                              && value.ValueKind == JsonValueKind.String ? value.GetString() : null;
            return PlayerRelease.IsVersion(version) ? version : null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or JsonException or InvalidOperationException)
        {
            return null;
        }
    }

    /// <summary>Copy the version's front door to the root. An existing one is renamed aside to
    /// Mattekar.exe.old first (Windows allows renaming a running image), so a running front door
    /// never blocks setup. The old copy stays until the install commits: CommitFrontDoor deletes
    /// it once current.json is written, RestoreFrontDoor puts it back if that fails. The new copy
    /// lands under a fresh Mattekar.exe.new-&lt;guid&gt; name, so a leftover from an interrupted run
    /// this account cannot overwrite never blocks it, and a front door that cannot be read
    /// (another account's, or one antivirus holds) is replaced rather than compared (#9054).</summary>
    /// <returns>Where the previous front door was set aside (Mattekar.exe.old-&lt;guid&gt;: a
    /// fresh name each time, because front doors of games still running from an earlier update
    /// keep their own set-aside images locked), or null when nothing was replaced.</returns>
    public static string? PlaceFrontDoor(string root, string versionDirectory, Action<string>? log = null)
    {
        string source = Path.Combine(versionDirectory, "setup", FrontDoorName);
        string target = Path.Combine(root, FrontDoorName);
        if (!File.Exists(source))
        {
            throw new FileNotFoundException("the release has no front door", source);
        }
        if (File.Exists(target) && SameBytes(source, target))
        {
            return null;
        }
        string incoming = $"{target}.new-{Guid.NewGuid():N}";
        string? aside = null;
        bool keepIncoming = false;
        try
        {
            File.Copy(source, incoming);
            if (File.Exists(target))
            {
                aside = $"{target}.old-{Guid.NewGuid():N}";
                MoveFile(target, aside);
            }
            try
            {
                MoveFile(incoming, target);
            }
            catch (Exception) when (aside is not null && !File.Exists(target))
            {
                // Never leave the root without its launcher; if nothing could be put back, the new copy
                // stays beside it rather than be deleted too.
                keepIncoming = !RestoreLauncher(aside, incoming, target, log);
                throw;
            }
        }
        finally
        {
            if (!keepIncoming)
            {
                TryDelete(incoming);
            }
        }
        return aside;
    }

    /// <summary>Put a launcher back at target after the new front door could not be moved there: the
    /// set-aside one moved back, else copied back, else a copy of the new one, each retried briefly.
    /// Each failure is logged, so the caller still reports the original one.</summary>
    /// <returns>Whether a launcher is at target again.</returns>
    private static bool RestoreLauncher(string aside, string incoming, string target, Action<string>? log)
    {
        foreach ((string from, bool move) in new[] { (aside, true), (aside, false), (incoming, false) })
        {
            Exception? refused = RetryRename(() =>
            {
                if (move)
                {
                    File.Move(from, target);
                }
                else
                {
                    File.Copy(from, target);
                }
            });
            if (refused is null)
            {
                return true;
            }
            log?.Invoke($"[wizard] could not put {Path.GetFileName(from)} back as {target}: {refused.Message}");
        }
        return false;
    }

    /// <summary>The install committed: earlier front doors (and new copies an interrupted run left)
    /// are no longer needed (a running one stays until its game exits; the front door deletes
    /// leftovers when it starts).</summary>
    public static void CommitFrontDoor(string root)
    {
        foreach (string old in Directory.EnumerateFiles(root, FrontDoorName + ".old*")
                     .Concat(Directory.EnumerateFiles(root, FrontDoorName + ".new*")))
        {
            TryDelete(old);
        }
    }

    /// <summary>The install did not commit: the previous front door goes back in place, retried
    /// briefly while antivirus or the indexer holds either file.</summary>
    public static void RestoreFrontDoor(string root, string? aside)
    {
        if (aside is not null && File.Exists(aside))
        {
            MoveFile(aside, Path.Combine(root, FrontDoorName), overwrite: true);
        }
    }

    /// <summary>Commit the install: current.json names the version (and the one it replaced,
    /// which retirement keeps). Written last, atomically.</summary>
    public static void WriteCurrent(string root, string channel, string version, string? previous = null)
    {
        if (!PlayerRelease.IsVersion(version) || !PlayerRelease.Channels.Contains(channel)
            || (previous is not null && (!PlayerRelease.IsVersion(previous) || previous == version)))
        {
            throw new InvalidDataException($"cannot record {channel} {version} as current");
        }
        // Canonical JSON, as the publisher writes (sorted keys, 2-space indent, trailing newline).
        string text = previous is null
            ? $"{{\n  \"channel\": \"{channel}\",\n  \"version\": \"{version}\"\n}}\n"
            : $"{{\n  \"channel\": \"{channel}\",\n  \"previous\": \"{previous}\",\n  \"version\": \"{version}\"\n}}\n";
        WriteAtomically(Path.Combine(root, CurrentFileName), Encoding.ASCII.GetBytes(text));
    }

    /// <summary>Channel-keyed default for background updates (#9913): on for the <c>test</c>
    /// channel, off for <c>beta</c> and <c>stable</c> until promoted (release-runbook "Risky
    /// features behind a switch"). Decided here in one place (mirrored in front_door.h); turning
    /// it on for beta later is a one-line change. An explicit player choice in <c>update.json</c>
    /// always wins on every channel.</summary>
    public static bool DefaultBackgroundUpdates(string channel) =>
        string.Equals(channel, "test", StringComparison.Ordinal);

    /// <summary>The player's update settings (update.json): where releases come from, the
    /// channel, whether launch-time checks run, a version they chose to skip, whether the
    /// host loads their UI mods (ADR 0050; the Mods page's toggle), and an optional explicit
    /// <c>background_updates</c> override (omitted until the player chooses, so switching
    /// channels follows the new channel's default).</summary>
    public sealed record UpdateSettings(string BaseUrl, string Channel, bool Checks, string? SkippedVersion,
                                        string? TrustKey, string? DatDirectory = null, bool Mods = true,
                                        IReadOnlyList<PlayerDatFolder>? DatFolders = null,
                                        bool? BackgroundUpdatesSetting = null)
    {
        public bool BackgroundUpdates => BackgroundUpdatesSetting ?? DefaultBackgroundUpdates(Channel);
    }

    public static UpdateSettings? ReadUpdateSettings(string root) => ReadUpdateSettings(root, out _);

    /// <param name="unreadable">update.json is there but could not be read (another account's, or
    /// held): what it says is unknown, so it must not be replaced (#9054). A missing or damaged file
    /// is not unreadable.</param>
    internal static UpdateSettings? ReadUpdateSettings(string root, out bool unreadable)
    {
        unreadable = false;
        try
        {
            using JsonDocument document = JsonDocument.Parse(File.ReadAllBytes(Path.Combine(root, UpdateFileName)));
            JsonElement settings = document.RootElement;
            string? Text(string name) => settings.TryGetProperty(name, out JsonElement value)
                                         && value.ValueKind == JsonValueKind.String ? value.GetString() : null;
            string? baseUrl = Text("base_url");
            string? channel = Text("channel");
            if (baseUrl is null || channel is null || !PlayerRelease.Channels.Contains(channel))
            {
                return null;
            }
            bool? backgroundUpdatesSetting = settings.TryGetProperty("background_updates", out JsonElement bgFlag)
                ? bgFlag.ValueKind switch
                {
                    JsonValueKind.True => true,
                    JsonValueKind.False => false,
                    _ => null,
                }
                : null;
            bool checks = !settings.TryGetProperty("checks", out JsonElement flag) || flag.ValueKind != JsonValueKind.False;
            string? skipped = Text("skipped_version");
            bool mods = !settings.TryGetProperty("mods", out JsonElement modsFlag) || modsFlag.ValueKind != JsonValueKind.False;
            IReadOnlyList<PlayerDatFolder>? folders = PlayerDatFolders.Read(settings);
            string? dat = folders is null ? Text("dat") : PlayerDatFolders.Default(folders)?.Path;
            return new UpdateSettings(baseUrl, channel, checks, PlayerRelease.IsVersion(skipped) ? skipped : null,
                                      Text("trust_key"), dat, mods, folders, backgroundUpdatesSetting);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException
                                                     or JsonException or InvalidOperationException)
        {
            unreadable = exception is UnauthorizedAccessException
                         || (exception is IOException
                             && exception is not (FileNotFoundException or DirectoryNotFoundException or InvalidDataException));
            return null;
        }
    }

    public static void WriteUpdateSettings(string root, UpdateSettings settings)
    {
        using MemoryStream buffer = new();
        using (Utf8JsonWriter writer = new(buffer, new JsonWriterOptions { Indented = true }))
        {
            // Sorted keys, as every other file setup and the publisher write.
            writer.WriteStartObject();
            if (settings.BackgroundUpdatesSetting is bool explicitBackgroundUpdates)
            {
                writer.WriteBoolean("background_updates", explicitBackgroundUpdates);
            }
            writer.WriteString("base_url", settings.BaseUrl);
            writer.WriteString("channel", settings.Channel);
            writer.WriteBoolean("checks", settings.Checks);
            writer.WriteString("dat", settings.DatFolders is null ? settings.DatDirectory
                : PlayerDatFolders.Default(settings.DatFolders)?.Path);
            if (settings.DatFolders is not null)
            {
                PlayerDatFolders.Write(writer, settings.DatFolders);
            }
            writer.WriteBoolean("mods", settings.Mods);
            if (settings.SkippedVersion is null) writer.WriteNull("skipped_version");
            else writer.WriteString("skipped_version", settings.SkippedVersion);
            if (settings.TrustKey is null) writer.WriteNull("trust_key");
            else writer.WriteString("trust_key", settings.TrustKey);
            writer.WriteEndObject();
        }
        string text = Encoding.UTF8.GetString(buffer.ToArray()).Replace("\r\n", "\n") + "\n";
        WriteAtomically(Path.Combine(root, UpdateFileName), Encoding.ASCII.GetBytes(text));
    }

    /// <summary>Record where this install came from and the DAT folder it was built from (an
    /// update rebuilds the Local set from it), keeping the player's own choices (checks on or
    /// off, a skipped version, mods on or off) from an earlier update.json. The trust key is recorded only for a
    /// loopback channel (the rehearsal), where setup accepts one at all. An update.json that cannot be
    /// read is left as it is, never replaced with defaults.</summary>
    /// <returns>Why nothing was recorded, or null.</returns>
    public static string? RecordChannel(string root, Uri baseUri, string channel, byte[]? trustKey,
                                        string? datDirectory = null, string? unpatchedWorldSource = null)
    {
        UpdateSettings? earlier = ReadUpdateSettings(root, out bool unreadable);
        if (unreadable)
        {
            return $"{Path.Combine(root, UpdateFileName)} could not be read, so it is left as it is";
        }
        IReadOnlyList<PlayerDatFolder>? folders = datDirectory is null ? earlier?.DatFolders
            : PlayerDatFolders.RecordDefault(earlier?.DatFolders, datDirectory, unpatchedWorldSource);
        try
        {
            WriteUpdateSettings(root, new UpdateSettings(
                baseUri.AbsoluteUri, channel, earlier?.Checks ?? true,
                earlier?.Channel == channel ? earlier.SkippedVersion : null,
                trustKey is not null && ChannelInstaller.IsLoopback(baseUri) ? Convert.ToBase64String(trustKey) : null,
                datDirectory is null ? earlier?.DatDirectory : Path.GetFullPath(datDirectory),
                earlier?.Mods ?? true, folders, earlier?.BackgroundUpdatesSetting));
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            // An update.json this account cannot replace (or one briefly held) keeps what it has; the
            // install itself goes on.
            return $"{Path.Combine(root, UpdateFileName)} could not be written ({exception.Message}), so it is left as it is";
        }
        return null;
    }

    /// <summary>The install root a setup runs in when it is a version's own copy
    /// (&lt;root&gt;\versions\&lt;version&gt;\setup\), else null.</summary>
    public static string? RootOfVersionSetup(string setupDirectory)
    {
        DirectoryInfo setup = new(Path.TrimEndingDirectorySeparator(Path.GetFullPath(setupDirectory)));
        DirectoryInfo? version = setup.Parent;
        DirectoryInfo? versions = version?.Parent;
        return setup.Name.Equals("setup", StringComparison.OrdinalIgnoreCase)
               && PlayerRelease.IsVersion(version?.Name)
               && versions?.Name.Equals("versions", StringComparison.OrdinalIgnoreCase) == true
            ? versions.Parent?.FullName : null;
    }

    /// <summary>Hold the root for one background updater run, or null when another background
    /// updater already runs for this root (e.g. multiboxing).</summary>
    public static FileStream? TryBackgroundLock(string root) => TryWorkerLock(root, BackgroundLockFileName);

    /// <summary>Hold the root for the one worker that prepares waiting game data folders, or null when it
    /// already runs. The game reads from this file whether it does.</summary>
    internal static FileStream? TryFoldersLock(string root) => TryWorkerLock(root, FoldersLockFileName);

    private static FileStream? TryWorkerLock(string root, string fileName)
    {
        try
        {
            Directory.CreateDirectory(root);
            return OpenLock(Path.Combine(root, fileName));
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    /// <summary>Hold the root for one setup run, or null when another setup (an update another
    /// launch started) holds it, or the lock cannot be taken at all (see <see cref="Lock"/>).</summary>
    public static FileStream? TryLock(string root) => TryLock(root, out _);

    /// <param name="refusal">When the lock cannot be taken although no setup holds it, what
    /// <see cref="Lock"/> tells the player to do; else null.</param>
    internal static FileStream? TryLock(string root, out string? refusal)
    {
        refusal = null;
        try
        {
            return Lock(root);
        }
        catch (SetupRefusalException exception)
        {
            refusal = exception.Message;
            return null;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    /// <summary>Hardlink the seed version's staged world-map pairs into the new version, so an
    /// unchanged map is revalidated where it stands instead of downloaded again.</summary>
    public static int SeedMap(string seedVersionDirectory, string versionDirectory)
    {
        string from = Path.Combine(seedVersionDirectory, "game", "map", "staging");
        if (!Directory.Exists(from))
        {
            return 0;
        }
        IEnumerable<string> stages;
        try
        {
            stages = Directory.EnumerateDirectories(from, "*", new EnumerationOptions
            {
                AttributesToSkip = FileAttributes.ReparsePoint,
                IgnoreInaccessible = true,
            }).ToArray();
        }
        catch (Exception error) when (CacheAccess.IsAccessDenied(error))
        {
            return 0;
        }
        int seeded = 0;
        string[] pair = { MapArtifactDownloader.PackFileName, MapArtifactDownloader.IdentityFileName };
        foreach (string stage in stages)
        {
            string ready = Path.Combine(stage, "ready");
            if (!pair.All(name => File.Exists(Path.Combine(ready, name))))
            {
                continue;
            }
            string target = Path.Combine(versionDirectory, "game", "map", "staging", Path.GetFileName(stage), "ready");
            if (Directory.Exists(target))
            {
                continue;
            }
            try
            {
                Directory.CreateDirectory(target);
                foreach (string name in pair)
                {
                    ChannelInstaller.LinkOrCopy(Path.Combine(ready, name), Path.Combine(target, name));
                }
                seeded++;
            }
            catch (Exception error) when (CacheAccess.IsAccessDenied(error))
            {
                CacheAccess.TryDeleteDirectory(target);
            }
        }
        return seeded;
    }

    /// <summary>Retire every version older than the current one (#8797). An update's own retirement
    /// cannot move one still in use, such as the build the earlier setup handed the update over from,
    /// or a game left running across more than one update. A version newer than the current one is
    /// kept: an unfinished update left it, and its files serve the next attempt. Nothing is retired
    /// without a readable current version, and current.json's "previous" pointer is left as it is.
    /// A version that alone has a waiting game data folder ready also stays (<see cref="WaitingFolders"/>).
    /// Also finishes any folder an earlier run set aside.</summary>
    public static IReadOnlyList<string> RetireOlderVersions(string root, Action<string>? log = null)
    {
        string? current = CurrentVersion(root);
        string versions = Path.Combine(root, "versions");
        if (current is null || !PlayerRelease.IsVersion(current) || !Directory.Exists(versions))
        {
            return [];
        }
        string?[] keep = Directory.EnumerateDirectories(versions).Select(Path.GetFileName)
            .Where(name => name is not null && PlayerRelease.IsVersion(name)
                           && PlayerRelease.CompareVersions(name, current) >= 0).ToArray();
        return RetireVersions(root, [.. keep, .. WaitingFolders.VersionsInUse(root)], log);
    }

    /// <summary>Remove every version folder except those kept (after an update, the current one). A folder
    /// is first renamed out of versions\ -- Windows refuses that while anything in it runs or is
    /// open (the game, its host, the runtime's install.lock) -- so a version in use is never
    /// half-deleted; it is simply tried again next time. A rename refused for a moment (antivirus
    /// or the indexer scanning a freshly written install, a process still exiting; #8147) is
    /// retried over about 1.5 s; a version still held after that is kept and `log` hears why.</summary>
    public static IReadOnlyList<string> RetireVersions(string root, IEnumerable<string?> keep, Action<string>? log = null)
    {
        string versions = Path.Combine(root, "versions");
        List<string> retired = new();
        if (!Directory.Exists(versions))
        {
            return retired;
        }
        HashSet<string> kept = new(keep.OfType<string>().Where(PlayerRelease.IsVersion), StringComparer.OrdinalIgnoreCase);
        foreach (string folder in Directory.EnumerateDirectories(versions))
        {
            string name = Path.GetFileName(folder);
            if (!PlayerRelease.IsVersion(name) || kept.Contains(name)
                || new DirectoryInfo(folder).Attributes.HasFlag(FileAttributes.ReparsePoint))
            {
                continue;
            }
            string aside = Path.Combine(versions, $"{RetiringPrefix}{name}-{Guid.NewGuid():N}");
            if (TryMoveDirectory(folder, aside) is Exception held)
            {
                log?.Invoke($"[wizard] could not retire {name} yet: {held.Message} (the next run retries)");
                continue;
            }
            TryDelete(folder + ".release.json");
            retired.Add(name);
        }
        // Remove what was set aside, now or by an earlier run that could not finish -- except the
        // installed version, which an uninstall whose rollback failed can leave set aside (#9054).
        string? current = CurrentVersion(root);
        foreach (string aside in Directory.EnumerateDirectories(versions, RetiringPrefix + "*").ToArray())
        {
            if (RetiringVersion(aside) is string name
                && (kept.Contains(name) || string.Equals(name, current, StringComparison.OrdinalIgnoreCase)))
            {
                string original = Path.Combine(versions, name);
                Exception? stuck = Directory.Exists(original)
                    ? new IOException($"{original} already exists")
                    : TryMoveDirectory(aside, original);
                log?.Invoke(stuck is null
                    ? $"[wizard] moved the installed {name} back from {Path.GetFileName(aside)}"
                    : $"[wizard] kept {aside}, which holds the installed {name}: {stuck.Message}");
                continue;
            }
            try
            {
                Directory.Delete(aside, recursive: true);
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                // A file still held; the next setup finishes it.
            }
        }
        return retired;
    }

    /// <summary>The version a .retiring-&lt;version&gt;-&lt;guid&gt; folder holds, or null.</summary>
    private static string? RetiringVersion(string aside)
    {
        string name = Path.GetFileName(aside);
        if (!name.StartsWith(RetiringPrefix, StringComparison.Ordinal))
        {
            return null;
        }
        name = name[RetiringPrefix.Length..];
        int dash = name.LastIndexOf('-');
        string version = dash > 0 ? name[..dash] : "";
        return PlayerRelease.IsVersion(version) ? version : null;
    }

    // The waits between rename attempts while a file or folder is held (about 1.5 s in all).
    private static readonly int[] RenameRetryDelaysMs = [100, 200, 400, 800];

    /// <summary>Rename the folder `from` to `to`, retrying a refusal briefly; null once moved, else
    /// the last refusal.</summary>
    internal static Exception? TryMoveDirectory(string from, string to) =>
        RetryRename(() => Directory.Move(from, to));

    /// <summary>File.Move, retrying a refusal briefly (antivirus or the indexer holding either file).</summary>
    private static void MoveFile(string from, string to, bool overwrite = false)
    {
        if (RetryRename(() => File.Move(from, to, overwrite)) is Exception refused)
        {
            ExceptionDispatchInfo.Throw(refused);
        }
    }

    private static Exception? RetryRename(Action rename)
    {
        for (int attempt = 0; ; attempt++)
        {
            try
            {
                rename();
                return null;
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                if (attempt >= RenameRetryDelaysMs.Length)
                {
                    return exception;
                }
                Thread.Sleep(RenameRetryDelaysMs[attempt]);
            }
        }
    }

    internal static void WriteAtomically(string path, byte[] bytes)
    {
        string temporary = $"{path}.{Guid.NewGuid():N}.tmp";
        try
        {
            using (FileStream stream = new(temporary, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            {
                stream.Write(bytes);
                stream.Flush(flushToDisk: true);
            }
            CacheAccess.ReplaceFile(temporary, path, restoreOnFailure: true);
        }
        finally
        {
            CacheAccess.TryDeleteFile(temporary);
        }
    }

    /// <summary>Whether both files hold the same bytes; one that cannot be read counts as
    /// different, so it is replaced.</summary>
    private static bool SameBytes(string left, string right)
    {
        try
        {
            using FileStream a = File.OpenRead(left);
            using FileStream b = File.OpenRead(right);
            return a.Length == b.Length && SHA256.HashData(a).AsSpan().SequenceEqual(SHA256.HashData(b));
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static void TryDelete(string path)
    {
        try
        {
            File.Delete(path);
        }
        catch (IOException)
        {
            // Still running (an old front door); a later setup or update removes it.
        }
        catch (UnauthorizedAccessException)
        {
        }
    }
}
