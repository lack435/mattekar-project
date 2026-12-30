using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Windows;
using Microsoft.Win32;

namespace ACSetupWizard;

// Background download (Phase 1, while playing) and low-priority post-quit preparation (Phase 2)
// for ADR 0047 updates (#9913). Never touches current.json or Mattekar.exe; next launch switches
// over automatically once prepared-update.json and all prepared files pass verification.
public partial class MainWindow
{
    private const int DefaultBackgroundSettleMs = 30_000;
    private static readonly TimeSpan StoppedNoticeTime = TimeSpan.FromSeconds(4);
    private const int BackgroundDownloadWorkers = 1;
    private const int BackgroundPieceWorkers = 1;
    // 32 KiB SO_RCVBUF prevents Windows TCP auto-tuning from growing past 256+ KiB on slow lines
    // while still saturating the 1 MB/s cap at ~30 ms RTT on broadband.
    private const int BackgroundReceiveBufferBytes = 32_768;

    private sealed class BackgroundRunState(
        string root,
        SetupStageTimer stages,
        CancellationTokenSource hardCts,
        CancellationTokenSource prepareCts,
        EventWaitHandle prepareStopEvent,
        Action<string> logBg,
        Action<Action<BackgroundUpdateNotice>, string> showOrUpdateNotice)
    {
        public string Root { get; } = root;
        public SetupStageTimer Stages { get; } = stages;
        public CancellationTokenSource HardCts { get; } = hardCts;
        public CancellationTokenSource PrepareCts { get; } = prepareCts;
        public EventWaitHandle PrepareStopEvent { get; } = prepareStopEvent;
        public Action<string> LogBg { get; } = logBg;
        public Action<Action<BackgroundUpdateNotice>, string> ShowOrUpdateNotice { get; } = showOrUpdateNotice;
        public volatile BandwidthThrottle? ActiveThrottle;
        public int InPreparePhase;
    }

    /// <summary>Entry point for <c>--background-update</c> and <c>--background-apply &lt;version&gt;</c>.
    /// Every failure is logged and exits 0 quietly so the player's current install stays untouched.</summary>
    public async void RunBackgroundUpdate()
    {
        try
        {
            string root = PlayerLayout.RootForInstalledCommand(_fixedRoot);
            _installRoot = root;
            await RunBackgroundUpdateAsync(root);
        }
        catch (Exception exception)
        {
            Log($"[bg-update] stopped unexpectedly: {exception.Message}");
        }
        finally
        {
            _tick?.Stop();
            _runLog?.Dispose();
            _runLog = null;
        }
        ExitWatchdog.Arm(0, ExitWatchdog.Grace,
                         _installRoot is null ? null : Path.Combine(_installRoot, PlayerLayout.BackgroundLogFileName));
        Application.Current.Shutdown(0);
    }

