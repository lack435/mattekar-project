using System.Diagnostics;
using System.IO;
using System.Text.Json;
using ACSetupWizard;

internal static partial class Program
{
    /// <summary>An install on the test channel with three game data folders and a processor that registers a
    /// folder's slot, as the real one does. Marker files named after a folder make it slow or fail.</summary>
    private sealed class FoldersInstall(string directory, string channel = "test")
    {
        internal const string Older = "2026.12.28.1";
        internal const string Newer = "2026.12.29.1";
        internal string Root { get; } = Path.Combine(directory, "install");
        internal string[] Dats { get; } = new[] { "retail", "second", "third" }.Select(name => GameFolder(directory, name)).ToArray();
        private string Record => Path.Combine(directory, "prepared.txt");

        internal string Tools(string version) => Path.Combine(PlayerLayout.VersionDirectory(Root, version), "tools");
        internal string Game(string version) => Path.Combine(PlayerLayout.VersionDirectory(Root, version), "game");
        internal string Local(string version) => Path.Combine(Game(version), "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        internal string[] Prepared() => File.Exists(Record) ? File.ReadAllLines(Record) : [];
        internal void Mark(string name) => File.WriteAllText(Path.Combine(directory, name), "");
        internal void Unmark(string name) => File.Delete(Path.Combine(directory, name));
        internal string Waiting() => string.Join(", ", WaitingFolders.List(Root).Select(folder => Path.GetFileName(folder.Path)));
        internal void Want(int dat) => File.WriteAllText(Path.Combine(Root, WaitingFolders.WantedFileName), Dats[dat]);

        internal void WriteSettings(bool? background = null) => PlayerLayout.WriteUpdateSettings(Directory.CreateDirectory(Root).FullName,
            new("http://127.0.0.1:9/player/", channel, Checks: true, SkippedVersion: null, TrustKey: null,
                DatDirectory: Dats[0], Mods: true,
                DatFolders: [new("retail", "Retail", Dats[0]), new("bb", "Second", Dats[1]), new("cc", "Third", Dats[2])],
                BackgroundUpdatesSetting: background));

        internal async Task AddVersionAsync(string version, params int[] ready)
        {
            await AddUnfinishedVersionAsync(version, ready);
            WaitingFolders.Installed(Root, channel, version);
        }

        internal async Task AddUnfinishedVersionAsync(string version, params int[] ready)
        {
            string tools = Tools(version);
            Directory.CreateDirectory(Path.Combine(tools, "rendition"));
            Directory.CreateDirectory(Local(version));
            string datpipe = Directory.CreateDirectory(Path.Combine(PlayerLayout.VersionDirectory(Root, version), "datpipe")).FullName;
            File.WriteAllText(Path.Combine(datpipe, "datpipe.exe"), "");
            File.WriteAllText(Path.Combine(tools, "rendition", "dat_source_v1.py"), "# keyed\n");
            File.WriteAllText(PackRunner.ProcessorScript(tools), $$"""
                import json, os, sys, time
                from pathlib import Path
                argv = sys.argv[1:]
                marks = Path({{JsonSerializer.Serialize(directory)}})
                index = Path({{JsonSerializer.Serialize(Local(version))}}) / "sources.json"
                state = json.loads(index.read_text()) if index.exists() else {"default": None, "slots": []}
                dat = Path(argv[argv.index("--dat") + 1])
                previous = argv[argv.index("--previous-local") + 1] if "--previous-local" in argv else ""
                version = Path(previous).parents[5].name if previous else "none"
                with open({{JsonSerializer.Serialize(Record)}}, "a") as stream:
                    stream.write(f"{dat.name} from {version}" + (" with patches" if "--server-overlay" in argv else "") + "\n")
                print("[ACPACK] phase=1/4 step=validate status=start elapsed=0", flush=True)
                if (marks / f"slow-{dat.name}").exists():
                    (marks / "exporter.pid").write_text(str(os.getpid()))
                    for beat in range(600):
                        (marks / "exporter.beat").write_text(str(beat))
                        time.sleep(0.1)
                if (marks / f"memory-{dat.name}").exists():
                    print("[ACPACK] out_of_memory", flush=True)
                    print("[ACPACK] dat_error Your PC ran out of free memory.", flush=True)
                    sys.exit(1)
                if (marks / f"fail-{dat.name}").exists():
                    print("[ACPACK] dat_error These files cannot be read.", flush=True)
                    sys.exit(1)
                key = "2072-982-994-" + format(sum(dat.name.encode()), "064x")
                overlay = Path(argv[argv.index("--server-overlay") + 1]) if "--server-overlay" in argv else None
                patches = {path.name: {"bytes": path.stat().st_size, "mtime_ns": str(path.stat().st_mtime_ns)}
                           for path in overlay.glob("*.ovl")} if overlay else {}
                key = key[:-1] + "f" if overlay else key
                slot = {"dat": str(dat), "overlay": overlay and str(overlay), "key": key, "overlay_files": patches,
                        "dat_files": {path.name: {"bytes": path.stat().st_size, "mtime_ns": str(path.stat().st_mtime_ns)}
                                      for path in dat.glob("*.dat")} }
                (index.parent / key).mkdir(exist_ok=True)
                state["slots"] = [row for row in state["slots"] if (row["dat"], row["overlay"]) != (slot["dat"], slot["overlay"])] + [slot]
                index.write_text(json.dumps(state))
                """);
            foreach (int dat in ready)
            {
                using Process prepare = Process.Start(new ProcessStartInfo("py",
                    [PackRunner.ProcessorScript(tools), "--dat", Dats[dat]]) { CreateNoWindow = true, RedirectStandardOutput = true })!;
                await prepare.WaitForExitAsync();
                Equal(0, prepare.ExitCode, "the folder is prepared for the test");
            }
            File.Delete(Record);
        }

        /// <summary>A Python in the version's own folder, as a release has: the "py" of a Store install runs its
        /// programs outside the worker's job. Returns the PYTHONHOME it needs.</summary>
        internal string BundlePython(string version)
        {
            using Process ask = Process.Start(new ProcessStartInfo("py", ["-c", "import sys; print(sys.base_prefix)"])
                { CreateNoWindow = true, RedirectStandardOutput = true })!;
            string home = ask.StandardOutput.ReadToEnd().Trim();
            string bundled = Directory.CreateDirectory(Path.Combine(PlayerLayout.VersionDirectory(Root, version), "python")).FullName;
            foreach (string file in Directory.GetFiles(home, "*.dll").Append(Path.Combine(home, "python.exe")))
            {
                File.Copy(file, Path.Combine(bundled, Path.GetFileName(file)));
            }
            return home;
        }

        internal Task RunAsync(long? free = null, long? freeAfterwards = null) => OnUiThreadAsync(async () =>
        {
            int looks = 0;
            MainWindow window = new(new StartOptions { Root = Root, BackgroundUpdate = true, PrepareFolders = true })
                { FreeSpace = drive => (looks++ > 0 ? freeAfterwards : null) ?? free ?? drive.AvailableFreeSpace };
            await window.RunPrepareFoldersAsync(Root);
            return 0;
        });

        internal async Task UntilAsync(Func<bool> condition, string what)
        {
            Stopwatch waited = Stopwatch.StartNew();
            while (!condition())
            {
                True(waited.Elapsed < TimeSpan.FromSeconds(30), what);
                await Task.Delay(50);
            }
        }
    }

