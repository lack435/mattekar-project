using System.IO;

namespace ACSetupWizard;

// Prepares what joined servers changed in their game data, once the player has closed the game (#10013).
// It is part of the quiet background work of MainWindow.BackgroundUpdate.cs and keeps its manners: low
// priority, ended at once when a game starts, continued after the next session. A server's earlier slot
// stays in use until the new one is complete.
public partial class MainWindow
{
    /// <summary>Room a server's new slot needs beside the one it replaces.</summary>
    private const long ServerPatchesDiskBytes = DiskSpace.UpdateAllowanceBytes + PreparedUpdate.ExtraDiskHeadroomBytes;

    private async Task PrepareServerPatchesAsync(BackgroundRunState state, bool useNetwork)
    {
        // An update's own setup (--background-apply) prepares every server with the new version instead.
        if (_opts.BackgroundApply is not null || PlayerLayout.CurrentVersion(state.Root) is not string version)
        {
            return;
        }
        string tools = ToolsForVersion(state.Root, version);
        // The patches arrive while the game runs, so look for them only once it has closed.
        if (!SupportsDatSlots(tools) || !DatFolderSlots.IsPrepared(tools)
            || !await WaitForGamesToExitAsync(state, "no newer release"))
        {
            return;
        }
        if (BackgroundEnvironment.IsBatterySaverOn())
        {
            state.LogBg("battery saver is active; not preparing server changes");
            return;
        }
        // Everything below is read under the lock: another Setup may just have finished an update.
        using FileStream? setupLock = await LockAfterFoldersWorkerAsync(state);
        if (setupLock is null)
        {
            state.LogBg("setup.lock is held by another Setup instance; not preparing server changes");
            return;
        }
        PlayerLayout.UpdateSettings? settings = PlayerLayout.ReadUpdateSettings(state.Root);
        if (settings is not { Checks: true, BackgroundUpdates: true, DatFolders: { } folders }
            || PlayerLayout.CurrentVersion(state.Root) != version)
        {
            state.LogBg("settings or installed version changed; not preparing server changes");
            return;
        }
        List<ServerPatches> pending = [];
        foreach (ServerPatches server in DatFolderSlots.UnpreparedServerPatches(state.Root, tools, folders))
        {
            if (DatFolderSlots.HasGivenUp(server, version))
            {
                state.LogBg($"{server.Server} could not be prepared before; not tried again until its game data "
                    + "or Mattekar changes");
                continue;
            }
            pending.Add(server);
        }
        if (pending.Count == 0 && !DatFolderSlots.HasSupersededSlots(state.Root, tools))
        {
            state.LogBg("no server changes to prepare");
            return;
        }
        Interlocked.Exchange(ref state.InPreparePhase, 1);
        if (state.PrepareStopEvent.WaitOne(0) || BackgroundEnvironment.IsAnyGameRunning(state.Root, null))
        {
            state.LogBg("game started again before server changes were prepared; yielding immediately");
            return;
        }
        BackgroundEnvironment.EnterLowPriorityPrepareMode();

        using CancellationTokenSource monitorCts = CancellationTokenSource.CreateLinkedTokenSource(state.PrepareCts.Token);
        Task monitor = StartPrepareMonitor(state, monitorCts.Token);
        try
        {
            await PrepareServerPatchesAsync(state, tools, version, settings, pending, useNetwork);
        }
        finally
        {
            monitorCts.Cancel();
            await monitor;
        }
        state.Stages.WriteSummary(line => state.LogBg(line));
    }

    private async Task PrepareServerPatchesAsync(BackgroundRunState state, string tools, string version,
        PlayerLayout.UpdateSettings settings, IReadOnlyList<ServerPatches> pending, bool useNetwork)
    {
        CancellationToken ct = state.PrepareCts.Token;
        string cache = PlayerLayout.CacheDirectory(state.Root);
        int workers = BackgroundEnvironment.BackgroundPrepareBudget(1, Environment.ProcessorCount,
            ParallelFolderBudget.AvailableMemoryBytes(), ParallelFolderBudget.HasNoSeekPenalty(cache)).ExportWorkersPerFolder;
        bool prepared = false;
        for (int index = 0; index < pending.Count; index++)
        {
            ct.ThrowIfCancellationRequested();
            ServerPatches server = pending[index];
            if (new DriveInfo(Path.GetPathRoot(Path.GetFullPath(state.Root))!).AvailableFreeSpace < ServerPatchesDiskBytes)
            {
                state.LogBg($"not enough free disk space to prepare {server.Server} "
                    + $"(needs {ServerPatchesDiskBytes >> 30} GB); its earlier content stays in use");
                break;
            }
            int number = index + 1;
            state.LogBg($"preparing changes from {server.Server} ({number} of {pending.Count})");
            state.ShowOrUpdateNotice(notice => notice.ShowPreparingServer(server.Server, number, pending.Count), version);
            int code = await state.Stages.TimeAsync($"server {number} ({server.Server})",
                () => RunContentPassAsync(tools, cache, server.DatDirectory, ct,
                    new(false, server.Overlay, ExportWorkers: workers, LowPriority: true)),
                line => state.LogBg(line));
            ct.ThrowIfCancellationRequested();
            if (code != 0 || DatFolderSlots.PreparedSlotKey(tools, server.DatDirectory, server.Overlay) is null)
            {
                state.LogBg($"could not prepare {server.Server} (exit {code}); its earlier content stays in use");
                // A launch signals its stop before a game process shows, and the watcher may not have seen it yet.
                if (!state.PrepareStopEvent.WaitOne(0) && !BackgroundEnvironment.IsAnyGameRunning(state.Root, null))
                {
                    DatFolderSlots.RecordPrepareFailure(server, version);
                }
                continue;
            }
            prepared = true;
            if (useNetwork)
            {
                await StageNewDatWorldAsync(tools, server.DatDirectory, settings, ct, server.Overlay);
            }
            state.LogBg($"{server.Server} is prepared");
        }
        if (prepared)
        {
            await StageLocalWorldMapsAsync(tools, Path.Combine(Path.GetDirectoryName(tools)!, "game"), cache, ct);
        }
        if (DatFolderSlots.HasSupersededSlots(state.Root, tools))
        {
            BoundedProcessResult removed = await PackRunner.RemoveSupersededSlotsAsync(
                ResolvePython(tools), tools, settings.DatFolders![0].Path, cache, ct);
            state.LogBg($"removed superseded content (exit {removed.ExitCode}) {removed.StandardOutput.Trim()}");
        }
    }
}