    internal async Task RunBackgroundUpdateAsync(string root)
    {
        FileStream? bgLock = PlayerLayout.TryBackgroundLock(root);
        if (bgLock is null)
        {
            return;
        }

        _runLog = SetupRunLog.Open(
            root,
            fileName: PlayerLayout.BackgroundLogFileName,
            previousFileName: PlayerLayout.PreviousBackgroundLogFileName);
        SetupStageTimer stages = new();
        using CancellationTokenSource hardCts = new();
        using CancellationTokenSource prepareCts = CancellationTokenSource.CreateLinkedTokenSource(hardCts.Token);
        using EventWaitHandle hardStopEvent = BackgroundEnvironment.CreateResetEvent(
            BackgroundEnvironment.HardStopEventName(root));
        using EventWaitHandle prepareStopEvent = BackgroundEnvironment.CreateResetEvent(
            BackgroundEnvironment.PrepareStopEventName(root));
        BackgroundUpdateNotice? notice = null;

        void LogBg(string message) => Dispatcher.Invoke(() => Log($"[bg-update] {message}"));

        void ShowOrUpdateNotice(Action<BackgroundUpdateNotice> update, string version)
        {
            if (_opts.Auto)
            {
                return;
            }
            Dispatcher.Invoke(() =>
            {
                if (notice is null)
                {
                    notice = new BackgroundUpdateNotice(version);
                    notice.StopRequested += () =>
                    {
                        LogBg("player clicked Stop on the background notice");
                        hardCts.Cancel();
                    };
                    update(notice);
                    notice.Show();
                }
                else if (!notice.Stopped)
                {
                    update(notice);
                }
            });
        }

        void CloseNotice() => Dispatcher.Invoke(() =>
        {
            if (notice is not null)
            {
                notice.CloseWhenDone();
                notice = null;
            }
        });

        BackgroundRunState state = new(root, stages, hardCts, prepareCts, prepareStopEvent, LogBg, ShowOrUpdateNotice);

        void OnSessionEnding(object? sender, SessionEndingEventArgs args)
        {
            LogBg($"Windows session ending ({args.Reason}); stopping background update immediately");
            hardCts.Cancel();
        }

        void OnPowerModeChanged(object? sender, PowerModeChangedEventArgs args)
        {
            if (args.Mode == PowerModes.Suspend)
            {
                LogBg("system suspending; allowing sleep");
            }
            else if (args.Mode == PowerModes.Resume)
            {
                LogBg("system resumed from sleep");
                state.ActiveThrottle?.OnSystemResumed();
            }
        }

        SystemEvents.SessionEnding += OnSessionEnding;
        SystemEvents.PowerModeChanged += OnPowerModeChanged;

        Task eventWatcher = StartStopEventWatcher(hardStopEvent, prepareStopEvent, state);
        try
        {
            LogBg($"started for {root} (mode={(_opts.BackgroundApply is null ? "check" : $"apply {_opts.BackgroundApply}")}, "
                + $"watchPid={_opts.WatchPid?.ToString() ?? "none"})");
            BackgroundEnvironment.EnterQuietBackgroundMode();

            if (_opts.BackgroundApply is null)
            {
                int settleMs = _opts.BackgroundSettleMs ?? DefaultBackgroundSettleMs;
                if (settleMs > 0)
                {
                    LogBg($"waiting {settleMs / 1000.0:F1}s settle delay before checking channel");
                    await WaitSettleOrQuitAsync(root, settleMs, hardCts.Token);
                }
            }
            hardCts.Token.ThrowIfCancellationRequested();

            PlayerLayout.UpdateSettings? settings = PlayerLayout.ReadUpdateSettings(root);
            if (settings is null || !settings.Checks || !settings.BackgroundUpdates)
            {
                LogBg("background updates disabled or settings unavailable; exiting");
                return;
            }
            if (BackgroundEnvironment.IsNetworkMetered())
            {
                LogBg("network connection is metered; skipping background download");
                await PrepareServerPatchesAsync(state, useNetwork: false);
                return;
            }

            using HttpClient http = ChannelInstaller.CreateHttpClient(
                BackgroundDownloadWorkers, BackgroundReceiveBufferBytes);
            UpdateCheckResult check = await UpdateCheck.CheckAsync(
                root, http, TimeSpan.FromSeconds(15), hardCts.Token, checkWorldComponents: false);
            LogBg($"channel check: {check.Reason}");
            if (check.Offer is not UpdateOffer offer)
            {
                await PrepareServerPatchesAsync(state, useNetwork: true);
                return;
            }
            if (_opts.BackgroundApply is string expected && offer.Pointer.Version != expected)
            {
                LogBg($"channel moved from {expected} to {offer.Pointer.Version}; stopping");
                return;
            }
            if (PreparedUpdate.VerifyReadyForSwitchOver(root, offer, out _))
            {
                LogBg($"Mattekar {offer.Pointer.Version} is already prepared and verified; nothing to do");
                return;
            }

            string version = offer.Pointer.Version;
            string current = offer.Current;
            string versionDir = PlayerLayout.VersionDirectory(root, version);
            InstallSeed? seed = ChannelInstaller.LoadSeed(root, current);

            ChannelInstaller installer = new(http);
            installer.Note += line => LogBg(line);
            string channelUrl = ChannelInstaller.ChannelUrl(offer.BaseUri, offer.Pointer.Channel);
            ReleasePlan plan = await installer.FetchAsync(channelUrl, offer.PublicKey, hardCts.Token);
            if (plan.Pointer.Version != version)
            {
                LogBg($"channel moved to {plan.Pointer.Version} while fetching release plan; stopping");
                return;
            }

            string dat = offer.Settings.DatDirectory ?? DefaultDatDir;
            if (ValidateDat(dat) is string datError)
            {
                LogBg($"recorded DAT folder unusable ({datError}); leaving normal update to handle it");
                return;
            }
            if (!HasBackgroundDiskSpace(root, plan, versionDir, current, offer.Settings, dat, seed, out string diskReason))
            {
                LogBg(diskReason);
                return;
            }

            // Preserve ADR 0047's updater hand-off: let the offered release's own setup run download + prepare.
            if (_opts.BackgroundApply is null && offer.Pointer.Updater is not null)
            {
                await HandOffBackgroundSetupAsync(installer, offer, root, seed, state, () =>
                {
                    bgLock?.Dispose();
                    bgLock = null;
                });
                return;
            }

            if (!await RunBackgroundDownloadPhaseAsync(installer, plan, versionDir, version, seed, state))
            {
                return;
            }
            if (!await WaitForGamesToExitAsync(state))
            {
                return;
            }
            using HttpClient prepareHttp = ChannelInstaller.CreateHttpClient();
            ChannelInstaller prepareInstaller = new(prepareHttp);
            prepareInstaller.Note += line => LogBg(line);
            await RunBackgroundPreparePhaseAsync(prepareHttp, prepareInstaller, offer, plan, versionDir, version, current, seed, state);
        }
        catch (OperationCanceledException)
        {
            LogBg("background update cancelled cleanly");
        }
        catch (Exception exception)
        {
            LogBg($"background update failed quietly ({exception.Message}); current install stays playable");
        }
        finally
        {
            bool stoppedByPlayer = Dispatcher.Invoke(() => notice is { Stopped: true, IsVisible: true });
            if (!stoppedByPlayer)
            {
                CloseNotice();
            }
            SystemEvents.SessionEnding -= OnSessionEnding;
            SystemEvents.PowerModeChanged -= OnPowerModeChanged;
            hardCts.Cancel();
            try { await eventWatcher; } catch (Exception) { }
            // Closed before the lock is free: the next background run opens the same file.
            _runLog?.Dispose();
            _runLog = null;
            bgLock?.Dispose();
            if (stoppedByPlayer)
            {
                await Task.Delay(StoppedNoticeTime);   // long enough to read; nothing runs any more
                CloseNotice();
            }
        }
    }