    private static async Task WaitingFoldersArePreparedAsync()
    {
        using TestDirectory temp = new();
        FoldersInstall install = new(temp.Path);
        install.WriteSettings();
        await install.AddVersionAsync(FoldersInstall.Newer, 0);
        PlayerLayout.WriteCurrent(install.Root, "test", FoldersInstall.Newer);
        Directory.CreateDirectory(Path.Combine(install.Root, "Login"));
        File.WriteAllText(Path.Combine(install.Root, "Login", "lobby.json"), """
            {"servers":[{"id":"aa","name":"Three","host":"three.example","port":9000,"dat_folder":"cc"}],"last_server_id":"aa"}
            """);
        Equal("third, second", install.Waiting(), "the last used server's folder comes first");

        // Two starts at once: one worker does the work.
        install.Mark("slow-third");
        Task first = install.RunAsync();
        await install.UntilAsync(() => install.Prepared().Length == 1, "the worker started");
        await install.RunAsync();
        Equal(1, install.Prepared().Length, "a second start leaves the work to the first");
        WaitingFolder shown = WaitingFolders.List(install.Root)[0];
        Equal(WaitingFolder.Preparing, shown.State, "the file says what is being prepared");

        // The player waits for another folder: it goes first, and the ended one stays on the list.
        install.Want(1);
        await install.UntilAsync(() => install.Prepared().Length >= 3, "the wanted folder went first");
        Equal("second from none", install.Prepared()[1], "the wanted folder is prepared next");
        Equal("third", install.Waiting(), "the other folder still waits");
        True(WaitingFolders.ReadWanted(install.Root) is null, "a finished request is gone");

        // A launch ends the worker at once; nothing is half ready.
        Stopwatch waited = Stopwatch.StartNew();
        BackgroundEnvironment.SignalPrepareStop(install.Root);
        await first;
        True(waited.Elapsed < TimeSpan.FromSeconds(15), $"a launch ends the worker at once ({waited.Elapsed.TotalSeconds:F1} s)");
        Equal("third", install.Waiting(), "the ended folder still waits");
        Equal(WaitingFolder.Waiting, WaitingFolders.List(install.Root)[0].State, "and is not shown as being prepared");
        install.Unmark("slow-third");

        // The PC stopped after the slot was complete, before the world set and maps: the folder is not ready.
        await install.RunAsync();
        Equal("", install.Waiting(), "the next start finishes the list");
        WaitingFolders.Record(install.Root, FoldersInstall.Newer, new(install.Dats[2], WaitingFolder.Preparing, 90));
        Equal("third", install.Waiting(), "a folder that was not finished still waits");
        int before = install.Prepared().Length;
        await install.RunAsync();
        Equal(before + 1, install.Prepared().Length, "it is finished by the next start");
        Equal("", install.Waiting(), "and then ready");

        // The PC stops in the middle: a real worker, ended with everything it started.
        File.WriteAllBytes(Path.Combine(install.Dats[2], "client_portal.dat"), [9, 9]);
        install.Mark("slow-third");
        before = install.Prepared().Length;
        using (Process worker = Process.Start(new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "MattekarSetup.exe"),
            ["--prepare-folders", "--root", install.Root]) { CreateNoWindow = true })!)
        {
            await install.UntilAsync(() => install.Prepared().Length == before + 1, "the real worker started");
            worker.Kill(entireProcessTree: true);
            await worker.WaitForExitAsync();
        }
        install.Unmark("slow-third");
        Equal("third", install.Waiting(), "the folder waits after the PC stopped");
        await install.RunAsync();
        Equal("", install.Waiting(), "the next start is not blocked by what the ended one left");

