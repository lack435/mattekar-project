using System.Collections.Concurrent;
using System.IO.Compression;
using System.Net;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json.Nodes;
using ACSetupWizard;

internal static partial class Program
{
    private const string FixtureUrl = "http://127.0.0.1/player/";

    private static string FixtureRoot() => System.IO.Path.Combine(
        FindRepoRoot(), "wizard", "tests", "fixtures", "player-release");

    private static byte[] FixtureKey() => PlayerRelease.ReadPublicKey(
        File.ReadAllBytes(System.IO.Path.Combine(FixtureRoot(), "public-key.b64")));

    private static byte[] FixtureFile(string relative) => File.ReadAllBytes(
        System.IO.Path.Combine(FixtureRoot(), relative.Replace('/', System.IO.Path.DirectorySeparatorChar)));

    // The committed release was published and signed by tools/player_release.py.
    private static Task PublisherFixtureVerifies()
    {
        ChannelPointer pointer = PlayerRelease.VerifyChannel(
            FixtureFile("channels/stable.json"), FixtureKey(), "stable");
        Equal("2026.09.26.1", pointer.Version, "fixture version");
        True(pointer.Rehearsal, "fixture is a rehearsal release");
        PlayerReleaseManifest release = PlayerRelease.ParseRelease(
            FixtureFile("releases/2026.09.26.1/release.json"), pointer);
        Equal(6, release.Files.Count, "fixture files");
        Equal("https://maps.example.test/world-map/manifest.json", release.MapManifest, "map manifest");
        Equal(5, release.Files.Select(file => file.Sha256).Distinct().Count(), "two paths share an object");
        // The updater document the publisher wrote: the release's setup\ files, whole (#3771).
        UpdaterManifest updater = PlayerRelease.ParseUpdater(
            FixtureFile("releases/2026.09.26.1/updater.json"), pointer);
        Equal("MattekarSetup.exe", updater.Entry, "updater entry");
        Equal("Mattekar.exe,MattekarSetup.exe", string.Join(",", updater.Files.Select(file => file.Path)),
              "updater files are setup\\ relative");
        foreach (ReleaseFile file in updater.Files)
        {
            Equal(release.Files.Single(entry => entry.Path == "setup/" + file.Path), file with { Path = "setup/" + file.Path },
                  $"updater lists {file.Path} as release.json does");
        }
        return Task.CompletedTask;
    }

    private static Task TamperedChannelIsRejected()
    {
        byte[] channel = FixtureFile("channels/stable.json");
        byte[] key = FixtureKey();
        string text = Encoding.ASCII.GetString(channel);

        // The signed pointer's bytes changed (a different version).
        byte[] edited = Encoding.ASCII.GetBytes(text.Replace("2026.09.26.1", "2026.09.26.2"));
        Contains("signature does not verify", Throws<InvalidDataException>(
            () => PlayerRelease.VerifyChannel(edited, key, "stable")).Message, "edited pointer");
        // A stable pointer served as beta: the channel name is inside the signed bytes.
        Contains("not a valid beta pointer", Throws<InvalidDataException>(
            () => PlayerRelease.VerifyChannel(channel, key, "beta")).Message, "channel swap");
        // Another key.
        using System.Security.Cryptography.ECDsa other = System.Security.Cryptography.ECDsa.Create(
            System.Security.Cryptography.ECCurve.NamedCurves.nistP256);
        Contains("different key", Throws<InvalidDataException>(
            () => PlayerRelease.VerifyChannel(channel, other.ExportSubjectPublicKeyInfo(), "stable")).Message,
            "other key");
        Throws<InvalidDataException>(() => PlayerRelease.VerifyChannel(
            Encoding.ASCII.GetBytes("{\"schema\":\"x\"}"), key, "stable"));
        Throws<InvalidDataException>(() => PlayerRelease.VerifyChannel(
            Encoding.ASCII.GetBytes("not json"), key, "stable"));
        // Whitespace inside the signature: Python's strict base64 rejects it, so does setup.
        byte[] spaced = Encoding.ASCII.GetBytes(System.Text.RegularExpressions.Regex.Replace(
            text, "(\"signature\": \"[A-Za-z0-9+/]{8})", "$1 "));
        Contains("signature does not verify", Throws<InvalidDataException>(
            () => PlayerRelease.VerifyChannel(spaced, key, "stable")).Message, "whitespace in signature");

        // release.json must be exactly the bytes the pointer signs.
        ChannelPointer pointer = PlayerRelease.VerifyChannel(channel, key, "stable");
        byte[] release = FixtureFile("releases/2026.09.26.1/release.json");
        Contains("does not match the signed pointer", Throws<InvalidDataException>(
            () => PlayerRelease.ParseRelease([.. release, (byte)' '], pointer)).Message, "release edit");
        return Task.CompletedTask;
    }

    private static Task ReleasePathRuleMatchesPublisher()
    {
        foreach (string good in new[] { "game/Mattekar.exe", "setup/MattekarSetup.exe", "a b/c.d",
                                        "game/Mattekar/Content/Paks/pakchunk0-Windows.pak",
                                        "console/x", "com10.txt", "lpt/x" })
        {
            PlayerRelease.CheckReleasePath(good);
        }
        foreach (string bad in new[] { "", "/rooted", "a//b", "a/./b", "../x", "a/..", "C:/x", "a:b",
                                       "a\\b", "dot./x", "space /x", "nul", "NUL.txt", "game/con.exe",
                                       "COM1", "lpt9.log", "conin$", "CONOUT$.x", "caf\u00e9",
                                       "tab\there" })
        {
            Throws<InvalidDataException>(() => PlayerRelease.CheckReleasePath(bad));
        }
        Throws<InvalidDataException>(() => PlayerRelease.CheckReleasePaths(["game/A.txt", "game/a.TXT"]));
        foreach (string version in new[] { "2026.09.26.0", "2026.09.26.01", "2026.9.26.1", "..\\x" })
        {
            False(PlayerRelease.IsVersion(version), $"version {version}");
        }
        True(PlayerRelease.IsVersion("2026.09.26.123456"), "long build number");
        return Task.CompletedTask;
    }