    private static Task StartStopEventWatcher(EventWaitHandle hardStopEvent, EventWaitHandle prepareStopEvent,
                                              BackgroundRunState state) =>
        Task.Run(() =>
        {
            WaitHandle[] handles = [hardStopEvent, prepareStopEvent, state.HardCts.Token.WaitHandle];
            while (!state.HardCts.IsCancellationRequested)
            {
                int signaled = WaitHandle.WaitAny(handles, 250);
                if (signaled == 0)
                {
                    state.LogBg("hard-stop event signaled; stopping background update");
                    state.HardCts.Cancel();
                    break;
                }
                if (signaled == 1)
                {
                    if (Volatile.Read(ref state.InPreparePhase) != 0)
                    {
                        state.LogBg("prepare-stop event signaled (game launching); yielding immediately");
                        state.PrepareCts.Cancel();
                        break;
                    }
                    // A second game launch during Phase 1 (multiboxing) does not cancel quiet download.
                    prepareStopEvent.Reset();
                }
                else if (signaled == 2)
                {
                    break;
                }
            }
        });

    private async Task HandOffBackgroundSetupAsync(ChannelInstaller installer, UpdateOffer offer, string root,
                                                   InstallSeed? seed, BackgroundRunState state, Action releaseLock)
    {
        string version = offer.Pointer.Version;
        long rate = _opts.BackgroundRateBytesPerSecond ?? BandwidthThrottle.DefaultBytesPerSecond;
        BandwidthThrottle stageThrottle = new(rate, state.LogBg);
        state.ActiveThrottle = stageThrottle;
        string entry;
        DownloadSummary stageSummary;
        try
        {
            (entry, stageSummary) = await UpdateHandoff.StageAsync(
                installer, offer.BaseUri, offer.Pointer, root, seed, state.HardCts.Token,
                stageThrottle, BackgroundDownloadWorkers);
        }
        finally
        {
            state.ActiveThrottle = null;
        }
        state.LogBg($"staged {version}'s setup ({stageSummary.Fetched:N0} downloaded, "
            + $"{stageSummary.Linked:N0} linked); handing off");
        releaseLock();
        ProcessStartInfo handoff = UpdateHandoff.BackgroundStartInfo(
            entry, root, version, _opts.WatchPid, _opts.BackgroundRateBytesPerSecond, _opts.Auto);
        using Process? child = Process.Start(handoff);
        if (child is not null)
        {
            BackgroundEnvironment.SetChildLowPriority(child);
        }
    }