        // The disk is full: nothing is started, the reason shows, and the next start with room goes on by itself.
        File.WriteAllBytes(Path.Combine(install.Dats[2], "client_portal.dat"), [9, 9, 9]);
        before = install.Prepared().Length;
        for (int start = 0; start < 3; start++)
        {
            await install.RunAsync(free: 1 << 20);
        }
        Equal(before, install.Prepared().Length, "nothing is prepared without room");
        WaitingFolder full = WaitingFolders.List(install.Root).Single();
        Equal(WaitingFolder.Failed, full.State, "a full disk shows");
        True(full.Reason!.Contains("free", StringComparison.OrdinalIgnoreCase), $"with its reason ({full.Reason})");
        Equal(0, full.Failures, "it is not the folder's failure");
        await install.RunAsync();
        Equal("", install.Waiting(), "with room again the folder is prepared without being asked for");

        // So does a PC short of memory, however often it was.
        File.WriteAllBytes(Path.Combine(install.Dats[2], "client_portal.dat"), [9, 9, 9, 9]);
        install.Mark("memory-third");
        for (int start = 0; start < 3; start++)
        {
            await install.RunAsync();
        }
        WaitingFolder starved = WaitingFolders.List(install.Root).Single();
        Equal("Your PC ran out of free memory.", starved.Reason, "a memory shortage shows its reason");
        Equal(0, starved.Failures, "nor is that the folder's failure");
        install.Unmark("memory-third");
        await install.RunAsync();
        Equal("", install.Waiting(), "with memory again the folder is prepared without being asked for");

