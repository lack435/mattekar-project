using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Windows;

namespace ACSetupWizard;

// Prepares the game data folders that are not ready yet, one whole folder at a time, without a window
// (#10296). One worker runs per install. It holds Setup's lock for each folder, ends at once when a launch or
// another Setup asks for it, and goes on where it was the next time it is started.
public partial class MainWindow
{
    private static readonly TimeSpan PacePollTime = TimeSpan.FromMilliseconds(200);
    private const int WantedPollTurns = 3;
    private const int ConditionPollTurns = 25;

    /// <summary>Held still this long, the worker ends and gives its memory back; the game starts it again later.</summary>
    private static readonly TimeSpan LongestHold = TimeSpan.FromMinutes(5);

    // The exporter takes up to 2.5 GB beside a game. It starts with room to spare and ends before the PC runs short.
    private const ulong MemoryToStart = 4UL << 30;
    private const ulong MemoryToGoOn = 3UL << 29;
    private const long DriveSpaceToGoOn = 2L << 30;
    private const int PatienceBesideGame = 20;

    /// <summary>This process's job; null in a Setup with a window and in tests, which prepare nothing beside a game.</summary>
    private QuietWork? _work;
    private bool _isBesideGame;

    /// <summary>The free bytes of the install's drive; a test makes it full.</summary>
    internal Func<DriveInfo, long> FreeSpace { get; init; } = drive => drive.AvailableFreeSpace;

    /// <summary>A server patch or a map failed since this was last cleared.</summary>
    private bool _isMissingExtras;

    /// <summary>The PC lacks disk space or memory now: not the folder's failure, so it is tried again.</summary>
    private sealed class ShortageException(string message) : Exception(message);

    /// <summary>Entry point for <c>--prepare-folders</c>.</summary>
    public async void RunPrepareFolders()
    {
        try
        {
            _installRoot = PlayerLayout.RootForInstalledCommand(_fixedRoot);
            _work = QuietWork.Join();
            await RunPrepareFoldersAsync(_installRoot);
        }
        catch (Exception exception)
        {
            Log($"[folders] stopped unexpectedly: {exception.Message}");
        }
        ExitWatchdog.Arm(0, ExitWatchdog.Grace,
                         _installRoot is null ? null : Path.Combine(_installRoot, PlayerLayout.FoldersLogFileName));
        Application.Current.Shutdown(0);
    }

    /// <summary>What an install prepares now, as the settings and the DAT folder to prepare from, and the folders it
    /// leaves for afterwards.</summary>
    private (PlayerLayout.UpdateSettings? Settings, string Dat, string[] Waiting) ChooseFoldersToWait(string root,
        string versionDir, string channel, string dat, bool isRepair, PlayerLayout.UpdateSettings? settings)
    {
        if (!SupportsDatSlots(Path.Combine(versionDir, "tools"))
            || WaitingFolders.FolderToPlayFirst(root, channel, dat, isRepair, settings, ValidateDat) is not PlayerDatFolder first)
        {
            return (settings, dat, []);
        }
        string defaultId = PlayerDatFolders.Default(settings!.DatFolders)!.Id;
        string[] waiting = settings.DatFolders!.Select(folder => folder.Id == defaultId ? dat : folder.Path)
            .Where(folder => !DatFolderSlots.SamePath(folder, first.Path)).ToArray();
        Log($"[wizard] preparing {first.Name} now; {waiting.Length} other game data folder(s) follow once the player is let in");
        return (settings with { DatFolders = [first] }, first.Path, waiting);
    }