    private async Task<bool> RunBackgroundDownloadPhaseAsync(
        ChannelInstaller installer, ReleasePlan plan, string versionDir, string version,
        InstallSeed? seed, BackgroundRunState state)
    {
        long rateBps = _opts.BackgroundRateBytesPerSecond ?? BandwidthThrottle.DefaultBytesPerSecond;
        BandwidthThrottle throttle = new(rateBps, state.LogBg);
        state.ActiveThrottle = throttle;
        bool quitDuringDownload = false;
        double lastDownloadPct = 0;

        installer.Progress += progress =>
        {
            if (progress.Total > 0)
            {
                lastDownloadPct = progress.Percent;
                if (quitDuringDownload)
                {
                    state.ShowOrUpdateNotice(n => n.ShowDownloading(version, lastDownloadPct), version);
                }
            }
        };

        using CancellationTokenSource downloadMonitorCts = CancellationTokenSource.CreateLinkedTokenSource(state.HardCts.Token);
        Task downloadMonitor = Task.Run(async () =>
        {
            while (!downloadMonitorCts.IsCancellationRequested)
            {
                try
                {
                    await Task.Delay(1000, downloadMonitorCts.Token);
                }
                catch (OperationCanceledException)
                {
                    break;
                }
                PlayerLayout.UpdateSettings? liveSettings = PlayerLayout.ReadUpdateSettings(state.Root);
                if (liveSettings is null || !liveSettings.BackgroundUpdates)
                {
                    state.LogBg("background updates turned off during download; stopping");
                    PreparedUpdate.Clear(state.Root);
                    state.HardCts.Cancel();
                    break;
                }
                if (BackgroundEnvironment.IsNetworkMetered())
                {
                    state.LogBg("network became metered during download; stopping");
                    state.HardCts.Cancel();
                    break;
                }
                if (!quitDuringDownload && !BackgroundEnvironment.IsAnyGameRunning(state.Root, _opts.WatchPid))
                {
                    if (BackgroundEnvironment.IsBatterySaverOn())
                    {
                        state.LogBg("battery saver is on after quit; pausing background update");
                        state.HardCts.Cancel();
                        break;
                    }
                    quitDuringDownload = true;
                    state.LogBg("game exited mid-download; showing notice and finishing download");
                    BackgroundEnvironment.EnterLowPriorityPrepareMode();
                    throttle.Disable();
                    state.ShowOrUpdateNotice(n => n.ShowDownloading(version, lastDownloadPct), version);
                }
            }
        });

        try
        {
            DownloadSummary summary = await state.Stages.TimeAsync("background download", () =>
                installer.DownloadAsync(plan, versionDir, BackgroundDownloadWorkers, state.HardCts.Token, seed,
                                        throttle, BackgroundPieceWorkers),
                line => state.LogBg(line));
            state.LogBg($"download complete for {version} ({summary.Kept:N0} kept, {summary.Linked:N0} linked, "
                + $"{summary.Fetched:N0} fetched, {summary.FetchedBytes / 1e6:N1} MB in {summary.Elapsed.TotalSeconds:F1}s)");
            if (PlayerLayout.TryWriteReleaseManifest(state.Root, version, plan.ReleaseBytes) is string manifestError)
            {
                state.LogBg($"could not cache release manifest for {version}: {manifestError}");
                return false;
            }
            return true;
        }
        finally
        {
            state.ActiveThrottle = null;
            downloadMonitorCts.Cancel();
            try { await downloadMonitor; } catch (OperationCanceledException) { }
        }
    }