        // A map that cannot be made does not keep the player out, unless it failed for want of room.
        string maps = Path.Combine(Directory.CreateDirectory(Path.Combine(install.Tools(FoldersInstall.Newer), "map")).FullName,
            "local_world_maps.py");
        File.WriteAllText(maps, "import sys\nsys.exit(1)\n");
        WaitingFolders.Record(install.Root, FoldersInstall.Newer, new(install.Dats[2], WaitingFolder.Waiting, 0));
        await install.RunAsync(freeAfterwards: 1 << 20);
        Equal(WaitingFolder.Failed, WaitingFolders.List(install.Root).Single().State, "a drive that filled up on the way shows");
        await install.RunAsync();
        Equal("", install.Waiting(), "a folder without its map is ready");
        File.Delete(maps);

        // Changed DAT files that cannot be prepared: tried twice, then only when the player asks.
        File.WriteAllBytes(Path.Combine(install.Dats[1], "client_portal.dat"), [1, 2, 3]);
        install.Mark("fail-second");
        before = install.Prepared().Length;
        await install.RunAsync();
        await install.RunAsync();
        Equal(before + 2, install.Prepared().Length, "a failing folder is tried twice");
        WaitingFolder failed = WaitingFolders.List(install.Root).Single();
        Equal(WaitingFolder.Failed, failed.State, "the failure shows");
        Equal("These files cannot be read.", failed.Reason, "with its reason");
        Equal(false, string.IsNullOrEmpty(failed.FailedAt) || failed.FailedAt == full.FailedAt, "as a failure of its own");
        install.Unmark("fail-second");
        await install.RunAsync();
        Equal(before + 2, install.Prepared().Length, "it is not tried again by itself");
        install.Want(1);
        await install.RunAsync(free: 1 << 20);
        await install.RunAsync();
        Equal("", install.Waiting(), "Try Again on a full disk is not forgotten once there is room");