    /// <summary>Let the installed version's Setup prepare the folders that still wait while the player reads the last
    /// page. An update started by a launch needs none: the game that comes up starts it. What fails here waits for that too.</summary>
    private void StartFolderWorker(int installExitCode)
    {
        try
        {
            if (installExitCode != 0 || _opts.RunningElevated || !WaitingFolders.IsOn(Root) || !WaitingFolders.WorksUnasked(Root)
                || WaitingFolders.List(Root).Count == 0 || PlayerLayout.CurrentVersion(Root) is not string version)
            {
                return;
            }
            string setup = Path.Combine(PlayerLayout.VersionDirectory(Root, version), "setup", "MattekarSetup.exe");
            ProcessStartInfo start = new(setup, ["--prepare-folders", "--root", Root])
            {
                // Through the shell: a worker that inherited this Setup's output would keep whoever reads it waiting.
                UseShellExecute = true,
                WindowStyle = ProcessWindowStyle.Hidden,
                WorkingDirectory = Path.GetDirectoryName(setup),
            };
            Process.Start(start)?.Dispose();
            Log("[wizard] the other game data folders are being prepared in the background");
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
            or System.ComponentModel.Win32Exception)
        {
            Log($"[wizard] the other game data folders wait for the next start: {exception.Message}");
        }
    }

    internal async Task RunPrepareFoldersAsync(string root)
    {
        using FileStream? workerLock = PlayerLayout.TryFoldersLock(root);
        if (workerLock is null || !WaitingFolders.IsOn(root))
        {
            return;   // another worker does this already, or this channel prepares every folder before the player is let in
        }
        WaitingFolders.RestoreWanted(root);
        _runLog = SetupRunLog.Open(root, fileName: PlayerLayout.FoldersLogFileName,
            previousFileName: PlayerLayout.PreviousFoldersLogFileName);
        void Note(string message) => Dispatcher.Invoke(() => Log($"[folders] {message}"));

        using CancellationTokenSource stop = new();
        using EventWaitHandle hardStop = BackgroundEnvironment.CreateResetEvent(BackgroundEnvironment.HardStopEventName(root));
        using EventWaitHandle prepareStop = BackgroundEnvironment.CreateResetEvent(BackgroundEnvironment.PrepareStopEventName(root));
        Task watcher = Task.Run(() =>
        {
            if (WaitHandle.WaitAny([hardStop, prepareStop, stop.Token.WaitHandle]) < 2)
            {
                _work?.End();
                stop.Cancel();
            }
        });
        try
        {
            while (await PrepareNextFolderAsync(root, Note, stop.Token))
            {
            }
        }
        catch (OperationCanceledException)
        {
            Note("stopped by a launch or another Setup; the rest waits for the next time");
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            Note($"stopped: {exception.Message}");   // a full disk, say: what is ready stays, the rest waits
        }
        finally
        {
            stop.Cancel();
            await watcher;
            // Closed before the lock is free: the next worker opens the same file.
            _tick?.Stop();
            _runLog?.Dispose();
            _runLog = null;
        }
    }