    private static async Task ChannelInstallDownloadsVerifiesAndResumes()
    {
        using TestDirectory root = new();
        FixtureHandler handler = new(FixtureRoot(), "/player/");
        using HttpClient http = new(handler);
        ChannelInstaller installer = new(http);
        ReleasePlan plan = await installer.FetchAsync(FixtureUrl + "channels/stable.json", FixtureKey(),
                                                      CancellationToken.None);
        string versionDir = PlayerLayout.VersionDirectory(root.Path, plan.Pointer.Version);
        Equal(plan.Release.SizeBytes, ChannelInstaller.MissingBytes(plan.Release, versionDir), "all missing");
        await installer.DownloadAsync(plan, versionDir, 4, CancellationToken.None);
        foreach (ReleaseFile file in plan.Release.Files)
        {
            byte[] installed = File.ReadAllBytes(ChannelInstaller.TargetPath(versionDir, file.Path));
            Equal(file.Sha256, PlayerRelease.Sha256Hex(installed), $"installed {file.Path}");
        }
        Equal(0L, ChannelInstaller.MissingBytes(plan.Release, versionDir), "nothing missing");
        Equal(5, handler.ObjectRequests, "one request per object (two paths share one)");
        False(Directory.EnumerateFiles(versionDir, "*.partial", SearchOption.AllDirectories).Any(),
              "no partial files left");

        // A re-run keeps what is in place and fetches only what is missing or wrong.
        string host = ChannelInstaller.TargetPath(versionDir, "game/MattekarHost.exe");
        File.WriteAllBytes(host, new byte[new FileInfo(host).Length]);   // right size, wrong bytes
        File.Delete(ChannelInstaller.TargetPath(versionDir, "game/Mattekar/Content/copy.bin"));
        string stray = host + ".0123456789abcdef0123456789abcdef.partial";   // an interrupted transfer
        File.WriteAllBytes(stray, [1]);
        handler.ObjectRequests = 0;
        await installer.DownloadAsync(plan, versionDir, 4, CancellationToken.None);
        False(File.Exists(stray), "an interrupted run's temporary file is removed");
        Equal(1, handler.ObjectRequests, "only the damaged object is fetched again");
        Equal(plan.Release.Files.Single(file => file.Path == "game/MattekarHost.exe").Sha256,
              PlayerRelease.Sha256Hex(File.ReadAllBytes(host)), "damaged file repaired");
        True(File.Exists(ChannelInstaller.TargetPath(versionDir, "game/Mattekar/Content/copy.bin")),
             "deleted copy restored from its shared object");

        // A server that sends the wrong bytes never produces a file.
        using TestDirectory corrupt = new();
        FixtureHandler lying = new(FixtureRoot(), "/player/") { Damage = "flip" };
        using HttpClient lyingHttp = new(lying);
        string corruptDir = PlayerLayout.VersionDirectory(corrupt.Path, plan.Pointer.Version);
        IOException failure = await ThrowsAsync<IOException>(() =>
            new ChannelInstaller(lyingHttp).DownloadAsync(plan, corruptDir, 1, CancellationToken.None));
        Contains("after 3 attempts", failure.Message, "retried, then failed");
        False(plan.Release.Files.Any(file => File.Exists(ChannelInstaller.TargetPath(corruptDir, file.Path))),
              "no unverified file was kept");
    }

    private static async Task GzipObjectsDecompressAndVerify()
    {
        byte[] noise = RandomNumberGenerator.GetBytes(5000);
        SyntheticRelease release = new(new Dictionary<string, byte[]>
        {
            ["game/Mattekar/Content/text.ini"] = Encoding.ASCII.GetBytes(
                string.Concat(Enumerable.Repeat("[Section]\nKey=Value\n", 400))),
            ["game/Mattekar/Content/noise.bin"] = noise,
            ["setup/Mattekar.exe"] = noise[..300],
        });
        string channelUrl = "https://cdn.example.test/player/channels/stable.json";
        using HttpClient http = new(new FixtureHandler(release.Hosted, "/player/"));
        ReleasePlan plan = await new ChannelInstaller(http).FetchAsync(channelUrl, release.PublicKey,
                                                                      CancellationToken.None);
        True(plan.Release.Files.Any(file => file.Gzip) && plan.Release.Files.Any(file => !file.Gzip),
             "synthetic release holds raw and gzip objects");
        using TestDirectory root = new();
        string versionDir = PlayerLayout.VersionDirectory(root.Path, plan.Pointer.Version);
        await new ChannelInstaller(http).DownloadAsync(plan, versionDir, 2, CancellationToken.None);
        SequenceEqual(noise, File.ReadAllBytes(ChannelInstaller.TargetPath(
                          versionDir, "game/Mattekar/Content/noise.bin")), "raw object installed");
        Equal(plan.Release.Files.Single(file => file.Gzip).Sha256,
              PlayerRelease.Sha256Hex(File.ReadAllBytes(ChannelInstaller.TargetPath(
                  versionDir, "game/Mattekar/Content/text.ini"))), "gzip object decompressed");

        // Damaged gzip streams and oversized bodies are refused, never installed.
        foreach (string damage in new[] { "flip", "extra" })
        {
            using TestDirectory other = new();
            string target = PlayerLayout.VersionDirectory(other.Path, plan.Pointer.Version);
            using HttpClient damaged = new(new FixtureHandler(release.Hosted, "/player/") { Damage = damage });
            await ThrowsAsync<IOException>(() =>
                new ChannelInstaller(damaged).DownloadAsync(plan, target, 1, CancellationToken.None));
            False(plan.Release.Files.Any(file => File.Exists(ChannelInstaller.TargetPath(target, file.Path))),
                  $"nothing installed from {damage} objects");
        }
    }