        // A lost or damaged list says nothing about any folder, so every one is looked at again.
        string status = Path.Combine(PlayerLayout.VersionDirectory(install.Root, FoldersInstall.Newer),
            WaitingFolders.StatusFileName);
        foreach (string? damaged in new[] { "{\"schema\": 1, \"fol", "{\"schema\": 1, \"folders\": [{\"state\": \"waiting\"}]}",
            "{\"schema\": 1, \"folders\": [null]}", "{\"schema\": 1, \"folders\": [{\"path\": \"C:/elsewhere\", \"state\": \"waiting\"}]}",
            "{\"schema\": 1, \"folders\": [{\"path\": \"elsewhere\", \"state\": \"waiting\"}]}", null })
        {
            File.Delete(status);
            if (damaged is not null)
            {
                File.WriteAllText(status, damaged);
            }
            before = install.Prepared().Length;
            await install.RunAsync();
            Equal(before + 3, install.Prepared().Length, $"the list is written anew with every folder on it: {damaged ?? "lost"}");
            Equal("", install.Waiting(), "and worked off");
        }
    }

    /// <summary>What a running game holds open to say something to the worker.</summary>
    private static EventWaitHandle GameSays(string name) => new(false, EventResetMode.ManualReset, name);

    private static async Task FoldersArePreparedQuietlyBesideAGameAsync()
    {
        if (BackgroundEnvironment.IsOnBattery() || BackgroundEnvironment.IsBatterySaverOn() || BackgroundEnvironment.IsNetworkMetered())
        {
            Console.WriteLine("  (not run: on battery or a metered network nothing is prepared beside a game)");
            return;
        }
        using TestDirectory temp = new();
        FoldersInstall install = new(temp.Path);
        install.WriteSettings();
        await install.AddVersionAsync(FoldersInstall.Newer, 0, 1);
        PlayerLayout.WriteCurrent(install.Root, "test", FoldersInstall.Newer);
        install.Mark("slow-third");
        string beat = Path.Combine(temp.Path, "exporter.beat"), number = Path.Combine(temp.Path, "exporter.pid");
        string pythonHome = install.BundlePython(FoldersInstall.Newer);
        // Whatever fails here, no worker stays behind in the test's folder.
        using CancellationTokenSource over = new();
        Process Start()
        {
            Process worker = Process.Start(new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "MattekarSetup.exe"),
                ["--prepare-folders", "--root", install.Root])
                { CreateNoWindow = true, Environment = { ["PYTHONHOME"] = pythonHome } })!;
            over.Token.Register(() =>
            {
                using Process left = worker;
                if (!left.HasExited)
                {
                    left.Kill();
                    left.WaitForExit();
                }
            });
            return worker;
        }
        try
        {
            await RunBesideAGameAsync();
        }
        finally
        {
            over.Cancel();
            await Task.Delay(1000);   // what an ended worker had started ends with it, a moment later
        }

        async Task RunBesideAGameAsync()
        {
            async Task<bool> WorksAsync()
            {
                DateTime before = File.GetLastWriteTimeUtc(beat);
                await Task.Delay(1500);
                return File.GetLastWriteTimeUtc(beat) != before;
            }
            async Task<Process> ExporterAsync(int starts)
            {
                await install.UntilAsync(() => install.Prepared().Length == starts && File.Exists(beat), $"exporter {starts} started");
                await Task.Delay(500);
                return Process.GetProcessById(int.Parse(File.ReadAllText(number)));
            }
            string HoldName = QuietWork.HoldName(install.Root);

            // A login: nothing starts until the game can spare something.
            EventWaitHandle hold = GameSays(HoldName);
            EventWaitHandle playing = GameSays(QuietWork.PlayingName(install.Root));
            {
                Process worker = Start();
                await Task.Delay(3000);
                Equal(0, install.Prepared().Length, "nothing is prepared while the game wants the PC");
                False(worker.HasExited, "the worker waits for its turn");
                hold.Dispose();
                using Process exporter = await ExporterAsync(1);
                Equal(ProcessPriorityClass.Idle, exporter.PriorityClass, "beside a game the exporter runs at the lowest priority");
                True(await WorksAsync(), "and works");
                hold = GameSays(HoldName);
                await Task.Delay(1000);
                False(await WorksAsync(), "it stands still while the game wants the PC");
                hold.Dispose();
                await Task.Delay(1000);
                True(await WorksAsync(), "and goes on where it was");
                Equal(1, install.Prepared().Length, "in the same run");

                // A launch while it stands still.
                hold = GameSays(HoldName);
                await Task.Delay(1000);
                Stopwatch waited = Stopwatch.StartNew();
                BackgroundEnvironment.SignalPrepareStop(install.Root);
                await worker.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(20));
                True(waited.Elapsed < TimeSpan.FromSeconds(10), $"a held worker ends at once too ({waited.Elapsed.TotalSeconds:F1} s)");
                True(exporter.WaitForExit(5000), "with its exporter");
                Equal(WaitingFolder.Waiting, WaitingFolders.List(install.Root).Single().State, "the folder waits");
                hold.Dispose();
            }

            // The worker crashes while its exporter stands still: nothing is left behind.
            {
                Process worker = Start();
                using Process exporter = await ExporterAsync(2);
                hold = GameSays(HoldName);
                await Task.Delay(1000);
                worker.Kill();
                True(exporter.WaitForExit(5000), "a crashed worker leaves no exporter");
                hold.Dispose();
            }

            // The game closes or crashes halfway: the rest is done at full speed.
            {
                Process worker = Start();
                using Process quiet = await ExporterAsync(3);
                playing.Dispose();
                True(quiet.WaitForExit(10_000), "the slow run ends");
                using Process exporter = await ExporterAsync(4);
                Equal(ProcessPriorityClass.Normal, exporter.PriorityClass, "with no game the exporter runs as ever");
                playing = GameSays(QuietWork.PlayingName(install.Root));
                True(exporter.WaitForExit(10_000), "a game that starts to play ends the fast run");
                using Process again = await ExporterAsync(5);
                Equal(ProcessPriorityClass.Idle, again.PriorityClass, "and gets the quiet one");
                // Another game's login waits for the folder: that one goes first, whoever plays.
                using EventWaitHandle login = GameSays(QuietWork.LoginWaitsName(install.Root));
                install.Unmark("slow-third");
                await install.UntilAsync(() => install.Prepared().Length == 6, "a waiting login gets full speed");
                await worker.WaitForExitAsync().WaitAsync(TimeSpan.FromSeconds(30));
                Equal("", install.Waiting(), "and its folder");
            }
            playing.Dispose();
        }
    }

    private static async Task WaitingFolderKeepsItsLastReadyVersionAsync()
    {
        using TestDirectory temp = new();
        FoldersInstall install = new(temp.Path);
        install.WriteSettings();
        await install.AddVersionAsync(FoldersInstall.Older, 0, 1, 2);
        await install.AddVersionAsync(FoldersInstall.Newer, 0, 1);
        PlayerLayout.WriteCurrent(install.Root, "test", FoldersInstall.Newer, FoldersInstall.Older);
        WorldSetHost host = new();
        WorldComponentEntry set = host.Set('a', RetailWorld, BlockFile(true, 1, LandBlocks(1)), BlockFile(false, 1, LandBlocks(100)));
        using (HttpClient http = new(new FixtureHandler(host.Hosted, "/player/")))
        {
            await new ChannelInstaller(http).StageWorldSetAsync(WorldSetHost.Base, set, install.Game(FoldersInstall.Older), null,
                CancellationToken.None);
        }
        bool HasOlder() => Directory.Exists(PlayerLayout.VersionDirectory(install.Root, FoldersInstall.Older));

        PlayerLayout.RetireOlderVersions(install.Root);
        True(HasOlder(), "the older version stays while a folder is ready only there");
        install.Mark("fail-third");
        await install.RunAsync();
        await install.RunAsync();
        await install.RunAsync();
        True(HasOlder(), "a failed folder does not lose its last ready version");

        // A newer update arrives while the folder still waits: it still comes from the version that has it, not
        // from one that stopped before the folder's maps, nor from an update that was never finished.
        install.Unmark("fail-third");
        await install.AddVersionAsync(FoldersInstall.Newer, 0, 1, 2);
        WaitingFolders.Record(install.Root, FoldersInstall.Newer, new(install.Dats[2], WaitingFolder.Preparing, 90));
        await install.AddUnfinishedVersionAsync("2026.12.29.2", 0, 1, 2);
        install.Mark("fail-third");
        const string newest = "2026.12.30.1";
        await install.AddVersionAsync(newest, 0, 1);
        PlayerLayout.WriteCurrent(install.Root, "test", newest, FoldersInstall.Newer);
        PlayerLayout.RetireOlderVersions(install.Root);
        True(HasOlder(), "the version with the folder stays over a second update");
        False(Directory.Exists(PlayerLayout.VersionDirectory(install.Root, FoldersInstall.Newer)), "the one between goes");
        Equal(WaitingFolder.Waiting, WaitingFolders.List(install.Root).Single().State, "a new version tries again");

        // A request that arrives while the last one is being put away is kept.
        install.Want(1);
        WaitingFolders.ForgetWanted(install.Root, install.Dats[2]);
        Equal(install.Dats[1], WaitingFolders.ReadWanted(install.Root)!, "another folder's request stays");
        WaitingFolders.ForgetWanted(install.Root, install.Dats[1]);
        True(WaitingFolders.ReadWanted(install.Root) is null, "a finished one goes");
        string wanted = Path.Combine(install.Root, WaitingFolders.WantedFileName);
        File.WriteAllText(wanted + WaitingFolders.DoneSuffix, install.Dats[1]);
        WaitingFolders.RestoreWanted(install.Root);
        Equal(install.Dats[1], WaitingFolders.ReadWanted(install.Root)!, "one being put away when the PC stopped comes back");
        File.WriteAllText(wanted + WaitingFolders.DoneSuffix, install.Dats[0]);
        WaitingFolders.RestoreWanted(install.Root);
        Equal(install.Dats[1], WaitingFolders.ReadWanted(install.Root)!, "but never over a newer one");
        File.Delete(wanted);

        // Rolled back, the older version has every folder ready.
        PlayerLayout.WriteCurrent(install.Root, "test", FoldersInstall.Older);
        Equal("", install.Waiting(), "nothing waits after a rollback");
        PlayerLayout.WriteCurrent(install.Root, "test", newest, FoldersInstall.Older);

        install.Unmark("fail-third");
        await install.RunAsync();
        Equal("third from " + FoldersInstall.Older, install.Prepared()[^1], "the folder takes over what the older version had");
        True(File.Exists(WorldSetFile(install.Game(newest), 'a', CoverageFile)),
            "and its world set, without the network\n" + File.ReadAllText(Path.Combine(install.Root, "prepare-folders.log")));
        False(HasOlder(), "then the older version goes");

        // Without background updates a folder waits until a login needs it; what it needs stays meanwhile.
        using (TestDirectory quiet = new())
        {
            FoldersInstall asked = new(quiet.Path);
            asked.WriteSettings(false);
            await asked.AddVersionAsync(FoldersInstall.Older, 0, 1);
            await asked.AddVersionAsync(FoldersInstall.Newer, 0);
            PlayerLayout.WriteCurrent(asked.Root, "test", FoldersInstall.Newer, FoldersInstall.Older);
            await asked.RunAsync();
            Equal(0, asked.Prepared().Length, "nothing is prepared unasked");
            PlayerLayout.RetireOlderVersions(asked.Root);
            True(Directory.Exists(PlayerLayout.VersionDirectory(asked.Root, FoldersInstall.Older)), "the ready version stays");
            asked.Want(1);
            await asked.RunAsync();
            Equal(1, asked.Prepared().Length, "the folder a login waits for is prepared");
            Equal("third", asked.Waiting(), "and only that one");
        }

        // The other channels keep today's behaviour.
        foreach ((string channel, bool? background) in new (string, bool?)[] { ("beta", null), ("beta", true) })
        {
            using TestDirectory other = new();
            FoldersInstall off = new(other.Path, channel);
            off.WriteSettings(background);
            await off.AddVersionAsync(FoldersInstall.Older, 0, 1);
            await off.AddVersionAsync(FoldersInstall.Newer, 0);
            PlayerLayout.WriteCurrent(off.Root, channel, FoldersInstall.Newer, FoldersInstall.Older);
            await off.RunAsync();
            Equal(0, off.Prepared().Length, $"no worker on {channel}");
            PlayerLayout.RetireOlderVersions(off.Root);
            False(Directory.Exists(PlayerLayout.VersionDirectory(off.Root, FoldersInstall.Older)), $"{channel} keeps only the current version");
        }
    }

    private static async Task InstallLetsThePlayerInAfterTheFirstFolderAsync()
    {
        using TestDirectory temp = new();
        FoldersInstall install = new(temp.Path);
        install.WriteSettings();
        string? First(string channel = "test", bool isRepair = false, string? dat = null)
        {
            string chosen = dat ?? install.Dats[0];
            PlayerDatFolder? first = WaitingFolders.FolderToPlayFirst(install.Root, channel, chosen, isRepair,
                PlayerLayout.ReadUpdateSettings(install.Root), path => Directory.Exists(path) ? null : "gone");
            return first is null ? null : Path.GetFileName(first.Path);
        }
        Equal("retail", First() ?? "all", "with no server played yet, the default folder comes first");
        Equal("other", First(dat: Path.Combine(temp.Path, "other")) ?? "all", "also where the player just chose another one");
        Directory.CreateDirectory(Path.Combine(install.Root, "Login"));
        File.WriteAllText(Path.Combine(install.Root, "Login", "lobby.json"), """
            {"servers":[{"id":"aa","name":"Three","host":"three.example","port":9000,"dat_folder":"cc"}],"last_server_id":"aa"}
            """);
        Equal("third", First() ?? "all", "else the last used server's");
        Equal("all", First("beta") ?? "all", "beta prepares every folder first");
        Equal("all", First(isRepair: true) ?? "all", "and so does a repair");
        install.WriteSettings(false);
        Equal("all", First() ?? "all", "and an install whose player wants nothing to go on by itself");
        install.WriteSettings();
        Directory.Move(install.Dats[2], install.Dats[2] + "-away");
        Equal("retail", First() ?? "all", "a folder that is gone keeps nobody out");
        Directory.Move(install.Dats[2] + "-away", install.Dats[2]);

        // The second folder looks prepared, but was left halfway by an install that never finished.
        await install.AddVersionAsync(FoldersInstall.Older, 0, 1, 2);
        await install.AddUnfinishedVersionAsync(FoldersInstall.Newer, 1, 2);
        WaitingFolders.Installed(install.Root, "test", FoldersInstall.Newer, install.Dats[0], install.Dats[1]);
        PlayerLayout.WriteCurrent(install.Root, "test", FoldersInstall.Newer, FoldersInstall.Older);
        Equal("retail, second", install.Waiting(), "every folder the install left out waits, whatever is there of it");
        PlayerLayout.RetireVersions(install.Root, [FoldersInstall.Newer, .. WaitingFolders.VersionsInUse(install.Root)]);
        True(Directory.Exists(PlayerLayout.VersionDirectory(install.Root, FoldersInstall.Older)), "the version they are ready in stays");

        // A server that patches the second folder gets its own content with it, as in an install.
        string key = DatFolderSlots.PreparedBaseKey(install.Tools(FoldersInstall.Newer), install.Dats[1])!;
        string patches = DatFolderSlots.ScopedOverlay(Path.Combine(PlayerLayout.CacheDirectory(install.Root), "dat-overlay", "two.example_9000"), key);
        Directory.CreateDirectory(patches);
        File.WriteAllText(Path.Combine(patches, "client_portal.ovl"), "changed records");
        File.WriteAllText(Path.Combine(install.Root, "Login", "lobby.json"), """
            {"servers":[{"id":"bb","name":"Two","host":"two.example","port":9000,"dat_folder":"bb"}],"last_server_id":"bb"}
            """);
        await install.RunAsync();
        Equal($"second from {FoldersInstall.Older}|second from {FoldersInstall.Older} with patches|retail from {FoldersInstall.Older}",
            string.Join("|", install.Prepared()), "the last used folder with its server's patches, then the default one");
        True(DatFolderSlots.PreparedSlotKey(install.Tools(FoldersInstall.Newer), install.Dats[1], patches) is not null, "the patched content is there");
        Equal("", install.Waiting(), "nothing waits any more");

        // Without the list the folders would count as ready, so an install that cannot write it stops.
        string status = Path.Combine(PlayerLayout.VersionDirectory(install.Root, FoldersInstall.Newer), WaitingFolders.StatusFileName);
        File.Delete(status);
        Directory.CreateDirectory(status);
        True(Throws(() => WaitingFolders.Installed(install.Root, "test", FoldersInstall.Newer, install.Dats[1])), "the install stops");
        WaitingFolders.Installed(install.Root, "test", FoldersInstall.Newer);
    }

    private static bool Throws(Action action)
    {
        try
        {
            action();
            return false;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return true;
        }
    }

    private static Task FolderProgressMovesOnAndNeverBack()
    {
        DateTime start = new(2026, 12, 29, 12, 0, 0, DateTimeKind.Utc);
        FolderProgress progress = new(start);
        int last = 0;
        void At(double seconds)
        {
            int percent = progress.At(start.AddSeconds(seconds)).Percent;
            True(percent >= last && percent < 100, $"{last} then {percent} percent at {seconds} s");
            last = percent;
        }
        At(1);
        progress.OnMark(new(3, 4, "export", "start", 0), start.AddSeconds(3));
        At(3);
        int early = last;
        At(30);
        True(last > early + 20, $"a long step moves the bar ({early} to {last})");
        At(600);
        progress.OnMark(new(4, 4, "place", "start", 0), start.AddSeconds(601));
        progress.OnMark(new(2, 4, "base", "ok", 0), start.AddSeconds(602));
        At(602);
        Equal("Installing content", progress.At(start.AddSeconds(602)).Step, "a late line does not go back a step");
        progress.OnMark(new(4, 4, "place", "ok", 8), start.AddSeconds(610));
        At(700);
        return Task.CompletedTask;
    }
}
