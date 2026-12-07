using ACSetupWizard;

internal static partial class Program
{
    private const string HandoffChannel = "https://cdn.example.test/player/channels/stable.json";

    // #3771: the installed setup stages the offered release's setup\ -- linking what it already
    // has, downloading and verifying the rest -- and hands the update to it.
    private static async Task HandoffStagesTheOfferedSetup()
    {
        byte[] runtime = PatternBytes(5000, 11);
        SyntheticRelease installed = new(new Dictionary<string, byte[]>
        {
            ["game/MattekarHost.exe"] = PatternBytes(900, 12), ["setup/MattekarSetup.exe"] = PatternBytes(800, 13),
            ["setup/runtime.dll"] = runtime,
        }, "2026.10.30.1", updaterSchema: PlayerRelease.UpdaterSchema);
        byte[] newSetup = PatternBytes(800, 14);
        SyntheticRelease offered = new(new Dictionary<string, byte[]>
        {
            ["game/MattekarHost.exe"] = PatternBytes(900, 15), ["setup/MattekarSetup.exe"] = newSetup,
            ["setup/runtime.dll"] = runtime,
        }, "2026.11.01.1", updaterSchema: PlayerRelease.UpdaterSchema);

        using TestDirectory root = new();
        ReleasePlan current = await InstallAsync(root.Path, installed, seed: null);
        PlayerLayout.WriteReleaseManifest(root.Path, current.Pointer.Version, current.ReleaseBytes);
        InstallSeed seed = ChannelInstaller.LoadSeed(root.Path, current.Pointer.Version)
            ?? throw new InvalidOperationException("no seed from the installed version");

        FixtureHandler handler = new(offered.Hosted, "/player/");
        using HttpClient http = new(handler);
        ChannelInstaller installer = new(http);
        (Uri baseUri, ChannelPointer pointer) = await installer.FetchPointerAsync(
            HandoffChannel, offered.PublicKey, CancellationToken.None);
        Equal(PlayerRelease.Sha256Hex(offered.UpdaterBytes!), pointer.Updater, "the pointer signs the updater");
        (string entry, DownloadSummary staged) = await UpdateHandoff.StageAsync(
            installer, baseUri, pointer, root.Path, seed, CancellationToken.None);
        string staging = UpdateHandoff.StagingDirectory(root.Path, "2026.11.01.1");
        Equal(Path.Combine(staging, "MattekarSetup.exe"), entry, "the entry is staged under updater\\<version>");
        SequenceEqual(newSetup, File.ReadAllBytes(entry), "the offered setup, not the installed one");
        Equal(1, handler.ObjectRequests, "only the changed setup file is downloaded");
        Equal((1, 1), (staged.Fetched, staged.Linked), "one downloaded, one linked");
        True(LinkCount(Path.Combine(staging, "runtime.dll")) >= 2, "an unchanged setup file is linked");
        False(File.Exists(Path.Combine(staging, "MattekarHost.exe")), "only setup\\ is staged");

        // An intact staging is kept; a stale one for another version is removed.
        string stale = UpdateHandoff.StagingDirectory(root.Path, "2026.10.31.1");
        Directory.CreateDirectory(stale);
        handler.ObjectRequests = 0;
        await UpdateHandoff.StageAsync(installer, baseUri, pointer, root.Path, seed, CancellationToken.None);
        Equal(0, handler.ObjectRequests, "a second stage fetches nothing");
        False(Directory.Exists(stale), "a stale staging is removed");

        // Started the frozen way: <entry> --apply-update <version> --root <root>.
        System.Diagnostics.ProcessStartInfo start = UpdateHandoff.StartInfo(entry, root.Path, "2026.11.01.1", auto: false);
        Equal($"--apply-update|2026.11.01.1|--root|{root.Path}", string.Join("|", start.ArgumentList), "hand-off arguments");
        Equal("--auto", UpdateHandoff.StartInfo(entry, root.Path, "2026.11.01.1", auto: true).ArgumentList[^1],
              "a headless check hands off headless");

        UpdateHandoff.RemoveStaged(root.Path);
        False(Directory.Exists(UpdateHandoff.StagingRoot(root.Path)), "staging is removed after the hand-off");

        // A server that sends the wrong bytes never produces a setup to run.
        using TestDirectory other = new();
        FixtureHandler lying = new(offered.Hosted, "/player/") { Damage = "flip" };
        using HttpClient lyingHttp = new(lying);
        await ThrowsAsync<IOException>(() => UpdateHandoff.StageAsync(
            new ChannelInstaller(lyingHttp), baseUri, pointer, other.Path, null, CancellationToken.None));
        False(File.Exists(Path.Combine(UpdateHandoff.StagingDirectory(other.Path, "2026.11.01.1"), "MattekarSetup.exe")),
              "no unverified setup");
    }

    // The updater document is trusted only through the signed pointer, and one written for a newer
    // setup says so to the player instead of failing every launch in silence.
    private static Task UpdaterDocumentIsCheckedAgainstThePointer()
    {
        Dictionary<string, byte[]> files = new()
        {
            ["game/MattekarHost.exe"] = PatternBytes(300, 21), ["setup/MattekarSetup.exe"] = PatternBytes(300, 22),
        };
        SyntheticRelease release = new(files, "2026.11.01.2", updaterSchema: PlayerRelease.UpdaterSchema);
        ChannelPointer pointer = PlayerRelease.VerifyChannel(release.Hosted["channels/stable.json"], release.PublicKey, "stable");
        UpdaterManifest parsed = PlayerRelease.ParseUpdater(release.UpdaterBytes!, pointer);
        Equal("MattekarSetup.exe", parsed.Entry, "entry");
        Equal("MattekarSetup.exe", parsed.Files.Single().Path, "only setup\\ files, relative to it");

        byte[] edited = [.. release.UpdaterBytes!, (byte)' '];
        Contains("does not match the signed pointer",
                 Throws<InvalidDataException>(() => PlayerRelease.ParseUpdater(edited, pointer)).Message, "edited");
        Contains("does not match the signed pointer",
                 Throws<InvalidDataException>(() => PlayerRelease.ParseUpdater(release.UpdaterBytes!, pointer with { Updater = null })).Message,
                 "a pointer naming no updater");

        SyntheticRelease future = new(files, "2026.11.01.3", updaterSchema: "mattekar.player-updater.v2");
        ChannelPointer futurePointer = PlayerRelease.VerifyChannel(future.Hosted["channels/stable.json"], future.PublicKey, "stable");
        Contains("needs a newer Mattekar setup",
                 Throws<NewerSetupNeededException>(() => PlayerRelease.ParseUpdater(future.UpdaterBytes!, futurePointer)).Message,
                 "an updater for a newer setup");

        SyntheticRelease noEntry = new(files, "2026.11.01.4", updaterSchema: PlayerRelease.UpdaterSchema,
                                       updaterEntry: "Elsewhere.exe");
        ChannelPointer noEntryPointer = PlayerRelease.VerifyChannel(noEntry.Hosted["channels/stable.json"], noEntry.PublicKey, "stable");
        Contains("entry is not one of its files",
                 Throws<InvalidDataException>(() => PlayerRelease.ParseUpdater(noEntry.UpdaterBytes!, noEntryPointer)).Message,
                 "an entry outside the document");

        // A release from before updaters names none: the installed setup updates in-process.
        SyntheticRelease older = new(files, "2026.10.26.2");
        Equal(null, PlayerRelease.VerifyChannel(older.Hosted["channels/stable.json"], older.PublicKey, "stable").Updater,
              "no updater before #3771");
        return Task.CompletedTask;
    }
}