    // #1940: thousands of small objects cost round trips, not bytes, so many are in flight at once,
    // while at most LargeObjectWorkers large ones (largest first) stream beside them.
    private static async Task ManySmallObjectsRunBesideTheLargeOnes()
    {
        Dictionary<string, byte[]> files = new();
        for (int index = 0; index < 10; index++)
        {
            files[$"game/Paks/large{index:D2}.pak"] = RandomNumberGenerator.GetBytes(
                (int)ChannelInstaller.LargeObjectBytes + index * 4096);
        }
        for (int index = 0; index < 300; index++)
        {
            files[$"game/Cache/{index:D4}.bin"] = RandomNumberGenerator.GetBytes(64 + index);
        }
        files["game/Cache/copy.bin"] = files["game/Cache/0007.bin"];   // two paths, one object
        SyntheticRelease release = new(files);
        FixtureHandler handler = new(release.Hosted, "/player/") { Gate = 32 };
        using HttpClient http = new(handler);
        ChannelInstaller installer = new(http);
        ReleasePlan plan = await installer.FetchAsync("https://cdn.example.test/player/channels/stable.json",
                                                      release.PublicKey, CancellationToken.None);
        using TestDirectory root = new();
        string versionDir = PlayerLayout.VersionDirectory(root.Path, plan.Pointer.Version);

        DownloadSummary summary = await installer.DownloadAsync(plan, versionDir, 32, CancellationToken.None);

        Equal(310, summary.Fetched, "every object fetched once");
        Equal(1, summary.Linked, "the shared object linked to its second path");
        Equal(310, handler.ObjectRequests, "one request per object");
        long stored = plan.Release.Files.DistinctBy(file => file.Sha256).Sum(file => file.StoredSize);
        Equal(stored, summary.ReceivedBytes, "the meter counts every stored byte once");
        Equal(32, handler.PeakInFlight, "the workers are all busy at once");
        Equal(ChannelInstaller.LargeObjectWorkers, handler.PeakLargeInFlight, "large objects are capped");
        True(handler.SmallBesideLarge, "small objects download while large ones stream");
        foreach (ReleaseFile file in plan.Release.Files)
        {
            Equal(file.Sha256, PlayerRelease.Sha256Hex(File.ReadAllBytes(
                ChannelInstaller.TargetPath(versionDir, file.Path))), $"installed {file.Path}");
        }

        // One worker shows the order the queue hands objects out: large ones, largest first.
        FixtureHandler serial = new(release.Hosted, "/player/");
        using HttpClient serialHttp = new(serial);
        using TestDirectory serialRoot = new();
        await new ChannelInstaller(serialHttp).DownloadAsync(
            plan, PlayerLayout.VersionDirectory(serialRoot.Path, plan.Pointer.Version), 1, CancellationToken.None);
        True(Enumerable.Range(0, 10).Reverse()
                 .Select(index => PlayerRelease.Sha256Hex(files[$"game/Paks/large{index:D2}.pak"]))
                 .SequenceEqual(serial.ObjectOrder.Take(10)), "large objects first, largest first");
    }

    // A failed object stops the pass with its own error (not the cancellations it causes), leaves
    // only verified files behind, and a re-run fetches just what is missing.
    private static async Task FailedObjectMidRunStopsThePassAndResumes()
    {
        Dictionary<string, byte[]> files = new();
        for (int index = 0; index < 400; index++)
        {
            files[$"game/Cache/{index:D4}.bin"] = RandomNumberGenerator.GetBytes(64 + index);
        }
        SyntheticRelease release = new(files);
        string failingPath = "game/Cache/0150.bin";
        string failing = PlayerRelease.Sha256Hex(files[failingPath]);
        const string channelUrl = "https://cdn.example.test/player/channels/stable.json";
        FixtureHandler broken = new(release.Hosted, "/player/")
        {
            Delay = TimeSpan.FromMilliseconds(5), FailObject = failing,
        };
        using HttpClient brokenHttp = new(broken);
        ChannelInstaller installer = new(brokenHttp);
        ConcurrentQueue<string> notes = new();
        installer.Note += notes.Enqueue;
        ReleasePlan plan = await installer.FetchAsync(channelUrl, release.PublicKey, CancellationToken.None);
        using TestDirectory root = new();
        string versionDir = PlayerLayout.VersionDirectory(root.Path, plan.Pointer.Version);

        IOException failure = await ThrowsAsync<IOException>(
            () => installer.DownloadAsync(plan, versionDir, 16, CancellationToken.None));
        Contains($"could not download {failingPath} after 3 attempts", failure.Message, "the failed object");
        Equal(2, notes.Count(note => note.Contains($"retrying {failingPath}", StringComparison.Ordinal)),
              "each retry is noted");
        True(broken.ObjectRequests < files.Count, "the pass stopped at the failure");
        False(Directory.EnumerateFiles(versionDir, "*.partial", SearchOption.AllDirectories).Any(),
              "no partial files left");
        int intact = 0;
        foreach (ReleaseFile file in plan.Release.Files)
        {
            string path = ChannelInstaller.TargetPath(versionDir, file.Path);
            if (File.Exists(path))
            {
                Equal(file.Sha256, PlayerRelease.Sha256Hex(File.ReadAllBytes(path)), $"kept {file.Path}");
                intact++;
            }
        }
        False(File.Exists(ChannelInstaller.TargetPath(versionDir, failingPath)), "the failed object is absent");

        FixtureHandler healthy = new(release.Hosted, "/player/");
        using HttpClient healthyHttp = new(healthy);
        DownloadSummary resumed = await new ChannelInstaller(healthyHttp).DownloadAsync(
            plan, versionDir, 16, CancellationToken.None);
        Equal(intact, resumed.Kept, "the re-run keeps what the failed pass verified");
        Equal(files.Count - intact, resumed.Fetched, "and fetches only the rest");
        Equal(files.Count - intact, healthy.ObjectRequests, "one request per missing object");

        // Cancelling is a cancellation, not a failure.
        using TestDirectory other = new();
        using CancellationTokenSource cancel = new(TimeSpan.FromMilliseconds(30));
        FixtureHandler slow = new(release.Hosted, "/player/") { Delay = TimeSpan.FromMilliseconds(20) };
        using HttpClient slowHttp = new(slow);
        await ThrowsAsync<OperationCanceledException>(() => new ChannelInstaller(slowHttp).DownloadAsync(
            plan, PlayerLayout.VersionDirectory(other.Path, plan.Pointer.Version), 4, cancel.Token));
    }

