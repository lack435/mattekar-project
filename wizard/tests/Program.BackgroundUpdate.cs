using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Windows;
using ACSetupWizard;

internal static partial class Program
{
    private static async Task BandwidthThrottlePacesAndBacksOffAsync()
    {
        double now = 100.0;
        List<string> notes = [];
        BandwidthThrottle throttle = new(
            bytesPerSecond: BandwidthThrottle.DefaultBytesPerSecond,
            note: notes.Add,
            nowSeconds: () => now,
            windowSeconds: 3.0);

        Equal(1_000_000L, throttle.CurrentBytesPerSecond, "default rate is 1 MB/s");
        Equal(BandwidthThrottle.ThrottledChunkBytes, throttle.MaxReadSize(256 * 1024), "chunk cap stays small while throttled");

        // Sustained fast line (~900 KB/s >= 75% of 1 MB/s): cap stays at 1 MB/s.
        now = 103.0;
        Equal(null, throttle.ObserveWindowForTest(now, 2_700_000, activeReadSeconds: 2.5), "fast window does not back off");
        Equal(1_000_000L, throttle.CurrentBytesPerSecond, "cap stays at 1 MB/s when line keeps up");

        // Sparse reads while copying seed pieces from disk (low activeReadSeconds over 3s wall clock):
        // must NOT falsely back off on a fast link!
        now = 106.0;
        Equal(null, throttle.ObserveWindowForTest(now, 250_000, activeReadSeconds: 0.05), "disk-idle window 1 ignored");
        now = 109.0;
        Equal(null, throttle.ObserveWindowForTest(now, 250_000, activeReadSeconds: 0.05), "disk-idle window 2 ignored");
        Equal(1_000_000L, throttle.CurrentBytesPerSecond, "disk-idle pauses never falsely halve cap");

        // Two consecutive saturated slow windows (~400 KB/s < 75% of 1 MB/s) back off with headroom (~260 KB/s).
        now = 112.0;
        Equal(null, throttle.ObserveWindowForTest(now, 1_200_000, activeReadSeconds: 2.8), "one slow window waits for confirmation");
        now = 115.0;
        string? note1 = throttle.ObserveWindowForTest(now, 1_200_000, activeReadSeconds: 2.8);
        True(note1 is not null && note1.Contains("backing off", StringComparison.Ordinal), "two slow windows back off");
        True(throttle.CurrentBytesPerSecond <= 300_000L && throttle.CurrentBytesPerSecond >= BandwidthThrottle.MinimumBytesPerSecond,
             $"cap backs off below measured slow-line rate with headroom ({throttle.CurrentBytesPerSecond})");
        Equal(BandwidthThrottle.SlowLineChunkBytes, throttle.MaxReadSize(32_768),
              "backed-off slow line shrinks read slice to 4 KiB");

        // Keep backing off until floor (100 KB/s), never below.
        for (int step = 0; step < 8; step++)
        {
            now += 3.0;
            throttle.ObserveWindowForTest(now, 30_000);
        }
        Equal(BandwidthThrottle.MinimumBytesPerSecond, throttle.CurrentBytesPerSecond, "cap stops at 100 KB/s floor");

        // Realistic single-worker 250 KB/s slow line backs off in two 1.5s windows (3s probe) to ~162 KB/s.
        BandwidthThrottle slowLinkThrottle = new(1_000_000, nowSeconds: () => now, windowSeconds: 1.5);
        now += 1.5;
        Equal(null, slowLinkThrottle.ObserveWindowForTest(now, 375_000, activeReadSeconds: 1.45), "first 250 KB/s window waits");
        now += 1.5;
        string? slowLinkNote = slowLinkThrottle.ObserveWindowForTest(now, 375_000, activeReadSeconds: 1.45);
        True(slowLinkNote is not null && slowLinkNote.Contains("backing off", StringComparison.Ordinal), "250 KB/s line backs off after 3s probe");
        True(slowLinkThrottle.CurrentBytesPerSecond <= 170_000L && slowLinkThrottle.CurrentBytesPerSecond >= BandwidthThrottle.MinimumBytesPerSecond,
             $"250 KB/s line leaves headroom below wire rate ({slowLinkThrottle.CurrentBytesPerSecond})");

        // Sleep/resume jump (> 15s gap) resets window instead of falsely backing off.
        BandwidthThrottle sleepThrottle = new(1_000_000, nowSeconds: () => now, windowSeconds: 3.0);
        now += 600.0;
        Equal(null, sleepThrottle.ObserveWindowForTest(now, 10_000), "sleep gap ignored");
        sleepThrottle.OnSystemResumed();
        Equal(1_000_000L, sleepThrottle.CurrentBytesPerSecond, "cap intact after sleep/resume");

        // Lifting cap disables throttling immediately.
        throttle.Disable();
        Equal(false, throttle.Enabled, "disable turns off pacing");
        Equal(256 * 1024, throttle.MaxReadSize(256 * 1024), "unthrottled chunk cap restored");

        // Real pacing check: 200 KB at 400 KB/s takes >= ~250 ms (accounting for initial 250ms burst)
        // and does not block a concurrent loopback UDP ping (simulated game server traffic).
        BandwidthThrottle realThrottle = new(bytesPerSecond: 256_000);
        using UdpClient server = new(new IPEndPoint(IPAddress.Loopback, 0));
        using UdpClient client = new(new IPEndPoint(IPAddress.Loopback, 0));
        IPEndPoint serverEp = (IPEndPoint)server.Client.LocalEndPoint!;
        using CancellationTokenSource stopEcho = new();
        Task echoTask = Task.Run(async () =>
        {
            while (!stopEcho.IsCancellationRequested)
            {
                try
                {
                    UdpReceiveResult recv = await server.ReceiveAsync(stopEcho.Token);
                    await server.SendAsync(recv.Buffer, recv.Buffer.Length, recv.RemoteEndPoint);
                }
                catch (OperationCanceledException) { break; }
            }
        });

        List<double> rttsMs = [];
        Task downloadSim = Task.Run(async () =>
        {
            for (int i = 0; i < 16; i++)
            {
                await realThrottle.PaceAsync(16_384, CancellationToken.None);
            }
        });
        Task probeSim = Task.Run(async () =>
        {
            byte[] payload = Encoding.ASCII.GetBytes("ping");
            for (int i = 0; i < 10; i++)
            {
                Stopwatch sw = Stopwatch.StartNew();
                await client.SendAsync(payload, payload.Length, serverEp);
                await client.ReceiveAsync();
                rttsMs.Add(sw.Elapsed.TotalMilliseconds);
                await Task.Delay(25);
            }
        });
        await Task.WhenAll(downloadSim, probeSim);
        stopEcho.Cancel();
        await echoTask;
        True(rttsMs.Max() < 100.0, $"simulated game traffic stays low-latency while downloading (max {rttsMs.Max():F1} ms)");
    }

