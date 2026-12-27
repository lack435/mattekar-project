using System.Runtime.InteropServices;
using System.Text;
using ACSetupWizard;

internal static partial class Program
{
    // A newer release hardlinks what the installed one already has, and only fetches the rest.
    private static async Task NewerReleaseLinksFromTheInstalledOne()
    {
        byte[] shared = PatternBytes(4000, 3);
        byte[] changedOld = PatternBytes(3000, 5);
        byte[] changedNew = PatternBytes(3000, 7);
        SyntheticRelease first = new(new Dictionary<string, byte[]>
        {
            ["game/shared.bin"] = shared, ["game/changed.bin"] = changedOld, ["setup/Mattekar.exe"] = shared[..100],
        }, "2026.09.26.1");
        SyntheticRelease second = new(new Dictionary<string, byte[]>
        {
            ["game/shared.bin"] = shared, ["game/moved/shared-copy.bin"] = shared,
            ["game/changed.bin"] = changedNew, ["setup/Mattekar.exe"] = shared[..100],
        }, "2026.09.26.2");

        using TestDirectory root = new();
        ReleasePlan firstPlan = await InstallAsync(root.Path, first, seed: null);
        PlayerLayout.WriteReleaseManifest(root.Path, firstPlan.Pointer.Version, firstPlan.ReleaseBytes);
        InstallSeed seed = ChannelInstaller.LoadSeed(root.Path, firstPlan.Pointer.Version)
            ?? throw new InvalidOperationException("no seed from the installed version");

        FixtureHandler handler = new(second.Hosted, "/player/");
        using HttpClient http = new(handler);
        ChannelInstaller installer = new(http);
        ReleasePlan plan = await installer.FetchAsync("https://cdn.example.test/player/channels/stable.json",
                                                      second.PublicKey, CancellationToken.None);
        string versionDir = PlayerLayout.VersionDirectory(root.Path, plan.Pointer.Version);
        Equal(3000L, ChannelInstaller.MissingBytes(plan.Release, versionDir, seed), "only the changed file is missing");
        InstallSeed gone = seed with { PathBySha256 = seed.PathBySha256.ToDictionary(
            pair => pair.Key, pair => pair.Value + ".missing") };
        Equal(plan.Release.SizeBytes, ChannelInstaller.MissingBytes(plan.Release, versionDir, gone),
              "a seed whose files are gone discounts nothing");
        // An interrupted download can leave a complete-looking but wrong target.
        string existing = ChannelInstaller.TargetPath(versionDir, "game/shared.bin");
        Directory.CreateDirectory(Path.GetDirectoryName(existing)!);
        File.WriteAllBytes(existing, new byte[shared.Length]);
        DownloadSummary summary = await installer.DownloadAsync(plan, versionDir, 2, CancellationToken.None, seed);
        Equal(1, summary.Fetched, "only the changed object is downloaded");
        Equal(1, handler.ObjectRequests, "one object request");
        Equal(3, summary.Linked, "shared files are linked, not downloaded");
        SequenceEqual(shared, File.ReadAllBytes(existing), "the bad target is replaced by verified bytes");
        string oldShared = ChannelInstaller.TargetPath(seed.VersionDirectory, "game/shared.bin");
        True(LinkCount(oldShared) >= 3, "the installed file and both new paths are one file");
        SequenceEqual(changedOld, File.ReadAllBytes(ChannelInstaller.TargetPath(seed.VersionDirectory, "game/changed.bin")),
                      "the installed version is untouched");
        SequenceEqual(changedNew, File.ReadAllBytes(ChannelInstaller.TargetPath(versionDir, "game/changed.bin")),
                      "the new version has its own bytes");

        // A damaged seed file is never trusted: it is downloaded instead, and the seed is not written.
        using TestDirectory other = new();
        string damagedSeedDir = PlayerLayout.VersionDirectory(other.Path, "2026.09.26.1");
        Directory.CreateDirectory(Path.Combine(damagedSeedDir, "game"));
        File.WriteAllBytes(Path.Combine(damagedSeedDir, "game", "shared.bin"), new byte[shared.Length]);
        InstallSeed damaged = new("2026.09.26.1", damagedSeedDir, seed.MapManifest,
                                  new Dictionary<string, string> { [PlayerRelease.Sha256Hex(shared)] = Path.Combine(damagedSeedDir, "game", "shared.bin") });
        handler.ObjectRequests = 0;
        string fresh = PlayerLayout.VersionDirectory(other.Path, plan.Pointer.Version);
        DownloadSummary repaired = await installer.DownloadAsync(plan, fresh, 1, CancellationToken.None, damaged);
        Equal(3, repaired.Fetched, "the damaged object and the two the seed lacks are downloaded");
        SequenceEqual(shared, File.ReadAllBytes(ChannelInstaller.TargetPath(fresh, "game/shared.bin")), "correct bytes");
        True(File.ReadAllBytes(Path.Combine(damagedSeedDir, "game", "shared.bin")).All(value => value == 0),
             "the damaged seed was replaced by rename, never written through the link");
    }