    // #1985: a large object whose connection drops resumes from what arrived (Range), raw or
    // gzip, and is still verified whole; a server that ignores Range sends it again from zero.
    private static async Task DroppedLargeObjectResumesWithRange()
    {
        int large = (int)ChannelInstaller.ResumableObjectBytes;
        byte[] rawBody = RandomNumberGenerator.GetBytes(large + 4096);
        // Mostly noise with a compressible tail: stored gzip, and still over the resumable size.
        byte[] gzipBody = [.. RandomNumberGenerator.GetBytes(large + 4096), .. new byte[4 << 20]];
        SyntheticRelease release = new(new Dictionary<string, byte[]>
        {
            ["game/Paks/raw.pak"] = rawBody,
            ["game/Paks/packed.pak"] = gzipBody,
            ["game/small.bin"] = RandomNumberGenerator.GetBytes(300),
        });
        const string channelUrl = "https://cdn.example.test/player/channels/stable.json";
        using HttpClient planHttp = new(new FixtureHandler(release.Hosted, "/player/"));
        ReleasePlan plan = await new ChannelInstaller(planHttp).FetchAsync(channelUrl, release.PublicKey,
                                                                          CancellationToken.None);
        ReleaseFile raw = plan.Release.Files.Single(file => file.Path == "game/Paks/raw.pak");
        ReleaseFile packed = plan.Release.Files.Single(file => file.Path == "game/Paks/packed.pak");
        True(!raw.Gzip && packed.Gzip && packed.StoredSize >= ChannelInstaller.ResumableObjectBytes,
             "one raw and one gzip resumable object");
        long Sixty(ReleaseFile file) => file.StoredSize * 6 / 10;
        long stored = plan.Release.Files.Sum(file => file.StoredSize);

        FixtureHandler dropping = new(release.Hosted, "/player/")
        {
            Drops = new(StringComparer.Ordinal)
            {
                [raw.Sha256] = new([Sixty(raw)]),
                [packed.Sha256] = new([Sixty(packed)]),
            },
        };
        using HttpClient http = new(dropping);
        ChannelInstaller installer = new(http);
        ConcurrentQueue<string> notes = new();
        installer.Note += notes.Enqueue;
        using TestDirectory root = new();
        string versionDir = PlayerLayout.VersionDirectory(root.Path, plan.Pointer.Version);
        DownloadSummary summary = await installer.DownloadAsync(plan, versionDir, 2, CancellationToken.None);
        foreach (ReleaseFile file in new[] { raw, packed })
        {
            Equal(file.Sha256, PlayerRelease.Sha256Hex(File.ReadAllBytes(
                ChannelInstaller.TargetPath(versionDir, file.Path))), $"{file.Path} installed after a drop");
            True(dropping.Ranges.Where(entry => entry.Sha == file.Sha256).Select(entry => entry.From)
                     .SequenceEqual(new long?[] { null, Sixty(file) }), $"{file.Path} resumed where it dropped");
            True(notes.Any(note => note.Contains($"retrying {file.Path}", StringComparison.Ordinal)
                                   && note.Contains($"resuming at {Sixty(file):N0}", StringComparison.Ordinal)),
                 $"{file.Path}'s resume is noted");
        }
        Equal(stored, summary.ReceivedBytes, "no stored byte is fetched twice");
        False(Directory.EnumerateFiles(versionDir, "*.partial", SearchOption.AllDirectories).Any(),
              "no partial files left");

        // A server without range support answers the resume with the whole object.
        FixtureHandler whole = new(release.Hosted, "/player/")
        {
            IgnoreRange = true,
            Drops = new(StringComparer.Ordinal) { [packed.Sha256] = new([Sixty(packed)]) },
        };
        using HttpClient wholeHttp = new(whole);
        using TestDirectory wholeRoot = new();
        string wholeDir = PlayerLayout.VersionDirectory(wholeRoot.Path, plan.Pointer.Version);
        DownloadSummary again = await new ChannelInstaller(wholeHttp).DownloadAsync(
            plan, wholeDir, 1, CancellationToken.None);
        Equal(packed.Sha256, PlayerRelease.Sha256Hex(File.ReadAllBytes(
            ChannelInstaller.TargetPath(wholeDir, packed.Path))), "installed from the whole resend");
        Equal(stored + Sixty(packed), again.ReceivedBytes, "the dropped prefix is the only byte fetched twice");

        // Wrong bytes in a resumable object are never resumed: each attempt starts from zero.
        FixtureHandler lying = new(release.Hosted, "/player/") { Damage = "flip" };
        using HttpClient lyingHttp = new(lying);
        using TestDirectory lyingRoot = new();
        string lyingDir = PlayerLayout.VersionDirectory(lyingRoot.Path, plan.Pointer.Version);
        await ThrowsAsync<IOException>(() =>
            new ChannelInstaller(lyingHttp).DownloadAsync(plan, lyingDir, 1, CancellationToken.None));
        // One worker takes the largest (the gzip object) first; the pass stops at its failure.
        True(lying.Ranges.Select(entry => entry.Sha).SequenceEqual(Enumerable.Repeat(packed.Sha256, 3))
             && lying.Ranges.All(entry => entry.From is null),
             "each attempt fetches the corrupt object again, whole");
        False(Directory.EnumerateFiles(lyingDir, "*.partial", SearchOption.AllDirectories).Any(),
              "no partial files left after the failure");

        // A resumed suffix that arrives wrong discards what was kept: the next attempt starts over.
        SyntheticRelease rawOnly = new(new Dictionary<string, byte[]> { ["game/Paks/raw.pak"] = rawBody });
        FixtureHandler resumedWrong = new(rawOnly.Hosted, "/player/")
        {
            Damage = "flip",
            Drops = new(StringComparer.Ordinal) { [raw.Sha256] = new([Sixty(raw)]) },
        };
        using HttpClient resumedWrongHttp = new(resumedWrong);
        ChannelInstaller rawInstaller = new(resumedWrongHttp);
        ReleasePlan rawPlan = await rawInstaller.FetchAsync(channelUrl, rawOnly.PublicKey, CancellationToken.None);
        using TestDirectory rawRoot = new();
        await ThrowsAsync<IOException>(() => rawInstaller.DownloadAsync(
            rawPlan, PlayerLayout.VersionDirectory(rawRoot.Path, rawPlan.Pointer.Version), 1, CancellationToken.None));
        True(resumedWrong.Ranges.Select(entry => entry.From).SequenceEqual(new long?[] { null, Sixty(raw), null }),
             "dropped, resumed into a hash failure, then fetched again from zero");
    }