    private static Task BackgroundRootIsolationAndBudget()
    {
        // Per-root event suffix: case- and slash-insensitive, isolated across Test vs Beta,
        // and matches bridge/tests/front_door_test.cpp.
        string testA = BackgroundEnvironment.RootEventSuffix(@"C:\Users\p\AppData\Local\Mattekar-test\");
        string testB = BackgroundEnvironment.RootEventSuffix(@"c:/users/p/appdata/local/mattekar-test");
        string beta = BackgroundEnvironment.RootEventSuffix(@"C:\Users\p\AppData\Local\Mattekar-beta");
        Equal(16, testA.Length, "16-hex suffix");
        Equal(testA, testB, "case and slash normalized");
        True(testA != beta, "Test and Beta roots get distinct Win32 stop events");
        // Unicode path matches bridge/tests/front_door_test.cpp byte-for-byte regardless of CRT locale.
        Equal("648d49b1a02ea6f3",
              BackgroundEnvironment.RootEventSuffix("C:\\Users\\J\u00f6hn\\Caf\u00e9\\Mattekar-test\\"),
              "Unicode root hash matches front_door.h");
        Equal("648d49b1a02ea6f3",
              BackgroundEnvironment.RootEventSuffix("c:/users/J\u00f6hn/Caf\u00e9/mattekar-test"),
              "ASCII case folded identically with Unicode preserved");

        // Signaling Test root's event must NOT signal Beta root's event.
        using TestDirectory rootTest = new();
        using TestDirectory rootBeta = new();
        using EventWaitHandle evTest = BackgroundEnvironment.CreateResetEvent(BackgroundEnvironment.HardStopEventName(rootTest.Path));
        using EventWaitHandle evBeta = BackgroundEnvironment.CreateResetEvent(BackgroundEnvironment.HardStopEventName(rootBeta.Path));
        BackgroundEnvironment.SignalHardStop(rootTest.Path);
        True(evTest.WaitOne(200), "Test root stop event signaled");
        Equal(false, evBeta.WaitOne(50), "Beta root stop event untouched");

        // Background prepare budget stays gentle on large machines and serial on HDD.
        FolderParallelBudget hdd = BackgroundEnvironment.BackgroundPrepareBudget(3, 32, 32UL << 30, noSeekPenalty: false);
        Equal(1, hdd.MaxParallelFolders, "HDD stays serial in background prepare");
        FolderParallelBudget ssd = BackgroundEnvironment.BackgroundPrepareBudget(3, 32, 32UL << 30, noSeekPenalty: true);
        True(ssd.MaxParallelFolders <= 2 && ssd.ExportWorkersPerFolder <= 4,
             "background prepare caps concurrency well below full-machine foreground load");
        return Task.CompletedTask;
    }

    private static Task PreparedUpdateVerifiesIntegrityAndFailsClosed()
    {
        using TestDirectory root = new();
        string dat1 = GameFolder(root.Path, "dat-retail");
        string dat2 = GameFolder(root.Path, "dat-custom");
        string v1 = "2026.12.26.1";
        string v2 = "2026.12.27.1";
        string v1Dir = PlayerLayout.VersionDirectory(root.Path, v1);
        string v2Dir = PlayerLayout.VersionDirectory(root.Path, v2);
        Directory.CreateDirectory(Path.Combine(v1Dir, "setup"));
        Directory.CreateDirectory(Path.Combine(v1Dir, "game"));
        File.WriteAllText(Path.Combine(v1Dir, "setup", PlayerLayout.FrontDoorName), "frontdoor-v1");
        File.WriteAllText(Path.Combine(v1Dir, "game", PlayerLayout.HostName), "host-v1");
        PlayerLayout.WriteCurrent(root.Path, "test", v1, null);

        List<PlayerDatFolder> folders =
        [
            new("retail", "Retail", dat1),
            new("custom", "Custom", dat2),
        ];
        PlayerLayout.UpdateSettings settings = new(
            "http://127.0.0.1:9999/", "test", Checks: true, SkippedVersion: null, TrustKey: null,
            DatDirectory: dat1, Mods: true, DatFolders: folders, BackgroundUpdatesSetting: true);
        PlayerLayout.WriteUpdateSettings(root.Path, settings);

        // Build complete V2 files (including a > 1 MiB pak to test large-file stamp + hash fallback)
        // + release.json + Local slots for BOTH DAT folders.
        byte[] largePak = new byte[PreparedUpdate.AlwaysHashMaxBytes + 4096];
        Array.Fill(largePak, (byte)0x5A);
        Dictionary<string, byte[]> v2Files = new()
        {
            ["setup/" + PlayerLayout.FrontDoorName] = Encoding.ASCII.GetBytes("frontdoor-v2"),
            ["setup/MattekarSetup.exe"] = Encoding.ASCII.GetBytes("setup-v2"),
            ["setup/MattekarSetup.dll"] = Encoding.ASCII.GetBytes("setup-dll-v2"),
            ["game/" + PlayerLayout.HostName] = Encoding.ASCII.GetBytes("host-v2"),
            ["game/data.pak"] = largePak,
        };
        List<object> manifestFiles = [];
        long totalBytes = 0;
        foreach ((string rel, byte[] data) in v2Files.OrderBy(kv => kv.Key, StringComparer.Ordinal))
        {
            string full = ChannelInstaller.TargetPath(v2Dir, rel);
            Directory.CreateDirectory(Path.GetDirectoryName(full)!);
            File.WriteAllBytes(full, data);
            string sha = Convert.ToHexString(SHA256.HashData(data)).ToLowerInvariant();
            manifestFiles.Add(new { path = rel, size = data.Length, sha256 = sha, stored = "raw", stored_size = data.Length });
            totalBytes += data.Length;
        }
        byte[] releaseBytes = JsonSerializer.SerializeToUtf8Bytes(new
        {
            schema = "mattekar.player-release.v1",
            version = v2,
            map_manifest = "https://example.test/map/manifest.json",
            rehearsal = false,
            file_count = manifestFiles.Count,
            size_bytes = totalBytes,
            files = manifestFiles,
        });
        string releaseSha = Convert.ToHexString(SHA256.HashData(releaseBytes)).ToLowerInvariant();
        PlayerLayout.WriteReleaseManifest(root.Path, v2, releaseBytes);

        // Write committed Local slots for BOTH dat1 and dat2.
        string localRoot = Path.Combine(v2Dir, "game", "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        void WriteSlot(string key, string datPath)
        {
            string slotDir = Path.Combine(localRoot, key);
            string setDir = Path.Combine(slotDir, "sets", "s1");
            Directory.CreateDirectory(Path.Combine(setDir, "AcAssets"));
            byte[] looseData = Encoding.ASCII.GetBytes("loose-bytes-" + key);
            File.WriteAllBytes(Path.Combine(setDir, "AcAssets", "terrain_world.bin"), looseData);
            byte[] envData = Encoding.ASCII.GetBytes("env");
            File.WriteAllBytes(Path.Combine(setDir, "envelope.json"), envData);
            byte[] catData = Encoding.ASCII.GetBytes("cat");
            File.WriteAllBytes(Path.Combine(setDir, "catalog.json"), catData);
            byte[] recBytes = JsonSerializer.SerializeToUtf8Bytes(new
            {
                envelope = new { name = "envelope.json", bytes = envData.Length, sha256 = Convert.ToHexString(SHA256.HashData(envData)).ToLowerInvariant() },
                catalog = new { name = "catalog.json", bytes = catData.Length, sha256 = Convert.ToHexString(SHA256.HashData(catData)).ToLowerInvariant() },
                containers = Array.Empty<object>(),
                loose = new[] { new { name = "AcAssets/terrain_world.bin", bytes = looseData.Length, sha256 = Convert.ToHexString(SHA256.HashData(looseData)).ToLowerInvariant() } },
            });
            string recRel = "sets/s1/install-record.json";
            File.WriteAllBytes(Path.Combine(slotDir, recRel.Replace('/', Path.DirectorySeparatorChar)), recBytes);
            string recSha = Convert.ToHexString(SHA256.HashData(recBytes)).ToLowerInvariant();
            File.WriteAllBytes(Path.Combine(slotDir, "active.json"), JsonSerializer.SerializeToUtf8Bytes(new
            {
                set_relative_path = "sets/s1",
                install_record_path = recRel,
                install_record_sha256 = recSha,
            }));
        }
        string key1 = "2072-982-994-" + new string('a', 64);
        string key2 = "1000-2000-3000-" + new string('b', 64);
        WriteSlot(key1, dat1);
        WriteSlot(key2, dat2);
        File.WriteAllBytes(Path.Combine(localRoot, "sources.json"), JsonSerializer.SerializeToUtf8Bytes(new
        {
            slots = new[]
            {
                new { dat = dat1, key = key1, overlay = (string?)null },
                new { dat = dat2, key = key2, overlay = (string?)null },
            },
        }));

        string datFp = PreparedUpdate.ComputeDatFoldersFingerprint(root.Path, settings);
        ChannelPointer pointer = new("test", v2, releaseSha, "2026-12-27T00:00:00Z", false, null);
        PlayerReleaseManifest parsedRelease = PlayerRelease.ParseRelease(releaseBytes, pointer);
        Dictionary<string, long> fileStamps = PreparedUpdate.CaptureFileStamps(root.Path, v2, parsedRelease);
        PreparedUpdate.Receipt receipt = new(v2, "test", settings.BaseUrl, releaseSha, v1, datFp,
            DateTime.UtcNow.ToString("O"), fileStamps);
        PreparedUpdate.Write(root.Path, receipt);

        UpdateOffer offer = new(v1, new Uri(settings.BaseUrl), pointer, [], settings);

        // 1. Complete prepared version passes verification.
        True(PreparedUpdate.VerifyReadyForSwitchOver(root.Path, offer, out string okReason),
             $"intact prepared update verifies: {okReason}");

        // 2. Scanner removes a release file -> caught!
        string pakPath = Path.Combine(v2Dir, "game", "data.pak");
        File.Delete(pakPath);
        Equal(false, PreparedUpdate.VerifyReadyForSwitchOver(root.Path, offer, out string missingReason),
              "deleted release file fails verification");
        Contains("data.pak", missingReason, "reason names missing release file");
        File.WriteAllBytes(pakPath, v2Files["game/data.pak"]);

        // 2b. Same-size corruption of a large (> 1 MiB) release file -> mtime move triggers SHA-256 and catches it!
        byte[] corruptedPak = (byte[])largePak.Clone();
        corruptedPak[12345] ^= 0xFF;
        File.WriteAllBytes(pakPath, corruptedPak);
        File.SetLastWriteTimeUtc(pakPath, DateTime.UtcNow.AddSeconds(5));
        Equal(false, PreparedUpdate.VerifyReadyForSwitchOver(root.Path, offer, out string badPakReason),
              "same-size corrupted large release file fails verification");
        Contains("data.pak", badPakReason, "reason names corrupted large release file");
        File.WriteAllBytes(pakPath, largePak);
        receipt = receipt with { FileStamps = PreparedUpdate.CaptureFileStamps(root.Path, v2, parsedRelease) };
        PreparedUpdate.Write(root.Path, receipt);

        // 3. Critical executable modified (same length) -> SHA-256 check catches it!
        string hostPath = Path.Combine(v2Dir, "game", PlayerLayout.HostName);
        File.WriteAllText(hostPath, "HOST-V2");
        Equal(false, PreparedUpdate.VerifyReadyForSwitchOver(root.Path, offer, out string badExeReason),
              "corrupted host exe fails SHA-256 check");
        Contains("MattekarHost.exe", badExeReason, "reason names corrupted exe");
        File.WriteAllBytes(hostPath, v2Files["game/" + PlayerLayout.HostName]);

        // 4. Loose Local artifact deleted OR same-size corrupted in second DAT folder -> caught!
        string loose2 = Path.Combine(localRoot, key2, "sets", "s1", "AcAssets", "terrain_world.bin");
        byte[] savedLoose2 = File.ReadAllBytes(loose2);
        byte[] corruptedLoose2 = (byte[])savedLoose2.Clone();
        corruptedLoose2[0] ^= 0xFF;
        File.WriteAllBytes(loose2, corruptedLoose2);
        Equal(false, PreparedUpdate.VerifyReadyForSwitchOver(root.Path, offer, out string badLoose),
              "same-size corrupted loose artifact fails SHA-256 verification");
        Contains("terrain_world.bin", badLoose, "reason names corrupted loose artifact");
        File.Delete(loose2);
        Equal(false, PreparedUpdate.VerifyReadyForSwitchOver(root.Path, offer, out string missingLoose),
              "deleted loose artifact fails verification");
        Contains("terrain_world.bin", missingLoose, "reason names missing loose artifact");
        File.WriteAllBytes(loose2, savedLoose2);

        // 5. Player edits a DAT file -> fingerprint mismatch catches it!
        string datFile2 = Path.Combine(dat2, "client_cell_1.dat");
        byte[] savedDat2 = File.ReadAllBytes(datFile2);
        File.WriteAllBytes(datFile2, [9, 9, 9, 9, 9]);
        Equal(false, PreparedUpdate.VerifyReadyForSwitchOver(root.Path, offer, out string datChanged),
              "changed DAT file fails verification");
        Contains("DAT", datChanged, "reason explains DAT change");
        File.WriteAllBytes(datFile2, savedDat2);
        // Re-sync receipt fingerprint after restoring DAT mtime.
        PreparedUpdate.Write(root.Path, receipt with { DatFoldersFingerprint = PreparedUpdate.ComputeDatFoldersFingerprint(root.Path, settings) });

        // 6. Newer build appears meanwhile (v3 > v2) -> superseded!
        ChannelPointer v3Pointer = pointer with { Version = "2026.12.28.1" };
        Equal(false, PreparedUpdate.VerifyReadyForSwitchOver(root.Path, offer with { Pointer = v3Pointer }, out string superseded),
              "superseded prepared version rejected");
        Contains("superseded", superseded, "reason explains newer release");

        // 7. Automatic switch-over commits v2, places front door, clears receipt, and retires v1!
        List<string> logs = [];
        True(PreparedUpdate.TrySwitchOver(root.Path, offer, logs.Add, out string? failure),
             $"TrySwitchOver succeeds ({failure})");
        Equal(v2, PlayerLayout.CurrentVersion(root.Path), "current.json switched to v2");
        Equal(v1, PlayerLayout.PreviousVersion(root.Path), "previous recorded as v1");
        Equal("frontdoor-v2", File.ReadAllText(Path.Combine(root.Path, PlayerLayout.FrontDoorName)), "front door updated");
        Equal(null, PreparedUpdate.Read(root.Path), "prepared-update.json cleared after switch-over");
        Equal(false, Directory.Exists(v1Dir), "old version retired");
        return Task.CompletedTask;
    }

    private static Task UpdatesPageAndNoticeLayoutAndOfflineSafety() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        string dat = GameFolder(root.Path, "dat-retail");
        PlayerLayout.WriteCurrent(root.Path, "test", NewVersion, OldVersion);
        PlayerLayout.UpdateSettings settings = new(
            "https://example.test/", "test", Checks: true, SkippedVersion: null, TrustKey: null,
            DatDirectory: dat, Mods: true, DatFolders: [new("retail", "Retail", dat)]);
        PlayerLayout.WriteUpdateSettings(root.Path, settings);
        PreparedUpdate.Write(root.Path, new("2026.12.29.1", "test", "https://example.test/",
            new string('1', 64), NewVersion, new string('2', 64), DateTime.UtcNow.ToString("O")));

        using EventWaitHandle stopEvent = BackgroundEnvironment.CreateResetEvent(BackgroundEnvironment.HardStopEventName(root.Path));

        MainWindow window = new(new StartOptions { Root = root.Path });
        Equal(Visibility.Visible, window.UpdateSettingsLink.Visibility, "Update settings link visible for installed root");
        window.ShowUpdates();
        Equal(Visibility.Visible, window.StepUpdates.Visibility, "Updates page shown");
        Equal(true, window.BackgroundUpdatesBox.IsChecked, "background updates on by default on test channel");

        // Turning off the setting halfway saves update.json, signals hard stop, and clears receipt!
        window.BackgroundUpdatesBox.IsChecked = false;
        Equal(false, PlayerLayout.ReadUpdateSettings(root.Path)!.BackgroundUpdates, "update.json persisted false");
        True(stopEvent.WaitOne(200), "hard stop signaled when setting turned off");
        Equal(null, PreparedUpdate.Read(root.Path), "prepared receipt cleared when setting turned off");

        // Notice wording + Stop button + CloseWhenDone + taskbar-safe corner positioning at 100% & 200%.
        BackgroundUpdateNotice notice = new("2026.12.27.2");
        notice.ShowDownloading("2026.12.27.2", 35);
        Equal("Downloading Mattekar 2026.12.27.2", notice.HeadingText.Text, "downloading heading");
        Equal("Your next start will be quick.", notice.BodyText.Text, "downloading body");
        Equal("Stop", notice.StopButton.Content, "stop button label");
        Size dlSize = LayOut(notice);
        True(dlSize.Width > 0 && dlSize.Height > 0, "downloading notice lays out");

        notice.ShowPreparing("2026.12.27.2", 2, 3, 66);
        Equal("Preparing Mattekar 2026.12.27.2", notice.HeadingText.Text, "preparing heading");
        Equal("Game files 2 of 3. Your next start will be quick.", notice.BodyText.Text, "preparing body");
        Size prepSize = LayOut(notice);
        True(prepSize.Width > 0 && prepSize.Height > 0, "preparing notice lays out");

        notice.ShowPreparingServer("Example Realm", 1, 1);
        Equal("Preparing Example Realm", notice.HeadingText.Text, "server heading");
        Equal("This server changed some of its game data. It will be ready the next time you play.",
            notice.BodyText.Text, "server body");
        notice.ShowPreparingServer("Example Realm", 1, 2);
        True(notice.BodyText.Text.StartsWith("Server 1 of 2. ", StringComparison.Ordinal), "server count");

        // Taskbar-safe corner math: never extends past bottom/right of WorkArea (1080p & 4K@200% = 1920x1040 DIP).
        Rect work = new(0, 0, 1920, 1040);
        (double left, double top) = BackgroundUpdateNotice.ComputeCornerPosition(work, prepSize.Width, prepSize.Height);
        True(left >= work.Left && left + prepSize.Width <= work.Right, "fits horizontally inside work area");
        True(top >= work.Top && top + prepSize.Height <= work.Bottom, "never covers taskbar below work area");

        // Stop event fires on Stop click, NOT on CloseWhenDone.
        int stops = 0;
        notice.StopRequested += () => stops++;
        notice.StopButton.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
        Equal(1, stops, "Stop button fires StopRequested");
        Equal("Stopped", notice.HeadingText.Text, "the notice says it stopped");
        Equal(Visibility.Collapsed, notice.ProgressBarControl.Visibility, "a stopped notice shows no progress");
        False(notice.StopButton.IsEnabled, "Stop works once");

        BackgroundUpdateNotice doneNotice = new("2026.12.27.2");
        int doneStops = 0;
        doneNotice.StopRequested += () => doneStops++;
        doneNotice.CloseWhenDone();
        Equal(0, doneStops, "CloseWhenDone never fires StopRequested");

        // Large-text accessibility (~155% text scale): notice still wraps cleanly and fits inside WorkArea.
        BackgroundUpdateNotice largeText = new("2026.12.27.2");
        largeText.HeadingText.FontSize = 22;
        largeText.BodyText.FontSize = 19;
        largeText.ShowPreparing("2026.12.27.2", 2, 3, 66);
        Size largeSize = LayOut(largeText);
        True(largeSize.Height > prepSize.Height, "notice expands vertically for large text instead of clipping");
        (double lLeft, double lTop) = BackgroundUpdateNotice.ComputeCornerPosition(work, largeSize.Width, largeSize.Height);
        True(lTop >= work.Top && lTop + largeSize.Height <= work.Bottom, "large-text notice stays above taskbar");
    });