    /// <summary>Prepare one waiting folder. False when nothing is left for now.</summary>
    private async Task<bool> PrepareNextFolderAsync(string root, Action<string> note, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        if (await WaitForPaceAsync(root, note, ct) is not FolderPace pace)
        {
            return false;
        }
        using FileStream? setupLock = PlayerLayout.TryLock(root);
        if (setupLock is null)
        {
            note("another Setup works on this install; not preparing folders now");
            return false;
        }
        // Everything is read again under the lock: an update may have been installed since the last folder.
        if (!WaitingFolders.IsOn(root) || PlayerLayout.ReadUpdateSettings(root) is not { DatFolders: { } folders } settings
            || PlayerLayout.CurrentVersion(root) is not string version)
        {
            return false;
        }
        string tools = ToolsForVersion(root, version);
        string? running = PlayerLayout.RootOfVersionSetup(AppContext.BaseDirectory) is null ? null
            : new DirectoryInfo(Path.TrimEndingDirectorySeparator(AppContext.BaseDirectory)).Parent!.Name;
        if ((running is not null && running != version) || !SupportsDatSlots(tools) || !DatFolderSlots.IsPrepared(tools))
        {
            note($"{version} is installed now; its own Setup prepares its folders");
            return false;
        }
        SetPace(isBesideGame: pace == FolderPace.Quiet);
        WaitingFolders.RepairStatus(root, version, folders);
        if (WaitingFolders.Next(root, version) is not WaitingFolder waiting)
        {
            IReadOnlyList<string> retired = PlayerLayout.RetireOlderVersions(root, note);
            note("no folder left to prepare" + (retired.Count > 0 ? $"; retired {string.Join(", ", retired)}" : ""));
            return false;
        }
        bool isWanted = IsWanted(root, waiting.Path);
        bool isUnasked = !isWanted || _isBesideGame;   // a request can outlive its login
        if (isUnasked && !WaitingFolders.WorksUnasked(root))
        {
            note("background updates are off; a folder waits until a login needs it");
            return false;
        }
        if (isUnasked && BackgroundEnvironment.IsNetworkMetered())
        {
            note("the network is metered; a folder waits until a login needs it");
            return false;   // its world set and maps may have to be downloaded
        }
        if (isUnasked && BackgroundEnvironment.IsBatterySaverOn())
        {
            note("battery saver is on; not preparing folders now");
            return false;
        }
        if (_isBesideGame && WhyNotBesideGame(root, MemoryToStart) is string unfit)
        {
            note($"{unfit}; not preparing folders beside the game now");
            return false;
        }

        PlayerDatFolder folder = folders.First(saved => DatFolderSlots.SamePath(saved.Path, waiting.Path));
        note($"preparing {folder.Name} for {version}{(_isBesideGame ? " quietly, beside the game" : isWanted ? " (the player waits for it)" : "")}");
        // Written before anything else: from here the folder is not ready until every part of it is there.
        WaitingFolders.Record(root, version, waiting with { State = WaitingFolder.Preparing, Percent = 0, Step = null, Reason = null });
        using CancellationTokenSource pass = CancellationTokenSource.CreateLinkedTokenSource(ct);
        Task<(string Why, bool MayGoOn)?> watch = Task.Run(() => WatchPassAsync(root, waiting.Path, pass));
        string? problem = null;
        bool isShort = false;
        try
        {
            using IDisposable progress = ReportFolderProgress(root, version, waiting);
            problem = await PrepareWaitingFolderAsync(root, version, tools, folder, settings, pass.Token);
        }
        catch (OperationCanceledException)
        {
        }
        catch (ShortageException exception)
        {
            problem = exception.Message;
            isShort = true;
        }
        catch (Exception exception) when (exception is not OutOfMemoryException)
        {
            problem = exception.Message;
        }
        bool stopped = pass.IsCancellationRequested;
        pass.Cancel();
        (string Why, bool MayGoOn) end = await watch ?? ("it was stopped", true);
        SetPace(isBesideGame: false);
        if (stopped)
        {
            WaitingFolders.Record(root, version, waiting with { State = WaitingFolder.Waiting, Percent = 0, Step = null });
            ct.ThrowIfCancellationRequested();
            note($"{folder.Name} waits: {end.Why}");
            return end.MayGoOn;
        }
        if (problem is not null)
        {
            string identity = WaitingFolders.Identity(waiting.Path, version);
            int failures = isShort ? 0 : waiting.Identity == identity ? waiting.Failures + 1 : 1;
            note($"could not prepare {folder.Name}: {problem}");
            WaitingFolders.Record(root, version, new(waiting.Path, WaitingFolder.Failed, 0, null, problem, failures, identity,
                DateTime.UtcNow.ToString("O")));
        }
        else
        {
            WaitingFolders.Ready(root, version, waiting.Path);
            note($"{folder.Name} is ready");
        }
        WaitingFolders.ForgetWanted(root, waiting.Path);
        return !isShort;   // the other folders would run short too
    }