    private async Task<bool> WaitForGamesToExitAsync(BackgroundRunState state,
        string reason = "download finished while playing")
    {
        if (!BackgroundEnvironment.IsAnyGameRunning(state.Root, _opts.WatchPid))
        {
            return true;
        }
        state.LogBg($"{reason}; waiting for game exit before preparing");
        string? installed = PlayerLayout.CurrentVersion(state.Root);
        int pollCount = 0;
        while (BackgroundEnvironment.IsAnyGameRunning(state.Root, _opts.WatchPid)
               && !state.HardCts.IsCancellationRequested)
        {
            await Task.Delay(1000, state.HardCts.Token);
            if (++pollCount % 10 == 0)
            {
                if (PlayerLayout.CurrentVersion(state.Root) != installed)
                {
                    state.LogBg("installed version changed while waiting for exit; stopping");
                    return false;
                }
                PlayerLayout.UpdateSettings? liveSettings = PlayerLayout.ReadUpdateSettings(state.Root);
                if (liveSettings is null || !liveSettings.BackgroundUpdates)
                {
                    state.LogBg("background updates turned off while waiting for exit; stopping");
                    PreparedUpdate.Clear(state.Root);
                    return false;
                }
            }
        }
        state.HardCts.Token.ThrowIfCancellationRequested();
        return true;
    }