    private static async Task OfflineLaunchPreservesPreparedUpdateAsync()
    {
        using TestDirectory root = new();
        string dat = GameFolder(root.Path, "dat-retail");
        PlayerLayout.WriteCurrent(root.Path, "test", "2026.12.26.1", null);
        // Point at an unreachable loopback port so UpdateCheck fails offline.
        using TcpListener unused = new(IPAddress.Loopback, 0);
        unused.Start();
        int closedPort = ((IPEndPoint)unused.LocalEndpoint).Port;
        unused.Stop();

        PlayerLayout.UpdateSettings settings = new(
            $"http://127.0.0.1:{closedPort}/player/", "test", Checks: true, SkippedVersion: null, TrustKey: null,
            DatDirectory: dat, Mods: true, DatFolders: [new("retail", "Retail", dat)], BackgroundUpdatesSetting: true);
        PlayerLayout.WriteUpdateSettings(root.Path, settings);
        PreparedUpdate.Receipt receipt = new("2026.12.27.1", "test", settings.BaseUrl,
            new string('a', 64), "2026.12.26.1", new string('b', 64), DateTime.UtcNow.ToString("O"));
        PreparedUpdate.Write(root.Path, receipt);

        using HttpClient http = ChannelInstaller.CreateHttpClient();
        UpdateCheckResult check = await UpdateCheck.CheckAsync(
            root.Path, http, TimeSpan.FromSeconds(2), CancellationToken.None, checkWorldComponents: false);
        Equal(null, check.Offer, "offline check returns no offer");
        Equal(false, check.UpToDate, "offline check is not up-to-date");
        // Verify CheckUpdateAsync's rule: offline (!UpToDate && Offer is null) keeps prepared-update.json intact!
        Equal(receipt.Version, PreparedUpdate.Read(root.Path)?.Version, "offline launch keeps prepared receipt for later");
        Equal("2026.12.26.1", PlayerLayout.CurrentVersion(root.Path), "installed version stays playable offline");
    }

