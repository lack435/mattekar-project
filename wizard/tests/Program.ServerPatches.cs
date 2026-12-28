using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text.Json;
using ACSetupWizard;

internal static partial class Program
{
    private static async Task ServerPatchesArePreparedAfterTheGameClosesAsync()
    {
        using TestDirectory temp = new();
        string root = Path.Combine(temp.Path, "install");
        string dat = GameFolder(temp.Path, "retail");
        const string version = "2026.12.26.1";
        string baseKey = "2072-982-994-" + new string('a', 64);
        string game = Path.Combine(PlayerLayout.VersionDirectory(root, version), "game");
        string local = Path.Combine(game, "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        string tools = Path.Combine(PlayerLayout.VersionDirectory(root, version), "tools");
        Directory.CreateDirectory(Path.Combine(tools, "rendition"));
        Directory.CreateDirectory(local);
        PlayerLayout.WriteCurrent(root, "test", version, null);

        // An unreachable channel: no newer release, so the run turns to the joined servers.
        using TcpListener unused = new(IPAddress.Loopback, 0);
        unused.Start();
        int closedPort = ((IPEndPoint)unused.LocalEndpoint).Port;
        unused.Stop();
        PlayerLayout.WriteUpdateSettings(root, new($"http://127.0.0.1:{closedPort}/player/", "test", Checks: true,
            SkippedVersion: null, TrustKey: null, DatDirectory: dat, Mods: true,
            DatFolders: [new("retail", "Retail", dat)], BackgroundUpdatesSetting: true));

        // A processor that records each overlay it prepares and registers its slot, as the real one does.
        string record = Path.Combine(temp.Path, "prepared.txt");
        string slowMarker = Path.Combine(temp.Path, "slow");
        string failMarker = Path.Combine(temp.Path, "fail");
        File.WriteAllText(Path.Combine(tools, "rendition", "dat_source_v1.py"), "# keyed\n");
        File.WriteAllText(Path.Combine(tools, "rendition", "cookless_content_pack_v1.py"), $$"""
            import hashlib, json, sys, time
            from pathlib import Path
            argv = sys.argv[1:]
            index = Path({{JsonSerializer.Serialize(local)}}) / "sources.json"
            state = json.loads(index.read_text()) if index.exists() else {"default": None, "slots": []}
            if "--remove-superseded-slots" in argv:
                used = {slot["key"] for slot in state["slots"]}
                for slot in index.parent.iterdir():
                    if slot.is_dir() and slot.name not in used:
                        slot.rmdir()
                sys.exit(0)
            dat = Path(argv[argv.index("--dat") + 1])
            overlay = Path(argv[argv.index("--server-overlay") + 1]) if "--server-overlay" in argv else None
            with open({{JsonSerializer.Serialize(record)}}, "a") as stream:
                stream.write((overlay.parent.parent.name if overlay else "base") + "\n")
            if Path({{JsonSerializer.Serialize(slowMarker)}}).exists():
                time.sleep(60)
            if Path({{JsonSerializer.Serialize(failMarker)}}).exists():
                sys.exit(1)
            stamps = lambda paths: {path.name: {"bytes": path.stat().st_size, "mtime_ns": str(path.stat().st_mtime_ns)}
                                    for path in paths}
            patches = sorted(overlay.glob("*.ovl")) if overlay else []
            digest = hashlib.sha256(b"".join(path.read_bytes() for path in patches)).hexdigest() if overlay else "a" * 64
            slot = {"dat": str(dat), "overlay": str(overlay) if overlay else None, "key": "2072-982-994-" + digest,
                    "dat_files": stamps(sorted(dat.glob("*.dat"))), "overlay_files": stamps(patches)}
            (index.parent / slot["key"]).mkdir(exist_ok=True)
            state["slots"] = [row for row in state["slots"] if row["overlay"] != slot["overlay"]] + [slot]
            index.write_text(json.dumps(state))
            """);
        using (Process prepareBase = Process.Start(new ProcessStartInfo("py",
            [Path.Combine(tools, "rendition", "cookless_content_pack_v1.py"), "--dat", dat]) { CreateNoWindow = true })!)
        {
            await prepareBase.WaitForExitAsync();
            Equal(0, prepareBase.ExitCode, "the base slot is prepared");
        }
        Equal(baseKey, DatFolderSlots.PreparedBaseKey(tools, dat), "the folder itself is current");

        string PatchFile(string endpoint) => Path.Combine(DatFolderSlots.ScopedOverlay(
            Path.Combine(PlayerLayout.CacheDirectory(root), "dat-overlay", endpoint), baseKey), "client_portal.ovl");
        void Patch(string endpoint, string content, int minutesAgo)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(PatchFile(endpoint))!);
            File.WriteAllText(PatchFile(endpoint), content);
            File.SetLastWriteTimeUtc(PatchFile(endpoint), DateTime.UtcNow.AddMinutes(-minutesAgo));
        }
        Patch("older.example_9000", "older patches", 30);
        Patch("newer.example_9000", "newer patches", 10);
        Patch("last.example_9000", "last used patches", 90);
        Directory.CreateDirectory(Path.GetDirectoryName(PatchFile("unpatched.example_9000"))!);
        File.WriteAllBytes(PatchFile("unpatched.example_9000"), "MKDO\x01\0\0\0"u8.ToArray());
        Directory.CreateDirectory(Path.Combine(root, "Login"));
        File.WriteAllText(Path.Combine(root, "Login", "lobby.json"), """
            {"servers":[{"id":"aa","name":"Older","host":"older.example","port":9000},
                        {"id":"bb","name":"Last Used","host":"last.example","port":9000}],"last_server_id":"BB"}
            """);