    private static async Task HostileSourcesAndLinksAreRefused()
    {
        // Python's fullmatch rejects a trailing newline; so must the C# patterns.
        False(PlayerRelease.IsVersion("2026.09.26.1\n"), "version with a final newline");
        False(PlayerRelease.IsSha256(new string('a', 64) + "\n"), "digest with a final newline");

        // A response from another origin (a redirect a client followed) is never trusted.
        byte[] key = FixtureKey();
        using (HttpClient redirected = new(new FixtureHandler(FixtureRoot(), "/player/")
               {
                   AnswerFrom = "https://elsewhere.example.test/player/channels/stable.json",
               }))
        {
            Contains("another origin", (await ThrowsAsync<InvalidDataException>(() =>
                new ChannelInstaller(redirected).FetchAsync(FixtureUrl + "channels/stable.json", key,
                                                            CancellationToken.None))).Message,
                     "redirected channel");
        }

        // An unreachable channel is a failed step (IOException, exit 1), not untrusted input.
        using (HttpClient empty = new(new FixtureHandler(new Dictionary<string, byte[]>(), "/player/")))
        {
            await ThrowsAsync<IOException>(() => new ChannelInstaller(empty).FetchAsync(
                FixtureUrl + "channels/stable.json", key, CancellationToken.None));
        }

        // A junction inside the version folder is never written through.
        using TestDirectory root = new();
        using TestDirectory outside = new();
        using HttpClient http = new(new FixtureHandler(FixtureRoot(), "/player/"));
        ChannelInstaller installer = new(http);
        ReleasePlan plan = await installer.FetchAsync(FixtureUrl + "channels/stable.json", key,
                                                      CancellationToken.None);
        string versionDir = PlayerLayout.VersionDirectory(root.Path, plan.Pointer.Version);
        Directory.CreateDirectory(versionDir);
        using (System.Diagnostics.Process junction = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(
                   "cmd.exe", ["/c", "mklink", "/J", System.IO.Path.Combine(versionDir, "game"), outside.Path])
               { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true })!)
        {
            junction.WaitForExit();
            Equal(0, junction.ExitCode, "junction created");
        }
        Contains("junction or link", (await ThrowsAsync<InvalidDataException>(() =>
            installer.DownloadAsync(plan, versionDir, 1, CancellationToken.None))).Message, "linked folder");
        False(Directory.EnumerateFileSystemEntries(outside.Path).Any(), "nothing written through the link");
        Directory.Delete(System.IO.Path.Combine(versionDir, "game"));   // the junction, not its target
    }

    private static async Task ChannelTrustRules()
    {
        // --channel wins; else the channel built into the setup players download; else a clear error.
        Contains("no release channel", Throws<InvalidDataException>(
            () => ChannelInstaller.ResolveChannelUrl(null, null)).Message, "no channel");
        const string packaged = "https://cdn.example.test/player/channels/stable.json";
        Equal(packaged, ChannelInstaller.ResolveChannelUrl(null, packaged), "packaged channel");
        Equal("https://other.example.test/player/channels/beta.json",
              ChannelInstaller.ResolveChannelUrl("https://other.example.test/player/channels/beta.json", packaged),
              "--channel wins");
        Throws<InvalidDataException>(() => ChannelInstaller.ResolveChannelUrl(
            null, "http://cdn.example.test/player/channels/stable.json"));
        // A plain build (this test's copy of setup) has none built in.
        Equal(null, ChannelInstaller.PackagedChannelUrl(), "no packaged channel in a plain build");

        // HTTPS, or HTTP on loopback; the channel name comes from the URL.
        (string channel, Uri baseUri) = ChannelInstaller.ParseChannelUrl(
            "https://cdn.example.test/player/channels/beta.json");
        Equal("beta", channel, "channel from URL");
        Equal("https://cdn.example.test/player/", baseUri.AbsoluteUri, "release base");
        Throws<InvalidDataException>(() => ChannelInstaller.ParseChannelUrl(
            "http://cdn.example.test/player/channels/stable.json"));
        Throws<InvalidDataException>(() => ChannelInstaller.ParseChannelUrl(
            "https://cdn.example.test/player/channels/nightly.json"));
        Throws<InvalidDataException>(() => ChannelInstaller.ParseChannelUrl(
            "https://cdn.example.test/player/stable.json"));

        // A command-line key is for the loopback rehearsal only.
        byte[] key = FixtureKey();
        Equal(key, ChannelInstaller.TrustedKey(new Uri(FixtureUrl), key), "loopback override");
        Throws<InvalidDataException>(() => ChannelInstaller.TrustedKey(baseUri, key));
        // Without an override, a hosted channel is trusted only with the compiled-in P-256 key.
        byte[] production = ChannelInstaller.TrustedKey(baseUri, null);
        Equal("9f2abe7fab860cea1e7329aebe9f483da0414d326ac49a0af673dd295da6ba06", PlayerRelease.KeyId(production), "production key id");
        ECParameters productionKey = ReleaseSignature.ReadPublicKey(production);
        Equal("1.2.840.10045.3.1.7", productionKey.Curve.Oid.Value, "P-256");

        // A rehearsal release installs only from loopback, even when correctly signed.
        FixtureHandler handler = new(FixtureRoot(), "/player/");
        using HttpClient http = new(handler);
        InvalidDataException rehearsal = await ThrowsAsync<InvalidDataException>(() =>
            new ChannelInstaller(http).FetchAsync("https://cdn.example.test/player/channels/stable.json",
                                                  key, CancellationToken.None));
        Contains("rehearsal", rehearsal.Message, "rehearsal refused off loopback");
    }

    private static Task FrontDoorAndCommitPoint()
    {
        using TestDirectory root = new();
        string version = PlayerLayout.VersionDirectory(root.Path, "2026.09.26.1");
        string setup = System.IO.Path.Combine(version, "setup");
        Directory.CreateDirectory(setup);
        string source = System.IO.Path.Combine(setup, PlayerLayout.FrontDoorName);
        File.WriteAllBytes(source, [1, 2, 3]);
        Equal(null, PlayerLayout.CurrentVersion(root.Path), "no install yet");

        Equal(null, PlayerLayout.PlaceFrontDoor(root.Path, version), "first placement sets nothing aside");
        string frontDoor = System.IO.Path.Combine(root.Path, PlayerLayout.FrontDoorName);
        SequenceEqual([1, 2, 3], File.ReadAllBytes(frontDoor), "front door placed");
        Equal(null, PlayerLayout.PlaceFrontDoor(root.Path, version), "unchanged: nothing to do");

        // A newer front door replaces a running one: the old image is renamed aside, not overwritten.
        File.WriteAllBytes(source, [4, 5]);
        string? aside;
        using (FileStream running = new(frontDoor, FileMode.Open, FileAccess.Read,
                                         FileShare.Read | FileShare.Delete))
        {
            aside = PlayerLayout.PlaceFrontDoor(root.Path, version);
        }
        SequenceEqual([4, 5], File.ReadAllBytes(frontDoor), "front door replaced");
        True(aside is not null && File.Exists(aside), "previous front door kept until the commit");
        PlayerLayout.RestoreFrontDoor(root.Path, aside);   // the commit failed
        SequenceEqual([1, 2, 3], File.ReadAllBytes(frontDoor), "previous front door restored");

        // A front door still running from an earlier update keeps its own set-aside image; the
        // next update sets the current one aside under a fresh name instead of failing.
        string? first = PlayerLayout.PlaceFrontDoor(root.Path, version);
        using (FileStream stillRunning = new(first!, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            File.WriteAllBytes(source, [6]);
            string? second = PlayerLayout.PlaceFrontDoor(root.Path, version);
            True(second is not null && second != first, "a fresh set-aside name");
            PlayerLayout.CommitFrontDoor(root.Path);
            True(File.Exists(first!), "the running one stays");
            False(File.Exists(second!), "the rest are removed at the commit");
        }
        SequenceEqual([6], File.ReadAllBytes(frontDoor), "front door committed");
        PlayerLayout.CommitFrontDoor(root.Path);
        False(Directory.EnumerateFiles(root.Path, PlayerLayout.FrontDoorName + ".old*").Any(),
              "nothing left once released");

        PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.26.1");
        Equal("{\n  \"channel\": \"stable\",\n  \"version\": \"2026.09.26.1\"\n}\n",
              File.ReadAllText(System.IO.Path.Combine(root.Path, PlayerLayout.CurrentFileName)),
              "canonical current.json");
        Equal("2026.09.26.1", PlayerLayout.CurrentVersion(root.Path), "current version");
        Throws<InvalidDataException>(() => PlayerLayout.WriteCurrent(root.Path, "nightly", "2026.09.26.1"));
        Throws<InvalidDataException>(() => PlayerLayout.VersionDirectory(root.Path, "..\\evil"));

        // One setup per root.
        using (FileStream held = PlayerLayout.Lock(root.Path))
        {
            Throws<IOException>(() => PlayerLayout.Lock(root.Path).Dispose());
        }
        PlayerLayout.Lock(root.Path).Dispose();
        return Task.CompletedTask;
    }

    private static Task HostIsTheVersionsMattekarHost()
    {
        // #1751 named the host MattekarHost.exe; its name before that, achost.exe, is not a host.
        using TestDirectory root = new();
        string version = PlayerLayout.VersionDirectory(root.Path, "2026.09.27.1");
        string game = System.IO.Path.Combine(version, "game");
        Directory.CreateDirectory(game);
        string renamed = System.IO.Path.Combine(game, "MattekarHost.exe");
        Equal(null, PlayerLayout.HostPath(version), "no host: the release cannot be played");
        File.WriteAllBytes(System.IO.Path.Combine(game, "achost.exe"), [1]);
        Equal(null, PlayerLayout.HostPath(version), "achost.exe is not a host");
        File.WriteAllBytes(renamed, [2]);
        Equal(renamed, PlayerLayout.HostPath(version), "a current release");
        Directory.CreateDirectory(System.IO.Path.Combine(version, "setup"));
        File.Move(renamed, System.IO.Path.Combine(version, "setup", "MattekarHost.exe"));
        Equal(null, PlayerLayout.HostPath(version), "only game\\ holds the host");
        return Task.CompletedTask;
    }

    private static async Task ProcessorRunsInPlace()
    {
        using TestDirectory cache = new();
        string tools = System.IO.Path.Combine(FindRepoRoot(), "wizard", "test");
        PackRunner runner = new();
        List<string> lines = new();
        List<PackMark> marks = new();
        runner.Line += line => { lock (lines) lines.Add(line); };
        runner.Marker += mark => { lock (marks) marks.Add(mark); };
        int rc = await runner.RunInPlaceAsync("py", tools, cache.Path, cache.Path,
            CancellationToken.None, slot: new(true));
        Equal(0, rc, "stub exit");
        True(lines.Any(line => line == $"[stub] in-place=True cache={cache.Path}"),
             "processor ran --in-place with the shared cache");
        Equal(new string('a', 64) + ":" + new string('b', 64),
            runner.InputFingerprint, "the full DAT and DatPipe digests reach Setup");
        Equal("2072-982-994-" + new string('a', 64), runner.SourceSlotKey, "Setup reads the created slot key");
        True(lines.Contains($"[stub] overlay root={cache.Path}"), "the base slot avoids the last-server overlay");
        Equal(8, marks.Count, "every marker parsed");
    }

    private static void Contains(string expected, string actual, string label)
    {
        if (!actual.Contains(expected, StringComparison.Ordinal))
        {
            throw new InvalidOperationException($"{label}: '{actual}' lacks '{expected}'");
        }
    }

    private static ExceptionType Throws<ExceptionType>(Func<object?> action) where ExceptionType : Exception
    {
        try
        {
            action();
        }
        catch (ExceptionType exception)
        {
            return exception;
        }
        throw new InvalidOperationException($"expected {typeof(ExceptionType).Name}");
    }
}