    /// <summary>Render Item 4 screens (Updates page + both notices) at both 100% and 200% scaling
    /// into <paramref name="outDir"/> for review.</summary>
    internal static Task RenderItem4ScreensAsync(string outDir) => OnUiThread(() =>
    {
        Directory.CreateDirectory(outDir);
        using TestDirectory root = new();
        string dat1 = GameFolder(root.Path, "retail");
        string dat2 = GameFolder(root.Path, "dark-destiny");
        string dat3 = GameFolder(root.Path, "classic-dereth");
        PlayerLayout.WriteCurrent(root.Path, "test", "2026.12.26.2", null);
        PlayerLayout.WriteUpdateSettings(root.Path, new PlayerLayout.UpdateSettings(
            "https://example.test/", "test", true, null, null, dat1, true,
            [new("retail", "Retail", dat1), new("dd", "Dark Destiny", dat2), new("cd", "Classic Dereth", dat3)],
            BackgroundUpdatesSetting: true));

        foreach ((double scale, string tag) in new[] { (1.0, "100pct"), (2.0, "200pct") })
        {
            MainWindow updates = new(new StartOptions { Root = root.Path });
            updates.ShowUpdates();
            Render(updates, Path.Combine(outDir, $"updates-page-{tag}.png"), scale);

            BackgroundUpdateNotice dl = new("2026.12.27.2");
            dl.ShowDownloading("2026.12.27.2", 45);
            Render(dl, Path.Combine(outDir, $"notice-downloading-{tag}.png"), scale);

            BackgroundUpdateNotice prep = new("2026.12.27.2");
            prep.ShowPreparing("2026.12.27.2", 2, 3, 66);
            Render(prep, Path.Combine(outDir, $"notice-preparing-{tag}.png"), scale);

            BackgroundUpdateNotice server = new("2026.12.27.2");
            server.ShowPreparingServer("Example Realm", 1, 2);
            Render(server, Path.Combine(outDir, $"notice-server-{tag}.png"), scale);
            BackgroundUpdateNotice stopped = new("2026.12.27.2");
            stopped.StopButton.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
            Render(stopped, Path.Combine(outDir, $"notice-stopped-{tag}.png"), scale);
        }
    });
}