        string[] Prepared() => File.Exists(record) ? File.ReadAllLines(record) : [];
        Task RunAsync() => OnUiThreadAsync(async () =>
        {
            MainWindow window = new(new StartOptions
                { Root = root, Auto = true, BackgroundUpdate = true, BackgroundSettleMs = 0 });
            try
            {
                await window.RunBackgroundUpdateAsync(root);
            }
            finally
            {
                // The run lowers its own process's priority, which here is every later test's.
                BackgroundEnvironment.EnterLowPriorityPrepareMode();
                using Process self = Process.GetCurrentProcess();
                self.PriorityClass = ProcessPriorityClass.Normal;
            }
            return 0;
        });
        File.Delete(record);
        Equal("Last Used, newer.example:9000, Older", string.Join(", ", DatFolderSlots.UnpreparedServerPatches(
            root, tools, [new("retail", "Retail", dat)]).Select(patches => patches.Server)), "the names the notice shows");

        // Nothing is prepared while a game holds the install; then the last used server comes first.
        string gameLock = Path.Combine(game, "install.lock");
        Task run;
        using (FileStream running = new(gameLock, FileMode.Create, FileAccess.ReadWrite, FileShare.ReadWrite))
        {
            run = RunAsync();
            await Task.Delay(4000);
            Equal(0, Prepared().Length, "nothing is prepared while the game runs");
        }
        await run;
        True(Prepared().SequenceEqual(["last.example_9000", "newer.example_9000", "older.example_9000"]),
            $"each changed server once, the last used first ({string.Join(", ", Prepared())})");
        Equal(0, DatFolderSlots.UnpreparedServerPatches(root, tools, [new("retail", "Retail", dat)]).Count,
            "every joined server is prepared");
        await RunAsync();
        Equal(3, Prepared().Length, "unchanged servers are not prepared again");

        // A failed prepare keeps the earlier slot, and a later run replaces and removes it.
        string overlay = Path.GetDirectoryName(PatchFile("last.example_9000"))!;
        string earlier = DatFolderSlots.PreparedSlotKey(tools, dat, overlay)!;
        Patch("last.example_9000", "last used patches, and more", 0);
        ServerPatches waiting = DatFolderSlots.UnpreparedServerPatches(root, tools, [new("retail", "Retail", dat)]).Single();
        Equal("Last Used", waiting.Server, "the player's own name for the server");
        File.WriteAllText(failMarker, "");
        await RunAsync();
        Equal(4, Prepared().Length, "the changed server was tried");
        Contains(earlier, File.ReadAllText(Path.Combine(local, "sources.json")), "a failed prepare keeps the earlier slot");
        True(Directory.Exists(Path.Combine(local, earlier)), "with its content");
        File.Delete(failMarker);

        // Starting the game ends a prepare at once, also with the earlier slot in place.
        File.WriteAllText(slowMarker, "");
        run = RunAsync();
        Stopwatch waited = Stopwatch.StartNew();
        while (Prepared().Length < 5 && waited.Elapsed < TimeSpan.FromSeconds(60))
        {
            await Task.Delay(100);
        }
        Equal(5, Prepared().Length, "the prepare started");
        waited.Restart();
        BackgroundEnvironment.SignalPrepareStop(root);
        await run;
        True(waited.Elapsed < TimeSpan.FromSeconds(15), $"the prepare ended at once ({waited.Elapsed.TotalSeconds:F1} s)");
        Contains(earlier, File.ReadAllText(Path.Combine(local, "sources.json")), "an ended prepare keeps the earlier slot");
        File.Delete(slowMarker);

        await RunAsync();
        Equal(6, Prepared().Length, "the next run finishes it");
        True(DatFolderSlots.PreparedSlotKey(tools, dat, overlay) is not null, "the server is prepared again");
        False(Directory.Exists(Path.Combine(local, earlier)), "the replaced slot is gone");
        False(DatFolderSlots.HasSupersededSlots(root, tools), "nothing unused is left");

        // Patches that keep failing are tried twice, and again once they change.
        Patch("last.example_9000", "patches that cannot be prepared", 0);
        File.WriteAllText(failMarker, "");
        await RunAsync();
        await RunAsync();
        Equal(8, Prepared().Length, "failing patches are tried twice");
        await RunAsync();
        Equal(8, Prepared().Length, "and then left alone");
        True(DatFolderSlots.HasGivenUp(DatFolderSlots.UnpreparedServerPatches(
            root, tools, [new("retail", "Retail", dat)]).Single(), PlayerLayout.CurrentVersion(root)!), "for this version");
        File.Delete(failMarker);
        Patch("last.example_9000", "patches that can be prepared", 0);
        await RunAsync();
        Equal(9, Prepared().Length, "changed patches are tried again");
        True(DatFolderSlots.PreparedSlotKey(tools, dat, overlay) is not null, "and prepared");
    }
}