/// <summary>Serves a hosted release (the fixture folder, or synthetic bytes) without a socket,
/// and counts object fetches: how many, in what order, and how many were in flight at once.</summary>
internal sealed class FixtureHandler : HttpMessageHandler
{
    private readonly Dictionary<string, byte[]> _hosted;
    private readonly string _prefix;
    private readonly object _flightLock = new();
    private int _objectRequests;
    private int _inFlight;
    private int _largeInFlight;

    public FixtureHandler(string root, string prefix)
        : this(Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories).ToDictionary(
                   path => System.IO.Path.GetRelativePath(root, path).Replace('\\', '/'), File.ReadAllBytes),
               prefix)
    {
    }

    public FixtureHandler(Dictionary<string, byte[]> hosted, string prefix)
    {
        _hosted = hosted;
        _prefix = prefix;
    }

    /// <summary>How objects are damaged in transit: flip the last byte, or add one.</summary>
    public string? Damage { get; init; }

    /// <summary>Report this URI as where the response came from (a followed redirect).</summary>
    public string? AnswerFrom { get; init; }

    /// <summary>How long each object request takes to answer (a round trip).</summary>
    public TimeSpan Delay { get; init; } = TimeSpan.Zero;

    /// <summary>Hold every object request until this many are in flight at once (then answer all),
    /// so a concurrency peak is measured, not raced for. Zero holds nothing.</summary>
    public int Gate { get; init; }

    private readonly TaskCompletionSource _gateOpen = new(TaskCreationOptions.RunContinuationsAsynchronously);

    /// <summary>An object (by SHA-256) the server always fails with HTTP 500.</summary>
    public string? FailObject { get; init; }

    /// <summary>Answer every object request whole (200), ignoring any Range, as a server without
    /// range support does. By default a Range request is answered with 206 and its slice.</summary>
    public bool IgnoreRange { get; init; }

    /// <summary>Answer a bounded range request wrongly: "flip" damages its last byte, "short" says it
    /// is another range, "fail" is HTTP 500. Whole-object requests are answered as usual.</summary>
    public string? BoundedRangeFault { get; set; }

    /// <summary>The bytes bounded range requests were answered with.</summary>
    public long BoundedRangeBytes;

    /// <summary>Drop the connection (the body read fails) the first time a transfer of an object
    /// reaches each of these stored offsets, by SHA-256.</summary>
    public Dictionary<string, Queue<long>> Drops { get; init; } = new(StringComparer.Ordinal);

    /// <summary>Each object request: its SHA-256 and the Range start it asked for (null: none).</summary>
    public ConcurrentQueue<(string Sha, long? From)> Ranges { get; } = new();

    public int ObjectRequests
    {
        get => Volatile.Read(ref _objectRequests);
        set => Volatile.Write(ref _objectRequests, value);
    }

    /// <summary>The most object requests in flight at once, and of those the most large ones
    /// (stored size of at least ChannelInstaller.LargeObjectBytes).</summary>
    public int PeakInFlight { get; private set; }
    public int PeakLargeInFlight { get; private set; }

    /// <summary>Whether a small object was requested while a large one was in flight.</summary>
    public bool SmallBesideLarge { get; private set; }

    /// <summary>The objects requested, by SHA-256, in the order asked.</summary>
    public ConcurrentQueue<string> ObjectOrder { get; } = new();

    protected override async Task<HttpResponseMessage> SendAsync(
        HttpRequestMessage request, CancellationToken cancellationToken)
    {
        string path = request.RequestUri!.AbsolutePath;
        if (!path.StartsWith(_prefix, StringComparison.Ordinal)
            || !_hosted.TryGetValue(path[_prefix.Length..], out byte[]? body))
        {
            return new HttpResponseMessage(HttpStatusCode.NotFound) { RequestMessage = request };
        }
        if (path.Contains("/objects/", StringComparison.Ordinal))
        {
            Interlocked.Increment(ref _objectRequests);
            string sha = path[(path.LastIndexOf('/') + 1)..];
            ObjectOrder.Enqueue(sha);
            bool large = body.Length >= ChannelInstaller.LargeObjectBytes;
            lock (_flightLock)
            {
                _inFlight++;
                PeakInFlight = Math.Max(PeakInFlight, _inFlight);
                if (large)
                {
                    _largeInFlight++;
                    PeakLargeInFlight = Math.Max(PeakLargeInFlight, _largeInFlight);
                }
                else if (_largeInFlight > 0)
                {
                    SmallBesideLarge = true;
                }
                if (_inFlight >= Gate)
                {
                    _gateOpen.TrySetResult();
                }
            }
            try
            {
                if (await Task.WhenAny(_gateOpen.Task, Task.Delay(TimeSpan.FromSeconds(10), cancellationToken))
                    != _gateOpen.Task)
                {
                    throw new InvalidOperationException($"fewer than {Gate} object requests were ever in flight");
                }
                await Task.Delay(Delay, cancellationToken);
            }
            finally
            {
                lock (_flightLock)
                {
                    _inFlight--;
                    if (large)
                    {
                        _largeInFlight--;
                    }
                }
            }
            if (sha == FailObject)
            {
                return new HttpResponseMessage(HttpStatusCode.InternalServerError) { RequestMessage = request };
            }
            body = Damage switch
            {
                "flip" => [.. body[..^1], (byte)(body[^1] ^ 0xff)],
                "extra" => [.. body, 0],
                _ => body,
            };
            long? from = request.Headers.Range?.Ranges.FirstOrDefault()?.From;
            Ranges.Enqueue((sha, from));
            if (!IgnoreRange && request.Headers.Range?.Ranges.FirstOrDefault()?.To is long to)
            {
                byte[] part = body[(int)from!.Value..(int)(to + 1)];
                Interlocked.Add(ref BoundedRangeBytes, part.Length);
                if (BoundedRangeFault == "flip")
                {
                    part[^1] ^= 0xff;
                }
                HttpResponseMessage answer = new(BoundedRangeFault == "fail"
                    ? HttpStatusCode.InternalServerError : HttpStatusCode.PartialContent)
                {
                    Content = new ByteArrayContent(part),
                    RequestMessage = request,
                };
                answer.Content.Headers.ContentRange = new ContentRangeHeaderValue(
                    from.Value + (BoundedRangeFault == "short" ? 1 : 0), to, body.Length);
                return answer;
            }
            long start = IgnoreRange ? 0 : from ?? 0;
            int dropAt = int.MaxValue;
            lock (_flightLock)
            {
                if (Drops.TryGetValue(sha, out Queue<long>? drops) && drops.Count > 0 && drops.Peek() > start)
                {
                    dropAt = (int)(drops.Dequeue() - start);
                }
            }
            if (start > 0 || dropAt != int.MaxValue)
            {
                HttpResponseMessage slice = new(start > 0 ? HttpStatusCode.PartialContent : HttpStatusCode.OK)
                {
                    Content = new StreamContent(new DroppingStream(body[(int)start..], dropAt)),
                    RequestMessage = request,
                };
                if (start > 0)
                {
                    slice.Content.Headers.ContentRange = new ContentRangeHeaderValue(start, body.Length - 1, body.Length);
                }
                return slice;
            }
        }
        return new HttpResponseMessage(HttpStatusCode.OK)
        {
            Content = new ByteArrayContent(body),
            RequestMessage = AnswerFrom is null ? request : new HttpRequestMessage(HttpMethod.Get, AnswerFrom),
        };
    }
}