    private static Task MapPairsAreSeededFromTheInstalledVersion()
    {
        using TestDirectory root = new();
        string oldVersion = PlayerLayout.VersionDirectory(root.Path, "2026.09.26.1");
        string newVersion = PlayerLayout.VersionDirectory(root.Path, "2026.09.26.2");
        string ready = Path.Combine(oldVersion, "game", "map", "staging", "abc", "ready");
        Directory.CreateDirectory(ready);
        File.WriteAllBytes(Path.Combine(ready, MapArtifactDownloader.PackFileName), [1, 2, 3]);
        File.WriteAllBytes(Path.Combine(ready, MapArtifactDownloader.IdentityFileName), [4]);
        Directory.CreateDirectory(Path.Combine(oldVersion, "game", "map", "staging", "half", "ready"));  // incomplete
        Equal(1, PlayerLayout.SeedMap(oldVersion, newVersion), "one complete pair seeded");
        string seeded = Path.Combine(newVersion, "game", "map", "staging", "abc", "ready", MapArtifactDownloader.PackFileName);
        SequenceEqual([1, 2, 3], File.ReadAllBytes(seeded), "pack linked");
        True(LinkCount(seeded) == 2, "a hardlink, not a copy");
        Equal(0, PlayerLayout.SeedMap(oldVersion, newVersion), "an existing staged pair is left alone");
        return Task.CompletedTask;
    }