    private async Task RunBackgroundPreparePhaseAsync(
        HttpClient http, ChannelInstaller installer, UpdateOffer offer, ReleasePlan plan,
        string versionDir, string version, string current, InstallSeed? seed, BackgroundRunState state)
    {
        if (BackgroundEnvironment.IsBatterySaverOn())
        {
            state.LogBg("battery saver is active; skipping post-quit preparation");
            return;
        }
        PlayerLayout.UpdateSettings? postQuitSettings = PlayerLayout.ReadUpdateSettings(state.Root);
        if (postQuitSettings is null || !postQuitSettings.Checks || !postQuitSettings.BackgroundUpdates)
        {
            state.LogBg("background updates disabled after quit; skipping preparation");
            return;
        }
        if (PlayerLayout.CurrentVersion(state.Root) != current)
        {
            state.LogBg("installed version already changed; skipping preparation");
            return;
        }
        if (!string.Equals(postQuitSettings.Channel, offer.Pointer.Channel, StringComparison.Ordinal))
        {
            state.LogBg("channel changed since download; skipping preparation");
            return;
        }
        string dat = postQuitSettings.DatDirectory ?? DefaultDatDir;
        if (ValidateDat(dat) is string postDatError)
        {
            state.LogBg($"DAT folder invalid before prepare ({postDatError}); skipping");
            return;
        }
        if (!HasBackgroundDiskSpace(state.Root, plan, versionDir, current, postQuitSettings, dat, seed, out string postDiskReason))
        {
            state.LogBg(postDiskReason);
            return;
        }

        // Confirm no newer build superseded this one while the player was in-game.
        UpdateCheckResult recheck = await UpdateCheck.CheckAsync(
            state.Root, http, TimeSpan.FromSeconds(10), state.HardCts.Token, checkWorldComponents: false);
        if (recheck.Offer is UpdateOffer latestOffer && latestOffer.Pointer.Version != version)
        {
            state.LogBg($"newer release {latestOffer.Pointer.Version} published while playing; skipping prepare of {version}");
            return;
        }

        using FileStream? setupLock = await LockAfterFoldersWorkerAsync(state);
        if (setupLock is null)
        {
            state.LogBg("setup.lock is held by another Setup instance; skipping preparation");
            return;
        }

        Interlocked.Exchange(ref state.InPreparePhase, 1);
        if (state.PrepareStopEvent.WaitOne(0) || BackgroundEnvironment.IsAnyGameRunning(state.Root, null))
        {
            state.LogBg("game started again before prepare began; yielding immediately");
            return;
        }

        BackgroundEnvironment.EnterLowPriorityPrepareMode();
        DatBox.Text = dat;
        _trustKey = offer.Settings.TrustKey is null ? null : Convert.FromBase64String(offer.Settings.TrustKey);
        _updating = offer;

        string tools = Path.Combine(versionDir, "tools");
        bool keyed = SupportsDatSlots(tools);
        IReadOnlyList<PlayerDatFolder> folders = postQuitSettings.DatFolders ?? [];
        PlayerDatFolder? defaultFolder = PlayerDatFolders.Default(folders);
        PlayerDatFolder[] extraFolders = keyed
            ? folders.Where(folder => folder.Id != defaultFolder?.Id
                && !DatFolderSlots.SamePath(folder.Path, dat)).ToArray()
            : [];
        int totalFolders = 1 + extraFolders.Length;

        state.ShowOrUpdateNotice(n => n.ShowPreparing(version, 1, totalFolders, 0), version);

        using CancellationTokenSource prepareMonitorCts = CancellationTokenSource.CreateLinkedTokenSource(state.PrepareCts.Token);
        Task prepareMonitor = StartPrepareMonitor(state, prepareMonitorCts.Token);

        int prepareRc;
        try
        {
            prepareRc = await PrepareVersionContentAsync(
                state.Root, versionDir, version, current, plan, installer, offer.PublicKey,
                postQuitSettings, dat, seed, isRepair: false, state.Stages, state.PrepareCts.Token,
                lowPriority: true,
                onFolderProgress: (doneFolders, count) =>
                {
                    int shown = Math.Min(doneFolders + 1, count);
                    double pct = count > 0 ? 100.0 * doneFolders / count : 0;
                    state.ShowOrUpdateNotice(n => n.ShowPreparing(version, shown, count, pct), version);
                });
        }
        finally
        {
            prepareMonitorCts.Cancel();
            try { await prepareMonitor; } catch (OperationCanceledException) { }
        }

        if (prepareRc != 0 || state.PrepareCts.IsCancellationRequested)
        {
            state.LogBg($"background preparation did not finish (rc={prepareRc}, cancelled={state.PrepareCts.IsCancellationRequested})");
            return;
        }

        PlayerLayout.UpdateSettings? finalSettings = PlayerLayout.ReadUpdateSettings(state.Root);
        if (finalSettings is null || !finalSettings.BackgroundUpdates
            || PlayerLayout.CurrentVersion(state.Root) != current)
        {
            state.LogBg("settings or current version changed during preparation; discarding receipt");
            return;
        }
        string datFingerprint = PreparedUpdate.ComputeDatFoldersFingerprint(state.Root, finalSettings);
        Dictionary<string, long> fileStamps = PreparedUpdate.CaptureFileStamps(state.Root, version, plan.Release);
        PreparedUpdate.Receipt receipt = new(
            Version: version,
            Channel: offer.Pointer.Channel,
            BaseUrl: offer.BaseUri.AbsoluteUri,
            ReleaseSha256: offer.Pointer.ReleaseSha256,
            FromVersion: current,
            DatFoldersFingerprint: datFingerprint,
            PreparedUtc: DateTime.UtcNow.ToString("O"),
            FileStamps: fileStamps);
        PreparedUpdate.Write(state.Root, receipt);
        state.LogBg($"prepared Mattekar {version} for all {totalFolders} DAT folder(s); next launch will switch over");
        state.Stages.WriteSummary(line => state.LogBg(line));
    }