/// <summary>A response body that fails like a reset connection once it has given dropAt bytes.</summary>
internal sealed class DroppingStream(byte[] data, int dropAt) : Stream
{
    private int _position;
    public override bool CanRead => true;
    public override bool CanSeek => false;
    public override bool CanWrite => false;
    public override long Length => throw new NotSupportedException();
    public override long Position
    {
        get => _position;
        set => throw new NotSupportedException();
    }

    public override int Read(byte[] buffer, int offset, int count)
    {
        if (_position >= dropAt)
        {
            throw new IOException("the connection was reset");
        }
        int read = Math.Min(Math.Min(count, data.Length - _position), dropAt - _position);
        Array.Copy(data, _position, buffer, offset, read);
        _position += read;
        return read;
    }

    public override void Flush() { }
    public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
    public override void SetLength(long value) => throw new NotSupportedException();
    public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
}

/// <summary>A release built and signed here, for what the committed fixture cannot hold (gzip
/// objects are archives, which the vendored-binary gate keeps out of the tree).</summary>
internal sealed class SyntheticRelease
{
    /// <summary>pieces: files published as pieces of these sizes (release format v2), and
    /// wholeSha: a file's listed SHA-256 when it should not match its bytes. updaterSchema: also
    /// publish an updater document of that schema for the setup/ files, naming updaterEntry, and
    /// sign its hash into the pointer (#3771). channel: the one channel the host has a pointer for.</summary>
    public SyntheticRelease(IReadOnlyDictionary<string, byte[]> files, string version = "2026.09.26.2",
                            IReadOnlyDictionary<string, int[]>? pieces = null, string? schema = null,
                            IReadOnlyDictionary<string, string>? wholeSha = null, string? updaterSchema = null,
                            string updaterEntry = "MattekarSetup.exe", string channel = "stable", ECDsa? signingKey = null)
    {
        Version = version;
        using ECDsa? generatedKey = signingKey is null ? ECDsa.Create(ECCurve.NamedCurves.nistP256) : null;
        ECDsa key = signingKey ?? generatedKey!;
        PublicKey = key.ExportSubjectPublicKeyInfo();
        List<JsonNode> entries = new();
        foreach ((string path, byte[] body) in files.OrderBy(pair => pair.Key, StringComparer.Ordinal))
        {
            string sha = wholeSha?.GetValueOrDefault(path) ?? PlayerRelease.Sha256Hex(body);
            if (pieces?.GetValueOrDefault(path) is int[] sizes)
            {
                JsonArray listed = new();
                int offset = 0;
                foreach (int size in sizes)
                {
                    listed.Add(Host(body[offset..(offset + size)]));
                    offset += size;
                }
                entries.Add(new JsonObject
                {
                    ["path"] = path, ["pieces"] = listed, ["sha256"] = sha, ["size"] = body.Length,
                });
                continue;
            }
            JsonObject entry = Host(body);
            entry["path"] = path;
            entries.Add(entry);
        }
        JsonObject release = new()
        {
            ["file_count"] = entries.Count, ["files"] = new JsonArray([.. entries]),
            ["map_manifest"] = "https://maps.example.test/manifest.json", ["rehearsal"] = false,
            ["schema"] = schema ?? PlayerRelease.ReleaseSchema,
            ["size_bytes"] = files.Values.Sum(body => (long)body.Length), ["version"] = Version,
        };
        byte[] releaseBytes = Encoding.ASCII.GetBytes(release.ToJsonString());
        Hosted[$"releases/{Version}/release.json"] = releaseBytes;
        JsonObject signed = new()
        {
            ["channel"] = channel, ["published"] = "2026-09-26T12:00:00Z", ["rehearsal"] = false,
            ["release_sha256"] = PlayerRelease.Sha256Hex(releaseBytes), ["version"] = Version,
            // Written by the publisher for retire alone (#4236); setup must read past it.
            ["replaced"] = new JsonArray(new JsonObject { ["until"] = "2026-09-26T12:00:00Z", ["version"] = "2026.09.25.1" }),
        };
        if (updaterSchema is not null)
        {
            JsonArray listed = new();
            foreach (JsonNode entry in entries.Where(entry => ((string)entry["path"]!).StartsWith("setup/", StringComparison.Ordinal)))
            {
                JsonObject copy = (JsonObject)entry.DeepClone();
                copy["path"] = ((string)entry["path"]!)["setup/".Length..];
                listed.Add(copy);
            }
            UpdaterBytes = Encoding.ASCII.GetBytes(new JsonObject
            {
                ["entry"] = updaterEntry, ["files"] = listed, ["schema"] = updaterSchema, ["version"] = Version,
            }.ToJsonString());
            Hosted[$"releases/{Version}/updater.json"] = UpdaterBytes;
            signed["updater"] = PlayerRelease.Sha256Hex(UpdaterBytes);
        }
        string pointer = signed.ToJsonString();
        byte[] signature = key.SignData(Encoding.ASCII.GetBytes(pointer), HashAlgorithmName.SHA256,
                                        DSASignatureFormat.Rfc3279DerSequence);
        Hosted[$"channels/{channel}.json"] = Encoding.ASCII.GetBytes(new JsonObject
        {
            ["key_id"] = PlayerRelease.KeyId(PublicKey), ["pointer"] = pointer,
            ["schema"] = PlayerRelease.ChannelSchema, ["signature"] = Convert.ToBase64String(signature),
        }.ToJsonString());
    }

    public string Version { get; }
    public byte[] PublicKey { get; }
    public byte[]? UpdaterBytes { get; }
    public Dictionary<string, byte[]> Hosted { get; } = new(StringComparer.Ordinal);

    /// <summary>Host one object (gzip when strictly smaller) and return its entry.</summary>
    private JsonObject Host(byte[] body)
    {
        string sha = PlayerRelease.Sha256Hex(body);
        using MemoryStream packed = new();
        using (GZipStream gzip = new(packed, CompressionLevel.Optimal, leaveOpen: true))
        {
            gzip.Write(body);
        }
        bool useGzip = packed.Length < body.Length;
        byte[] stored = useGzip ? packed.ToArray() : body;
        Hosted[$"objects/{sha}"] = stored;
        return new JsonObject
        {
            ["sha256"] = sha, ["size"] = body.Length,
            ["stored"] = useGzip ? "gzip" : "raw", ["stored_size"] = stored.Length,
        };
    }
}