    private static Task UpdateSettingsAndCurrentRecordPreviousAndChannel()
    {
        using TestDirectory root = new();
        Equal(null, PlayerLayout.ReadUpdateSettings(root.Path), "no settings yet");
        Uri loopback = new("http://127.0.0.1:18765/player/");
        PlayerLayout.RecordChannel(root.Path, loopback, "stable", [1, 2, 3]);
        PlayerLayout.UpdateSettings settings = PlayerLayout.ReadUpdateSettings(root.Path)!;
        Equal("http://127.0.0.1:18765/player/", settings.BaseUrl, "base url");
        True(settings.Checks, "checks default on");
        False(settings.BackgroundUpdates, "background updates default off on stable");
        Equal(null, settings.BackgroundUpdatesSetting, "no explicit override recorded yet");
        Equal("AQID", settings.TrustKey, "loopback trust key recorded");
        Equal("{\n  \"base_url\": \"http://127.0.0.1:18765/player/\",\n  \"channel\": \"stable\",\n  \"checks\": true,\n"
              + "  \"dat\": null,\n  \"mods\": true,\n  \"skipped_version\": null,\n  \"trust_key\": \"AQID\"\n}\n",
              File.ReadAllText(Path.Combine(root.Path, PlayerLayout.UpdateFileName)), "canonical update.json");

        // Switching channels with no explicit choice follows the new channel's default (test=on, beta=off).
        PlayerLayout.RecordChannel(root.Path, loopback, "test", [1, 2, 3]);
        True(PlayerLayout.ReadUpdateSettings(root.Path)!.BackgroundUpdates, "test channel defaults on");
        PlayerLayout.RecordChannel(root.Path, loopback, "beta", [1, 2, 3]);
        False(PlayerLayout.ReadUpdateSettings(root.Path)!.BackgroundUpdates, "switching test->beta follows beta default");

        // The player's own choices survive a re-install and channel change; a hosted channel never records a key.
        PlayerLayout.WriteUpdateSettings(root.Path, settings with
        {
            Checks = false,
            BackgroundUpdatesSetting = true,
            SkippedVersion = "2026.09.27.1",
        });
        PlayerLayout.RecordChannel(root.Path, new Uri("https://cdn.example.test/player/"), "stable", [1, 2, 3]);
        settings = PlayerLayout.ReadUpdateSettings(root.Path)!;
        False(settings.Checks, "checks-off kept");
        True(settings.BackgroundUpdates, "explicit background-updates-on kept on stable");
        Equal("2026.09.27.1", settings.SkippedVersion, "skipped version kept");
        Equal(null, settings.TrustKey, "no trust key for a hosted channel");

        foreach ((string? identity, string expectedId) in new (string?, string)[]
                 { ("2072-982-994", "retail"), ("2072-982-1000", "legacy"), (null, "legacy") })
        {
            string existingPath = Path.Combine(root.Path, "Asheron's Call DATs");
            PlayerLayout.WriteUpdateSettings(root.Path, settings with { DatDirectory = existingPath });
            Equal(null, PlayerLayout.ReadUpdateSettings(root.Path)!.DatFolders, "legacy settings have one field");
            PlayerLayout.RecordChannel(root.Path, new Uri(settings.BaseUrl), "stable", null, existingPath, identity);
            PlayerLayout.UpdateSettings migrated = PlayerLayout.ReadUpdateSettings(root.Path)!;
            Equal(expectedId, migrated.DatFolders!.Single().Id, "migrated folder has the expected default id");
            Equal(existingPath, migrated.DatDirectory, "migration keeps the original path");

            PlayerDatFolder extra = new("custom", "Custom Server", Path.Combine(root.Path, "custom"));
            PlayerLayout.WriteUpdateSettings(root.Path, migrated with { DatFolders = [.. migrated.DatFolders!, extra] });
            PlayerLayout.RecordChannel(root.Path, new Uri(settings.BaseUrl), "stable", null, existingPath, identity);
            PlayerLayout.UpdateSettings reread = PlayerLayout.ReadUpdateSettings(root.Path)!;
            Equal(extra, reread.DatFolders!.Single(folder => folder.Id == extra.Id), "update keeps custom folders");
            Equal(existingPath, reread.DatDirectory, "the named custom folder does not replace the default");
        }

        PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.26.2", "2026.09.26.1");
        Equal("{\n  \"channel\": \"stable\",\n  \"previous\": \"2026.09.26.1\",\n  \"version\": \"2026.09.26.2\"\n}\n",
              File.ReadAllText(Path.Combine(root.Path, PlayerLayout.CurrentFileName)), "current.json with previous");
        Equal("2026.09.26.1", PlayerLayout.PreviousVersion(root.Path), "previous version");
        Throws<InvalidDataException>(() => PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.26.2", "2026.09.26.2"));

        True(PlayerRelease.CompareVersions("2026.09.26.10", "2026.09.26.9") > 0, "numeric build order");
        True(PlayerRelease.CompareVersions("2026.09.26.9", "2026.10.01.1") < 0, "date order");
        Equal(0, PlayerRelease.CompareVersions("2026.09.26.1", "2026.09.26.1"), "equal");
        return Task.CompletedTask;
    }

    // The retained host reads the game folder from update.json and accepts primitive values only.
    private static Task UpdateJsonRecordsTheGameFolderAsWritten()
    {
        using TestDirectory root = new();
        PlayerLayout.RecordChannel(root.Path, new Uri("https://example.test/player/"), "stable", null,
                                   @"C:\Turbine\Asheron's Call");
        using System.Text.Json.JsonDocument settings = System.Text.Json.JsonDocument.Parse(
            File.ReadAllText(Path.Combine(root.Path, PlayerLayout.UpdateFileName)));
        foreach (var property in settings.RootElement.EnumerateObject())
        {
            Equal(true, property.Value.ValueKind is System.Text.Json.JsonValueKind.String or
                System.Text.Json.JsonValueKind.Null or System.Text.Json.JsonValueKind.True or
                System.Text.Json.JsonValueKind.False, $"retained host can skip {property.Name}");
        }
        Equal(@"C:\Turbine\Asheron's Call", settings.RootElement.GetProperty("dat").GetString(), "host mirror");
        Equal(@"C:\Turbine\Asheron's Call", PlayerLayout.ReadUpdateSettings(root.Path)!.DatDirectory, "read back");
        return Task.CompletedTask;
    }

    private static Task RetirementKeepsCurrentPreviousAndVersionsInUse()
    {
        using TestDirectory root = new();
        string[] versions = { "2026.09.26.1", "2026.09.26.2", "2026.09.26.3", "2026.09.26.4" };
        foreach (string version in versions)
        {
            string game = Path.Combine(PlayerLayout.VersionDirectory(root.Path, version), "game");
            Directory.CreateDirectory(game);
            File.WriteAllBytes(Path.Combine(game, "file.bin"), [1]);
            PlayerLayout.WriteReleaseManifest(root.Path, version, [1]);
        }
        Directory.CreateDirectory(Path.Combine(root.Path, "versions", "not-a-version"));
        // A running game holds files open in its version (the runtime's install.lock, for one).
        string held = Path.Combine(PlayerLayout.VersionDirectory(root.Path, "2026.09.26.2"), "game", "file.bin");
        IReadOnlyList<string> retired;
        List<string> log = new();
        using (FileStream running = new(held, FileMode.Open, FileAccess.ReadWrite, FileShare.Read))
        {
            retired = PlayerLayout.RetireVersions(root.Path, ["2026.09.26.4", "2026.09.26.3"], log.Add);
        }
        Equal("2026.09.26.1", string.Join(",", retired), "only the unused old version retired");
        Equal(1, log.Count, "a version still held past the retries is logged");
        True(log[0].StartsWith("[wizard] could not retire 2026.09.26.2 yet: ")
             && log[0].EndsWith(" (the next run retries)"), $"the skip names the version and why: {log[0]}");
        False(Directory.Exists(PlayerLayout.VersionDirectory(root.Path, "2026.09.26.1")), "its folder is gone");
        False(File.Exists(PlayerLayout.ReleaseManifestPath(root.Path, "2026.09.26.1")), "and its manifest");
        True(File.Exists(held), "a version in use is untouched, not half-deleted");
        True(Directory.Exists(Path.Combine(root.Path, "versions", "not-a-version")), "unknown folders are left alone");
        False(Directory.EnumerateDirectories(Path.Combine(root.Path, "versions"), ".retiring-*").Any(), "nothing left aside");
        Equal("2026.09.26.2", string.Join(",", PlayerLayout.RetireVersions(root.Path, ["2026.09.26.4", "2026.09.26.3"])),
              "retired once no longer in use");
        return Task.CompletedTask;
    }

    // An update from A to B leaves only versions\B (#8797). The setup that handed the update over
    // still runs from A, so the commit's retirement skips A and the next launch's check retires it;
    // a failed update (B never current) leaves A as it was.
    private static Task AnUpdateLeavesOnlyTheCurrentVersion()
    {
        using TestDirectory root = new();
        const string Z = "2026.09.26.1", A = "2026.09.26.2", B = "2026.09.26.3", C = "2026.09.26.4";
        foreach (string version in new[] { Z, A, B })
        {
            string game = Path.Combine(PlayerLayout.VersionDirectory(root.Path, version), "game");
            Directory.CreateDirectory(game);
            File.WriteAllBytes(Path.Combine(game, "file.bin"), [1]);
            PlayerLayout.WriteReleaseManifest(root.Path, version, [1]);
        }
        string versions = Path.Combine(root.Path, "versions");
        string[] Installed() => Directory.EnumerateDirectories(versions).Select(path => Path.GetFileName(path)).Order().ToArray();

        Equal(0, PlayerLayout.RetireOlderVersions(root.Path).Count, "no current.json: nothing is retired");
        Equal(3, Installed().Length, "every version is still there");

        // A failed update to B: A is still current (its previous is Z), and B's partial files stay
        // for the next attempt.
        PlayerLayout.WriteCurrent(root.Path, "stable", A, Z);
        Equal(Z, string.Join(",", PlayerLayout.RetireOlderVersions(root.Path)), "only the replaced Z goes");
        Equal($"{A},{B}", string.Join(",", Installed()), "the current A and the unfinished B are intact");

        // B commits while the setup that handed the update over still runs from A.
        PlayerLayout.WriteCurrent(root.Path, "stable", B, A);
        string held = Path.Combine(PlayerLayout.VersionDirectory(root.Path, A), "game", "file.bin");
        List<string> log = new();
        using (FileStream handingOver = new(held, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            Equal(0, PlayerLayout.RetireVersions(root.Path, [B], log.Add).Count, "the commit cannot move A yet");
            Equal(0, PlayerLayout.RetireOlderVersions(root.Path, log.Add).Count, "nor while it still runs");
        }
        Equal(2, log.Count, "each skip is logged");
        True(File.Exists(held), "A is untouched while in use");
        Equal(A, string.Join(",", PlayerLayout.RetireOlderVersions(root.Path)), "the next launch retires A");
        Equal(B, string.Join(",", Installed()), "only the current version is left");
        False(File.Exists(PlayerLayout.ReleaseManifestPath(root.Path, A)), "with A's manifest");
        Equal(A, PlayerLayout.PreviousVersion(root.Path), "current.json still records what B replaced");
        Equal(0, PlayerLayout.RetireOlderVersions(root.Path).Count, "a steady install retires nothing more");

        // Retirement never takes a version newer than the current one.
        Directory.CreateDirectory(PlayerLayout.VersionDirectory(root.Path, C));
        Equal(0, PlayerLayout.RetireOlderVersions(root.Path).Count, "an unfinished newer version is kept");
        True(Directory.Exists(PlayerLayout.VersionDirectory(root.Path, C)), "C is still there");

        // A build held across two updates (a game left running on B while C and then D commit) is
        // still retired at the next launch, although "previous" has moved past it.
        const string D = "2026.09.26.5";
        Directory.CreateDirectory(Path.Combine(PlayerLayout.VersionDirectory(root.Path, B), "game"));
        Directory.CreateDirectory(PlayerLayout.VersionDirectory(root.Path, D));
        PlayerLayout.WriteCurrent(root.Path, "stable", D, C);
        Equal($"{B},{C}", string.Join(",", PlayerLayout.RetireOlderVersions(root.Path)), "every older version goes");
        Equal(D, string.Join(",", Installed()), "only D is left");
        return Task.CompletedTask;
    }

    // A version held only for a moment (antivirus scanning a fresh install; #8147) still retires.
    // #9054: an uninstall whose rollback could not move the installed version back leaves it as
    // .retiring-<version>-<guid>; retirement puts it back instead of deleting it.
    private static Task RetirementRestoresTheInstalledVersionSetAside()
    {
        using TestDirectory root = new();
        const string A = "2026.09.26.2", B = "2026.09.26.3";
        string versions = Path.Combine(root.Path, "versions");
        string stranded = Path.Combine(versions, $".retiring-{B}-x");
        Directory.CreateDirectory(Path.Combine(stranded, "game"));
        File.WriteAllBytes(Path.Combine(stranded, "game", "file.bin"), [1]);
        Directory.CreateDirectory(Path.Combine(versions, $".retiring-{A}-y"));
        PlayerLayout.WriteCurrent(root.Path, "stable", B, A);
        List<string> log = new();
        Equal(0, PlayerLayout.RetireOlderVersions(root.Path, log.Add).Count, "nothing else to retire");
        True(File.Exists(Path.Combine(PlayerLayout.VersionDirectory(root.Path, B), "game", "file.bin")),
             "the installed B is moved back");
        False(Directory.EnumerateDirectories(versions, ".retiring-*").Any(), "a set-aside A is still removed");

        // With B already in place, another set-aside copy of it is kept, never deleted.
        Directory.CreateDirectory(stranded);
        PlayerLayout.RetireOlderVersions(root.Path, log.Add);
        True(Directory.Exists(stranded), "kept while B's name is taken");
        Equal(2, log.Count, "both are logged");
        return Task.CompletedTask;
    }

    private static async Task RetirementWaitsOutABriefHold()
    {
        using TestDirectory root = new();
        foreach (string version in new[] { "2026.09.26.1", "2026.09.26.2", "2026.09.26.3" })
        {
            string game = Path.Combine(PlayerLayout.VersionDirectory(root.Path, version), "game");
            Directory.CreateDirectory(game);
            File.WriteAllBytes(Path.Combine(game, "file.bin"), [1]);
        }
        string held = Path.Combine(PlayerLayout.VersionDirectory(root.Path, "2026.09.26.1"), "game", "file.bin");
        FileStream scanner = new(held, FileMode.Open, FileAccess.Read, FileShare.Read);
        Task release = Task.Delay(250).ContinueWith(_ => scanner.Dispose());
        List<string> log = new();
        IReadOnlyList<string> retired = PlayerLayout.RetireVersions(root.Path, ["2026.09.26.3", "2026.09.26.2"], log.Add);
        await release;
        Equal("2026.09.26.1", string.Join(",", retired), "retired once the brief hold let go");
        Equal(0, log.Count, "nothing to report");
        False(Directory.Exists(PlayerLayout.VersionDirectory(root.Path, "2026.09.26.1")), "its folder is gone");
    }

    // Release 2026.09.28.6's longest path, 151 characters from the install root (#1907).
    internal const string FsrVersion = "2026.09.28.6";
    internal const string FsrPath = "game/Mattekar/Plugins/third_party/AMD/FSR/Source/fidelityfx-sdk/Kits/FidelityFX/"
                                  + "signedbin/amd_fidelityfx_framegeneration_dx12.dll";

    // Without the machine's long-path opt-in, an install root is refused when the release's
    // longest path under it would reach MAX_PATH; the limit follows the release, and the
    // long-path-safe Local set does not count.
    private static Task InstallRootLengthFollowsTheRelease()
    {
        string[] release = ["game/Mattekar.exe", FsrPath];
        Equal(null, InstallPathLimit.Problem(PlayerLayout.DefaultRoot, FsrVersion, release, false), "the default root");
        Equal(null, InstallPathLimit.Problem(@"C:\Users\a-twenty-char-name-x.CORPORATE-DOMAIN\AppData\Local\Mattekar",
                                             FsrVersion, release, false), "a long user name with a domain suffix");
        Equal(null, InstallPathLimit.Problem(@"C:\", FsrVersion, release, false), "a drive root");

        string fits = @"D:\" + new string('r', 104);          // 107 characters
        string over = fits + "r";                              // 108
        Equal(null, InstallPathLimit.Problem(fits, FsrVersion, release, false), "107 characters fit");
        Equal(null, InstallPathLimit.Problem(fits + @"\", FsrVersion, release, false), "a trailing separator");
        string problem = InstallPathLimit.Problem(over, FsrVersion, release, false)
            ?? throw new InvalidOperationException("108 characters are not refused");
        Contains("at most 107 characters; this one has 108", problem, "says how short");
        Contains("turn on Windows long paths", problem, "names the other fix");
        Equal(null, InstallPathLimit.Problem(over, FsrVersion, release, true), "long paths on");
        True(InstallPathLimit.Problem(fits, "2026.09.28.10", release, false) is not null,
             "a longer version string moves the limit");

        string localSet = "game/Mattekar/Content/Mattekar/Rendition/Local/Sets/" + new string('f', 64) + "/"
                          + new string('p', 150) + ".bin";
        Equal(null, InstallPathLimit.Problem(fits, FsrVersion, [.. release, localSet], false), "the Local set is exempt");
        True(InstallPathLimit.Problem(fits, FsrVersion, [.. release, "game/" + new string('p', 150)], false) is not null,
             "any other long path counts");

        Equal(2, MapStageFailurePolicy.ExitCode(new InstallRootTooLongException(problem), false),
              "a root too long is bad input (exit 2)");
        return Task.CompletedTask;
    }

    // An update whose new paths would not fit fails before anything is downloaded or written, and
    // the installed version stays current.
    private static async Task AnUpdateThatWouldNotFitFailsBeforeDownload()
    {
        using TestDirectory root = new();
        SyntheticRelease first = new(new Dictionary<string, byte[]> { ["game/a.bin"] = PatternBytes(100, 1) },
                                     "2026.09.26.1");
        ReleasePlan firstPlan = await InstallAsync(root.Path, first, seed: null);
        PlayerLayout.WriteReleaseManifest(root.Path, firstPlan.Pointer.Version, firstPlan.ReleaseBytes);
        PlayerLayout.WriteCurrent(root.Path, "stable", firstPlan.Pointer.Version);

        // A new path just long enough to reach MAX_PATH under this root.
        string versionDir = PlayerLayout.VersionDirectory(root.Path, "2026.09.26.2");
        string longPath = "game/" + new string('n', InstallPathLimit.MaxPath - versionDir.Length - 1 - "game/".Length);
        SyntheticRelease second = new(new Dictionary<string, byte[]>
        {
            ["game/a.bin"] = PatternBytes(100, 1), [longPath] = PatternBytes(200, 2),
        }, "2026.09.26.2");
        FixtureHandler handler = new(second.Hosted, "/player/");
        using HttpClient http = new(handler);
        ChannelInstaller off = new(http) { LongPathsEnabled = false };
        ReleasePlan plan = await off.FetchAsync("https://cdn.example.test/player/channels/stable.json",
                                                second.PublicKey, CancellationToken.None);
        InstallSeed seed = ChannelInstaller.LoadSeed(root.Path, firstPlan.Pointer.Version)!;
        InstallRootTooLongException refused = await ThrowsAsync<InstallRootTooLongException>(
            () => off.DownloadAsync(plan, versionDir, 2, CancellationToken.None, seed));
        Contains("or turn on Windows long paths", refused.Message, "the player's message");
        Equal(0, handler.ObjectRequests, "nothing downloaded");
        False(Directory.Exists(versionDir), "no version folder written");
        Equal(firstPlan.Pointer.Version, PlayerLayout.CurrentVersion(root.Path), "the installed version stays current");

        ChannelInstaller on = new(http) { LongPathsEnabled = true };
        await on.DownloadAsync(plan, versionDir, 2, CancellationToken.None, seed);
        Equal(1, handler.ObjectRequests, "with long paths on the update installs");
    }

    private static async Task GeneratedExportPathWouldNotFitFailsBeforeDownload()
    {
        using TestDirectory parent = new();
        // The cookless producer writes its deepest scratch file 139 characters below the root.
        // At 121 characters, this root still fits the map validator and every signed file.
        string root = Path.Combine(parent.Path, new string('r', 121 - parent.Path.Length - 1));
        SyntheticRelease release = new(new Dictionary<string, byte[]> { ["game/a.bin"] = PatternBytes(100, 1) },
                                       "2026.09.26.2");
        FixtureHandler handler = new(release.Hosted, "/player/");
        using HttpClient http = new(handler);
        ChannelInstaller installer = new(http) { LongPathsEnabled = false };
        ReleasePlan plan = await installer.FetchAsync("https://cdn.example.test/player/channels/stable.json",
                                                        release.PublicKey, CancellationToken.None);
        string versionDir = PlayerLayout.VersionDirectory(root, plan.Pointer.Version);
        InstallRootTooLongException refused = await ThrowsAsync<InstallRootTooLongException>(
            () => installer.DownloadAsync(plan, versionDir, 2, CancellationToken.None));
        Contains("Choose a shorter install folder", refused.Message, "the player can correct the folder");
        Contains("at most 120 characters; this one has 121", refused.Message, "the export sets the limit");
        Equal(0, handler.ObjectRequests, "nothing downloaded");
        False(Directory.Exists(versionDir), "no version folder written");

        string shorterRoot = root[..^1];
        await installer.DownloadAsync(plan, PlayerLayout.VersionDirectory(shorterRoot, plan.Pointer.Version),
                                      2, CancellationToken.None);
        Equal(1, handler.ObjectRequests, "one fewer character fits");
    }

    private static async Task<ReleasePlan> InstallAsync(string root, SyntheticRelease release, InstallSeed? seed)
    {
        using HttpClient http = new(new FixtureHandler(release.Hosted, "/player/"));
        ChannelInstaller installer = new(http);
        ReleasePlan plan = await installer.FetchAsync("https://cdn.example.test/player/channels/stable.json",
                                                      release.PublicKey, CancellationToken.None);
        await installer.DownloadAsync(plan, PlayerLayout.VersionDirectory(root, plan.Pointer.Version), 2,
                                      CancellationToken.None, seed);
        return plan;
    }

    private static uint LinkCount(string path)
    {
        using FileStream stream = File.OpenRead(path);
        if (!GetFileInformationByHandle(stream.SafeFileHandle.DangerousGetHandle(), out FileInformation info))
        {
            throw new IOException($"cannot read the link count of {path}");
        }
        return info.NumberOfLinks;
    }

    [StructLayout(LayoutKind.Sequential, Pack = 4)]
    private struct FileInformation
    {
        public uint FileAttributes;
        public long CreationTime, LastAccessTime, LastWriteTime;
        public uint VolumeSerialNumber, FileSizeHigh, FileSizeLow, NumberOfLinks, FileIndexHigh, FileIndexLow;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetFileInformationByHandle(IntPtr file, out FileInformation information);
}
