using System.IO;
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
    public const string LogFileName = "MattekarSetup.log";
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
            ?? (packaged is null ? DefaultRoot : DefaultRootFor(ChannelInstaller.StartingChannel(null, packaged)));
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

    /// <summary>Hold the root for one setup run; a second setup on the same root fails fast.</summary>
    public static FileStream Lock(string root)
    {
        Directory.CreateDirectory(root);
        try
        {
            return new FileStream(Path.Combine(root, LockFileName), FileMode.OpenOrCreate,
                                  FileAccess.ReadWrite, FileShare.None, 1, FileOptions.DeleteOnClose);
        }
        catch (IOException exception)
        {
            throw new IOException("another copy of Mattekar setup is already installing here", exception);
        }
    }

    /// <summary>The version current.json names, or null when there is none (or it is damaged).</summary>
    public static string? CurrentVersion(string root) => CurrentField(root, "version");

    /// <summary>The version the current one replaced (kept on disk; never retired), or null.</summary>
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
    /// it once current.json is written, RestoreFrontDoor puts it back if that fails.</summary>
    /// <returns>Where the previous front door was set aside (Mattekar.exe.old-&lt;guid&gt;: a
    /// fresh name each time, because front doors of games still running from an earlier update
    /// keep their own set-aside images locked), or null when nothing was replaced.</returns>
    public static string? PlaceFrontDoor(string root, string versionDirectory)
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
        string incoming = target + ".new";
        string? aside = null;
        File.Copy(source, incoming, overwrite: true);
        if (File.Exists(target))
        {
            aside = $"{target}.old-{Guid.NewGuid():N}";
            File.Move(target, aside);
        }
        try
        {
            File.Move(incoming, target);
        }
        catch (Exception) when (aside is not null && !File.Exists(target))
        {
            File.Move(aside, target);   // never leave the root without its launcher
            throw;
        }
        return aside;
    }

    /// <summary>The install committed: earlier front doors are no longer needed (a running one
    /// stays until its game exits; the front door deletes leftovers when it starts).</summary>
    public static void CommitFrontDoor(string root)
    {
        foreach (string old in Directory.EnumerateFiles(root, FrontDoorName + ".old*"))
        {
            TryDelete(old);
        }
    }

    /// <summary>The install did not commit: the previous front door goes back in place.</summary>
    public static void RestoreFrontDoor(string root, string? aside)
    {
        if (aside is not null && File.Exists(aside))
        {
            File.Move(aside, Path.Combine(root, FrontDoorName), overwrite: true);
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

    /// <summary>The player's update settings (update.json): where releases come from, the
    /// channel, whether launch-time checks run, a version they chose to skip, and whether the
    /// host loads their UI mods (ADR 0050; the Mods page's toggle).</summary>
    public sealed record UpdateSettings(string BaseUrl, string Channel, bool Checks, string? SkippedVersion,
                                        string? TrustKey, string? DatDirectory = null, bool Mods = true,
                                        IReadOnlyList<PlayerDatFolder>? DatFolders = null);

    public static UpdateSettings? ReadUpdateSettings(string root)
    {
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
            bool checks = !settings.TryGetProperty("checks", out JsonElement flag) || flag.ValueKind != JsonValueKind.False;
            string? skipped = Text("skipped_version");
            bool mods = !settings.TryGetProperty("mods", out JsonElement modsFlag) || modsFlag.ValueKind != JsonValueKind.False;
            IReadOnlyList<PlayerDatFolder>? folders = PlayerDatFolders.Read(settings);
            string? dat = folders is null ? Text("dat") : PlayerDatFolders.Default(folders)?.Path;
            return new UpdateSettings(baseUrl, channel, checks, PlayerRelease.IsVersion(skipped) ? skipped : null,
                                      Text("trust_key"), dat, mods, folders);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or InvalidDataException
                                                     or JsonException or InvalidOperationException)
        {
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
    /// loopback channel (the rehearsal), where setup accepts one at all.</summary>
    public static void RecordChannel(string root, Uri baseUri, string channel, byte[]? trustKey,
                                     string? datDirectory = null, string? unpatchedWorldSource = null)
    {
        UpdateSettings? earlier = ReadUpdateSettings(root);
        IReadOnlyList<PlayerDatFolder>? folders = datDirectory is null ? earlier?.DatFolders
            : PlayerDatFolders.RecordDefault(earlier?.DatFolders, datDirectory, unpatchedWorldSource);
        WriteUpdateSettings(root, new UpdateSettings(
            baseUri.AbsoluteUri, channel, earlier?.Checks ?? true,
            earlier?.Channel == channel ? earlier.SkippedVersion : null,
            trustKey is not null && ChannelInstaller.IsLoopback(baseUri) ? Convert.ToBase64String(trustKey) : null,
            datDirectory is null ? earlier?.DatDirectory : Path.GetFullPath(datDirectory),
            earlier?.Mods ?? true, folders));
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

    /// <summary>Hold the root for one setup run, or null when another setup (an update another
    /// launch started) holds it.</summary>
    public static FileStream? TryLock(string root)
    {
        try
        {
            return Lock(root);
        }
        catch (IOException)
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
        int seeded = 0;
        foreach (string stage in Directory.EnumerateDirectories(from))
        {
            string ready = Path.Combine(stage, "ready");
            string[] pair = { MapArtifactDownloader.PackFileName, MapArtifactDownloader.IdentityFileName };
            if (!pair.All(name => File.Exists(Path.Combine(ready, name))))
            {
                continue;
            }
            string target = Path.Combine(versionDirectory, "game", "map", "staging", Path.GetFileName(stage), "ready");
            if (Directory.Exists(target))
            {
                continue;
            }
            Directory.CreateDirectory(target);
            foreach (string name in pair)
            {
                ChannelInstaller.LinkOrCopy(Path.Combine(ready, name), Path.Combine(target, name));
            }
            seeded++;
        }
        return seeded;
    }

    /// <summary>Remove every version folder except those kept (current and previous). A folder
    /// is first renamed out of versions\ -- Windows refuses that while anything in it runs or is
    /// open (the game, its host, the runtime's install.lock) -- so a version in use is never
    /// half-deleted; it is simply tried again next time.</summary>
    public static IReadOnlyList<string> RetireVersions(string root, IEnumerable<string?> keep)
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
            try
            {
                Directory.Move(folder, aside);
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                continue;   // in use
            }
            TryDelete(folder + ".release.json");
            retired.Add(name);
        }
        // Remove what was set aside, now or by an earlier run that could not finish.
        foreach (string aside in Directory.EnumerateDirectories(versions, RetiringPrefix + "*"))
        {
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

    internal static void WriteAtomically(string path, byte[] bytes)
    {
        string temporary = path + ".tmp";
        using (FileStream stream = new(temporary, FileMode.Create, FileAccess.Write, FileShare.None))
        {
            stream.Write(bytes);
            stream.Flush(flushToDisk: true);
        }
        File.Move(temporary, path, overwrite: true);
    }

    private static bool SameBytes(string left, string right)
    {
        using FileStream a = File.OpenRead(left);
        using FileStream b = File.OpenRead(right);
        return a.Length == b.Length && SHA256.HashData(a).AsSpan().SequenceEqual(SHA256.HashData(b));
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