    /// <summary>The whole folder: its slot, its servers' patches, its world sets and its maps. Returns why it failed, or null.</summary>
    private async Task<string?> PrepareWaitingFolderAsync(string root, string version, string tools, PlayerDatFolder folder,
        PlayerLayout.UpdateSettings settings, CancellationToken ct)
    {
        if (ValidateDat(folder.Path) is string invalid)
        {
            return invalid;
        }
        RequireFolderSpace(root, DiskSpace.UpdateAllowanceBytes);
        _isMissingExtras = false;
        string game = Path.Combine(Path.GetDirectoryName(tools)!, "game");
        string cache = PlayerLayout.CacheDirectory(root);
        string? earlier = WaitingFolders.LastReadyVersion(root, version, folder.Path);
        string? earlierGame = earlier is null ? null : Path.Combine(PlayerLayout.VersionDirectory(root, earlier), "game");
        string? earlierLocal = earlierGame is null ? null
            : Path.Combine(earlierGame, "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        int workers = PassBudget(1, lowPriority: false, ParallelFolderBudget.HasNoSeekPenalty(cache)).ExportWorkersPerFolder;
        string? defaultId = PlayerDatFolders.Default(settings.DatFolders)?.Id;
        int code = await RunContentPassAsync(tools, cache, folder.Path, ct,
            new(defaultId == folder.Id, null, earlierLocal, ExportWorkers: workers, LowPriority: _isBesideGame, ReuseHeldSlot: true));
        ct.ThrowIfCancellationRequested();
        if (code != 0 || DatFolderSlots.PreparedBaseKey(tools, folder.Path) is null)
        {
            RequireFolderSpace(root, 1L << 30);
            if (_runner.IsOutOfMemory)
            {
                throw new ShortageException(_runner.DatError ?? "Your PC ran out of memory.");
            }
            return _runner.DatError ?? "Setup could not prepare this game data folder.";
        }
        int missingLandblocks = _runner.MissingLandblocks;
        string? fingerprint = _runner.InputFingerprint;
        await StageNewDatWorldAsync(tools, folder.Path, settings, ct, previousGame: earlierGame);
        if (defaultId == folder.Id)
        {
            try
            {
                await StageReleaseMapAsync(root, version, earlier, tools, folder.Path, game, cache, settings,
                    missingLandblocks, fingerprint, ct);
            }
            catch (Exception exception) when (exception is not (OperationCanceledException or OutOfMemoryException))
            {
                _isMissingExtras = true;
                Log($"[wizard] map: this release's map could not be prepared: {exception.Message}");
            }
            ct.ThrowIfCancellationRequested();
        }
        ContentPass[] servers = DatFolderSlots.WorldInputs(root, tools, [folder], defaultId ?? PlayerDatFolders.LegacyId)
            .Where(input => input.Overlay is not null)
            .Select((input, index) => new ContentPass($"server overlay {index + 1}", folder.Path, IsDefault: false, input.Overlay)).ToArray();
        if (servers.Length > 0)
        {
            await PrepareServerOverlaysAsync(tools, cache, servers, earlierLocal, isRepair: false, new SetupStageTimer(), ct,
                lowPriority: _isBesideGame);
            foreach (ContentPass server in servers.Where(server =>
                DatFolderSlots.PreparedSlotKey(tools, folder.Path, server.Overlay) is not null))
            {
                await StageNewDatWorldAsync(tools, folder.Path, settings, ct, server.Overlay, earlierGame);
            }
        }
        await StageLocalWorldMapsAsync(tools, game, cache, ct);
        ct.ThrowIfCancellationRequested();
        RequireSpaceForExtras(root);
        return null;
    }

    /// <summary>As in every install, patches and maps are extras: a folder is playable without one that fails. But a
    /// full drive is no reason to go without.</summary>
    private void RequireSpaceForExtras(string root)
    {
        if (_isMissingExtras)
        {
            RequireFolderSpace(root, 1L << 30);
        }
    }

    /// <summary>The map the release itself names, which only the retail game data has. The earlier version's files are
    /// used again when it is the same map.</summary>
    private async Task StageReleaseMapAsync(string root, string version, string? earlier, string tools, string dat, string game,
        string cache, PlayerLayout.UpdateSettings settings, int missingLandblocks, string? fingerprint, CancellationToken ct)
    {
        string? source = SourceIdentityFromSlotKey(DatFolderSlots.PreparedBaseKey(tools, dat));
        if (source != ChannelInstaller.RetailWorldSource || missingLandblocks != 0
            || ChannelInstaller.HasInstalledWorldMap(game, null, source)
            || ChannelInstaller.LoadSeed(root, version)?.MapManifest is not string manifest)
        {
            return;
        }
        if (earlier is not null && ChannelInstaller.LoadSeed(root, earlier)?.MapManifest == manifest)
        {
            PlayerLayout.SeedMap(PlayerLayout.VersionDirectory(root, earlier), PlayerLayout.VersionDirectory(root, version));
        }
        using HttpClient http = ChannelInstaller.CreateHttpClient();
        await StageMapAsync(tools, dat, game, previousGame: null, new Uri(settings.BaseUrl, UriKind.Absolute), manifest,
            new ChannelInstaller(http) { Throttle = FolderThrottle() }, source, [], overlay: null, cache,
            MapSourceIdentityCache.CaptureInputs(dat, cache, includeLastServerOverlay: false), stages: null, ct,
            missingLandblocks, fingerprint);
    }

    private void RequireFolderSpace(string root, long needed)
    {
        DriveInfo drive = new(Path.GetPathRoot(Path.GetFullPath(root))!);
        if (DiskSpace.Problem(DiskSpace.DriveLabel(drive), FreeSpace(drive), needed) is string full)
        {
            throw new ShortageException(full);
        }
    }

    private static bool IsWanted(string root, string folder) =>
        WaitingFolders.ReadWanted(root) is string wanted && DatFolderSlots.SamePath(wanted, folder);

    /// <summary>Work from here on at full speed, or as little as a game beside it can feel.</summary>
    private void SetPace(bool isBesideGame)
    {
        _isBesideGame = isBesideGame;
        BoundedProcessRunner.Patience = isBesideGame ? PatienceBesideGame : 1;
        // The exporter takes its thread count from this.
        Environment.SetEnvironmentVariable("DOTNET_PROCESSOR_COUNT", isBesideGame
            ? QuietWork.QuietThreads(Environment.ProcessorCount).ToString(System.Globalization.CultureInfo.InvariantCulture) : null);
        _work?.Begin(isBesideGame);
    }

    private BandwidthThrottle? FolderThrottle() => _isBesideGame ? new() : null;

    /// <summary>How to work now, once no game asks for quiet. Null when that takes too long.</summary>
    private static async Task<FolderPace?> WaitForPaceAsync(string root, Action<string> note, CancellationToken ct)
    {
        Stopwatch held = Stopwatch.StartNew();
        FolderPace pace;
        while ((pace = QuietWork.ReadPace(root)) == FolderPace.Held)
        {
            if (held.Elapsed > LongestHold)
            {
                note("the running game needs the PC to itself; the rest waits for the next time");
                return null;
            }
            await Task.Delay(PacePollTime, ct);
        }
        return pace;
    }

    /// <summary>Why nothing may run beside a game now, or null.</summary>
    private string? WhyNotBesideGame(string root, ulong memoryNeeded)
    {
        ulong memory = ParallelFolderBudget.AvailableMemoryBytes();
        return _work is null ? "Windows gives no control over the work"
            : BackgroundEnvironment.IsOnBattery() ? "the PC runs on its battery"
            : BackgroundEnvironment.IsBatterySaverOn() ? "battery saver is on"
            : BackgroundEnvironment.IsNetworkMetered() ? "the network is metered"
            : memory < memoryNeeded ? $"only {memory >> 20:N0} MB of memory are free"
            : FreeSpace(new DriveInfo(Path.GetPathRoot(Path.GetFullPath(root))!)) < DriveSpaceToGoOn ? "the drive is nearly full"
            : null;
    }

    /// <summary>Keep the running folder at its pace, and end it once the player waits for another one that is not
    /// ready, a game starts or ends playing, or the PC cannot spare the work. Returns why it ended it, and whether the
    /// worker goes on with the next one.</summary>
    private async Task<(string Why, bool MayGoOn)?> WatchPassAsync(string root, string running, CancellationTokenSource pass)
    {
        (string, bool) End(string why, bool mayGoOn)
        {
            _work?.End();
            pass.Cancel();
            return (why, mayGoOn);
        }
        Stopwatch held = new();
        TimeSpan heldInAll = TimeSpan.Zero;
        try
        {
            for (int turn = 1; ; turn++)
            {
                await Task.Delay(PacePollTime, pass.Token);
                FolderPace pace = QuietWork.ReadPace(root);
                if (_isBesideGame != (pace != FolderPace.Full))
                {
                    return End(_isBesideGame ? "the game no longer needs it quiet" : "a game is played now", true);
                }
                if (_isBesideGame)
                {
                    _work?.Keep(pace == FolderPace.Held);
                    if (pace == FolderPace.Held)
                    {
                        held.Start();
                    }
                    else
                    {
                        heldInAll += held.Elapsed;
                        held.Reset();
                    }
                    if (held.Elapsed > LongestHold)
                    {
                        return End("the running game needs the PC to itself", false);
                    }
                    if (turn % ConditionPollTurns == 0 && WhyNotBesideGame(root, MemoryToGoOn) is string unfit)
                    {
                        return End(unfit, false);
                    }
                }
                if (turn % WantedPollTurns == 0 && WaitingFolders.ReadWanted(root) is string wanted
                    && !DatFolderSlots.SamePath(wanted, running)
                    && WaitingFolders.List(root).Any(folder => DatFolderSlots.SamePath(folder.Path, wanted)))
                {
                    return End("the player wants another folder first", true);
                }
            }
        }
        catch (OperationCanceledException)
        {
            return null;
        }
        finally
        {
            if (_isBesideGame)
            {
                TimeSpan still = heldInAll + held.Elapsed;
                Dispatcher.Invoke(() => Log($"[folders] held still for the game for {still.TotalSeconds:N0} s of it"));
            }
        }
    }

    /// <summary>Write how far the folder is, about once a second, until disposed.</summary>
    private IDisposable ReportFolderProgress(string root, string version, WaitingFolder folder)
    {
        FolderProgress progress = new(DateTime.UtcNow);
        void OnMark(PackMark mark) => progress.OnMark(mark, DateTime.UtcNow);
        _runner.Marker += OnMark;
        (int Percent, string Step) shown = (-1, "");
        object gate = new();
        bool ended = false;
        Timer timer = new(_ =>
        {
            lock (gate)
            {
                (int Percent, string Step) now = progress.At(DateTime.UtcNow);
                if (ended || now == shown)
                {
                    return;
                }
                try
                {
                    WaitingFolders.Record(root, version, folder with
                        { State = WaitingFolder.Preparing, Percent = now.Percent, Step = now.Step, Reason = null });
                    shown = now;
                }
                catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
                {
                    // Only the shown progress is late; the next tick writes it.
                }
            }
        }, null, TimeSpan.Zero, TimeSpan.FromSeconds(1));
        return new Ending(() =>
        {
            _runner.Marker -= OnMark;
            timer.Dispose();
            lock (gate)
            {
                ended = true;   // a tick already on its way writes nothing over the result
            }
        });
    }

    private sealed class Ending(Action end) : IDisposable
    {
        public void Dispose() => end();
    }
}