    /// <summary>Setup's lock. The worker that prepares waiting folders holds it for a while at a time, so an
    /// update waits for that instead of giving up; the worker then leaves the rest to it.</summary>
    private static async Task<FileStream?> LockAfterFoldersWorkerAsync(BackgroundRunState state)
    {
        while (true)
        {
            FileStream? held = PlayerLayout.TryLock(state.Root);
            using FileStream? idle = held is null ? PlayerLayout.TryFoldersLock(state.Root) : null;
            if (held is not null || idle is not null || BackgroundEnvironment.IsAnyGameRunning(state.Root, null))
            {
                return held;
            }
            await Task.Delay(500, state.HardCts.Token);
        }
    }

    /// <summary>Watches for what ends a preparation early: the setting turned off, battery saver, a game starting.</summary>
    private static Task StartPrepareMonitor(BackgroundRunState state, CancellationToken ct) =>
        Task.Run(async () =>
        {
            while (!ct.IsCancellationRequested)
            {
                try
                {
                    await Task.Delay(1500, ct);
                }
                catch (OperationCanceledException)
                {
                    break;
                }
                PlayerLayout.UpdateSettings? live = PlayerLayout.ReadUpdateSettings(state.Root);
                if (live is null || !live.BackgroundUpdates)
                {
                    state.LogBg("background updates turned off during preparation; cancelling");
                    PreparedUpdate.Clear(state.Root);
                    state.HardCts.Cancel();
                    break;
                }
                if (BackgroundEnvironment.IsBatterySaverOn())
                {
                    state.LogBg("battery saver turned on during preparation; cancelling");
                    state.PrepareCts.Cancel();
                    break;
                }
                if (BackgroundEnvironment.IsAnyGameRunning(state.Root, null))
                {
                    state.LogBg("game started during preparation; cancelling immediately");
                    state.PrepareCts.Cancel();
                    break;
                }
            }
        });

    private async Task WaitSettleOrQuitAsync(string root, int settleMs, CancellationToken ct)
    {
        long deadline = Environment.TickCount64 + settleMs;
        while (Environment.TickCount64 < deadline && !ct.IsCancellationRequested)
        {
            if (_opts.WatchPid is int pid && !BackgroundEnvironment.IsProcessAlive(pid)
                && !BackgroundEnvironment.IsAnyGameRunning(root, null))
            {
                return;
            }
            int step = (int)Math.Min(500, Math.Max(50, deadline - Environment.TickCount64));
            await Task.Delay(step, ct);
        }
    }

    private static bool HasBackgroundDiskSpace(string root, ReleasePlan plan, string versionDir,
                                               string current, PlayerLayout.UpdateSettings settings,
                                               string dat, InstallSeed? seed, out string reason)
    {
        try
        {
            long missing = ChannelInstaller.MissingBytes(plan.Release, versionDir, seed);
            string installedTools = Path.Combine(PlayerLayout.VersionDirectory(root, current), "tools");
            int extraSources = DatFolderSlots.ExtraInputs(root, installedTools, settings.DatFolders, dat).Length;
            long needed = missing + DiskSpace.AllowanceBytes(update: true, extraSources) + PreparedUpdate.ExtraDiskHeadroomBytes;
            DriveInfo drive = new(Path.GetPathRoot(Path.GetFullPath(root))!);
            if (drive.AvailableFreeSpace < needed)
            {
                reason = $"not enough free disk space for background update ({drive.AvailableFreeSpace >> 30} GB free, "
                       + $"need {(needed + (1L << 30) - 1) >> 30} GB); leaving normal update for next launch";
                return false;
            }
            reason = "";
            return true;
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException or ArgumentException)
        {
            reason = $"could not check disk space ({exception.Message}); skipping background update";
            return false;
        }
    }
}
