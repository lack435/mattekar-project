using System.Diagnostics;
using System.IO;
using System.Net.Http;

namespace ACSetupWizard;

public partial class MainWindow
{
    private readonly object _logBlockGate = new();

    private sealed record FolderPassResult(
        int ExitCode,
        string? SourceSlotKey,
        string? InputFingerprint,
        int MissingLandblocks,
        string? DatError);

    private void LogBufferedBlock(string label, IReadOnlyList<(DateTime Timestamp, string Line)> lines)
    {
        lock (_logBlockGate)
        {
            Dispatcher.Invoke(() =>
            {
                Log($"[wizard] ---- begin {label} ----");
                foreach ((DateTime timestamp, string line) in lines)
                {
                    _runLog?.WriteTimestampedLine(timestamp, line);
                    if (_opts.Auto)
                    {
                        Console.WriteLine(line);
                    }
                    else if (!_opts.BackgroundUpdate)
                    {
                        if (++_logLines > 500)
                        {
                            LogBox.Clear();
                            _logLines = 1;
                        }
                        LogBox.AppendText(line + "\n");
                    }
                }
                if (!_opts.Auto && !_opts.BackgroundUpdate && LogBox.IsVisible) LogBox.ScrollToEnd();
                Log($"[wizard] ---- end {label} ----");
            });
        }
    }

    private static string? SourceIdentityFromSlotKey(string? slotKey)
    {
        if (slotKey is null)
        {
            return null;
        }
        int dash = slotKey.LastIndexOf('-');
        return dash > 0 && WorldSetManifest.IsSourceIdentity(slotKey[..dash]) ? slotKey[..dash] : null;
    }

    /// <summary>Runs configured DAT folders in parallel up to <paramref name="budget"/>, buffering
    /// each folder's processor output into a contiguous timestamped block in <c>MattekarSetup.log</c>.</summary>
    private async Task<FolderPassResult> RunConfiguredDatFoldersParallelAsync(
        string tools, string cache, string defaultDat, string? installedDat,
        IReadOnlyList<PlayerDatFolder> extraFolders, string? previousLocal, bool isRepair,
        FolderParallelBudget budget, SetupStageTimer stages, CancellationToken ct,
        bool lowPriority = false, Action<int, int>? onFolderCompleted = null)
    {
        var folders = new List<(string StageLabel, string DatPath, bool IsDefault)>(1 + extraFolders.Count)
        {
            ("default DAT folder", defaultDat, true),
        };
        for (int index = 0; index < extraFolders.Count; index++)
        {
            folders.Add(($"DAT folder {index + 2} ({extraFolders[index].Name})", extraFolders[index].Path, false));
        }

        Dispatcher.Invoke(() => BeginProcessing(
            $"Refreshing {folders.Count} game data folders", includesMap: true,
            slot: new(true, null, previousLocal, isRepair, budget.ExportWorkersPerFolder)));
        Log($"[wizard] preparing {folders.Count} DAT folders in parallel (max {budget.MaxParallelFolders}, "
            + $"{budget.ExportWorkersPerFolder} export worker(s) per folder)");

        using CancellationTokenSource linked = CancellationTokenSource.CreateLinkedTokenSource(ct);
        using SemaphoreSlim slotGate = new(budget.MaxParallelFolders, budget.MaxParallelFolders);
        using SemaphoreSlim promptGate = new(1, 1);
        using SemaphoreSlim gameWaitGate = new(1, 1);
        // Serialize folders already known to share a source key so identical DAT folders never
        // mutate the same dat-sources/<slot> cache concurrently (slot-work.lock also serializes
        // newly discovered duplicates inside the Python processor).
        Dictionary<string, SemaphoreSlim> sharedSlotGates = new(StringComparer.Ordinal);
        string?[] knownSlotKeys = new string?[folders.Count];
        for (int index = 0; index < folders.Count; index++)
        {
            string? knownKey = DatFolderSlots.PreparedSlotKey(tools, folders[index].DatPath, null);
            knownSlotKeys[index] = knownKey;
            if (knownKey is not null && !sharedSlotGates.ContainsKey(knownKey))
            {
                sharedSlotGates[knownKey] = new SemaphoreSlim(1, 1);
            }
        }
        int activePasses = 0;
        int completedFolders = 0;
        var results = new FolderPassResult[folders.Count];

        Task[] tasks = new Task[folders.Count];
        try
        {
            for (int index = 0; index < folders.Count; index++)
            {
                int folderIndex = index;
                var folder = folders[index];
                SemaphoreSlim? sameSourceGate = knownSlotKeys[index] is string key ? sharedSlotGates[key] : null;
                tasks[index] = Task.Run(async () =>
                {
                    List<(DateTime Timestamp, string Line)> buffer = [];
                    object bufferGate = new();
                    void RecordLine(string line)
                    {
                        DateTime now = DateTime.Now;
                        lock (bufferGate)
                        {
                            buffer.Add((now, line));
                        }
                    }

                    Stopwatch? watch = null;
                    bool completed = false;
                    bool acquiredSlot = false;
                    bool acquiredSameSource = false;
                    try
                    {
                        if (sameSourceGate is not null)
                        {
                            await sameSourceGate.WaitAsync(linked.Token);
                            acquiredSameSource = true;
                        }
                        await slotGate.WaitAsync(linked.Token);
                        acquiredSlot = true;
                        watch = Stopwatch.StartNew();
                        Interlocked.Increment(ref activePasses);
                        bool? incompleteAccepted = null;
                        bool ConfirmOnce(int missing)
                        {
                            try
                            {
                                promptGate.Wait(linked.Token);
                            }
                            catch (OperationCanceledException)
                            {
                                return false;
                            }
                            try
                            {
                                if (linked.IsCancellationRequested)
                                {
                                    return false;
                                }
                                return incompleteAccepted ??= ConfirmIncompleteDats(missing);
                            }
                            finally
                            {
                                promptGate.Release();
                            }
                        }

                        PackRunner runner = new();
                        runner.Line += RecordLine;
                        DatSlotRequest request = new(
                            folder.IsDefault, null, previousLocal, isRepair, budget.ExportWorkersPerFolder, lowPriority);
                        int code = -1;
                        bool retriedSiblingLock = false;
                        for (int attempt = 1; ; attempt++)
                        {
                            code = await runner.RunInPlaceAsync(
                                ResolvePython(tools), tools, folder.DatPath, cache, linked.Token,
                                Headless ? null : ConfirmOnce, request);
                            if (code is 0 or -1 || runner.InstallInUse is not string heldLock)
                            {
                                break;
                            }
                            if (!retriedSiblingLock && Volatile.Read(ref activePasses) > 1)
                            {
                                retriedSiblingLock = true;
                                RecordLine("[wizard] waiting for sibling folder pass on shared slot lock");
                                await Task.Delay(500, linked.Token);
                                continue;
                            }
                            await gameWaitGate.WaitAsync(linked.Token);
                            try
                            {
                                await WaitForGameAsync(heldLock, RunningGame.ProgramFor(tools), linked.Token);
                            }
                            finally
                            {
                                gameWaitGate.Release();
                            }
                            if (attempt == MaximumPassAttempts)
                            {
                                throw new GameRunningException(RunningGame.StillClosing);
                            }
                            RecordLine("[wizard] Mattekar has closed; going on");
                        }
                        completed = code == 0;
                        results[folderIndex] = new(
                            code, runner.SourceSlotKey, runner.InputFingerprint,
                            runner.MissingLandblocks, runner.DatError);
                        if (code == 0)
                        {
                            onFolderCompleted?.Invoke(Interlocked.Increment(ref completedFolders), folders.Count);
                        }
                        else
                        {
                            linked.Cancel();
                        }
                    }
                    catch (OperationCanceledException)
                    {
                        results[folderIndex] = new(-1, null, null, 0, null);
                    }
                    finally
                    {
                        if (acquiredSlot)
                        {
                            Interlocked.Decrement(ref activePasses);
                            slotGate.Release();
                        }
                        if (acquiredSameSource)
                        {
                            sameSourceGate!.Release();
                        }
                        if (buffer.Count > 0)
                        {
                            List<(DateTime Timestamp, string Line)> snapshot;
                            lock (bufferGate)
                            {
                                snapshot = [.. buffer];
                            }
                            LogBufferedBlock(folder.StageLabel, snapshot);
                        }
                        if (watch is not null)
                        {
                            stages.Record(folder.StageLabel, watch.Elapsed,
                                line => Dispatcher.Invoke(() => Log(line)), completed);
                        }
                    }
                });
            }

            await Task.WhenAll(tasks);
        }
        finally
        {
            foreach (SemaphoreSlim gate in sharedSlotGates.Values)
            {
                gate.Dispose();
            }
        }
        ct.ThrowIfCancellationRequested();

        // Prefer the first concrete non-zero failure over sibling cancellations (-1).
        FolderPassResult? failure = results.FirstOrDefault(r => r is not null && r.ExitCode is not (0 or -1))
            ?? results.FirstOrDefault(r => r is not null && r.ExitCode != 0);
        if (failure is not null)
        {
            return failure;
        }
        FolderPassResult defaultResult = results[0];
        if (defaultResult.SourceSlotKey is not string defaultKey)
        {
            return defaultResult with { ExitCode = 1 };
        }
        DatFolderSlots.ImportLegacyOverlays(cache, defaultDat, installedDat, defaultKey);
        return defaultResult;
    }

    private async Task StageLocalWorldMapsAsync(string tools, string game, string cache, CancellationToken ct)
    {
        string script = Path.Combine(tools, "map", "local_world_maps.py");
        if (!File.Exists(script))
        {
            return;
        }
        try
        {
            ProcessStartInfo start = new() { FileName = ResolvePython(tools), WorkingDirectory = game };
            start.ArgumentList.Add(script);
            start.ArgumentList.Add("--game");
            start.ArgumentList.Add(game);
            start.ArgumentList.Add("--cache");
            start.ArgumentList.Add(cache);
            BoundedProcessResult result = await BoundedProcessRunner.RunAsync(
                start, 64 * 1024, 64 * 1024, TimeSpan.FromMinutes(5), "local world map generation", ct);
            foreach (string line in result.StandardOutput.Split('\n', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries))
            {
                Dispatcher.Invoke(() => Log(line));
            }
            if (result.ExitCode != 0)
            {
                Dispatcher.Invoke(() => Log($"[local map] warning: exit {result.ExitCode}. {result.StandardError.Trim()}"));
            }
        }
        catch (Exception error) when (error is not OperationCanceledException)
        {
            Dispatcher.Invoke(() => Log($"[local map] warning: {error.Message}"));
        }
    }

    private async Task StageExtraDatWorldsAsync(ChannelInstaller installer, Uri baseUri,
        IReadOnlyList<WorldComponentEntry> catalog, string tools, string game, string? previousGame,
        string cacheDirectory, string? previousLocal, bool isRepair, FolderParallelBudget budget,
        PlayerLayout.UpdateSettings? settings, string dat, string? defaultSource,
        SetupStageTimer? stages, CancellationToken ct, bool lowPriority = false)
    {
        DatWorldInput[] inputs = DatFolderSlots.ExtraInputs(Root, tools, settings?.DatFolders, dat);
        int overlayCount = inputs.Count(input => input.Overlay is not null);
        int overlayNumber = 0;
        var labeled = new List<(DatWorldInput Input, string Label)>(inputs.Length);
        foreach (DatWorldInput input in inputs)
        {
            if (input.Overlay is string overlay)
            {
                int currentOverlay = ++overlayNumber;
                string label = $"server overlay {currentOverlay}";
                int result = await TimeOptionalAsync(stages, label, () =>
                    RunContentPassAsync(tools, cacheDirectory, input.DatDirectory, ct,
                        new(false, overlay, previousLocal, isRepair, budget.ExportWorkersPerFolder, lowPriority),
                        $"Server overlay {currentOverlay} of {overlayCount}"), Log);
                ct.ThrowIfCancellationRequested();
                if (result != 0)
                {
                    Log($"[wizard] could not refresh patched Local content in {input.Overlay}; the base slot is ready");
                }
                string? overlaySource = isRepair ? null : SourceIdentityFromSlotKey(
                    DatFolderSlots.PreparedSlotKey(tools, input.DatDirectory, overlay));
                labeled.Add((input with { PreparedSourceIdentity = overlaySource }, label));
            }
            else
            {
                string label = settings?.DatFolders?
                    .FirstOrDefault(folder => DatFolderSlots.SamePath(folder.Path, input.DatDirectory))?.Name
                    ?? Path.GetFileName(Path.TrimEndingDirectorySeparator(input.DatDirectory));
                DatWorldInput prepared = isRepair ? input with { PreparedSourceIdentity = null } : input;
                labeled.Add((prepared, label));
            }
        }

        if (labeled.Count <= 1 || budget.MaxParallelFolders <= 1)
        {
            foreach ((DatWorldInput input, string label) in labeled)
            {
                await StageCatalogWorldAsync(installer, baseUri, tools, game, previousGame, cacheDirectory,
                    isRepair, input, catalog, null, Log, ct, stages, label);
            }
            return;
        }

        // Group inputs sharing the same world-source identity (or unknown identity) so two tasks
        // never write to the same WorldSets/<source> or WorldMaps/<source> folder concurrently,
        // while distinct worlds stage in parallel.
        var groups = labeled
            .GroupBy(item => item.Input.PreparedSourceIdentity ?? "__unknown__", StringComparer.Ordinal)
            .ToArray();
        using SemaphoreSlim gate = new(budget.MaxParallelFolders, budget.MaxParallelFolders);
        Task[] tasks = groups.Select(group => Task.Run(async () =>
        {
            await gate.WaitAsync(ct);
            try
            {
                foreach ((DatWorldInput input, string label) in group)
                {
                    List<(DateTime Timestamp, string Line)> buffer = [];
                    object bufferGate = new();
                    void RecordNote(string line)
                    {
                        DateTime now = DateTime.Now;
                        lock (bufferGate)
                        {
                            buffer.Add((now, line));
                        }
                    }
                    try
                    {
                        await StageCatalogWorldAsync(installer, baseUri, tools, game, previousGame,
                            cacheDirectory, isRepair, input, catalog, null, RecordNote, ct, stages, label);
                    }
                    finally
                    {
                        if (buffer.Count > 0)
                        {
                            List<(DateTime Timestamp, string Line)> snapshot;
                            lock (bufferGate)
                            {
                                snapshot = [.. buffer];
                            }
                            LogBufferedBlock($"world components ({label})", snapshot);
                        }
                    }
                }
            }
            finally
            {
                gate.Release();
            }
        }, ct)).ToArray();
        await Task.WhenAll(tasks);
        _ = defaultSource;
    }

    private async Task StageNewDatWorldAsync(string tools, string dat, PlayerLayout.UpdateSettings settings,
        CancellationToken ct, string? overlay = null)
    {
        try
        {
            Uri baseUri = new(settings.BaseUrl, UriKind.Absolute);
            byte[]? recordedKey = settings.TrustKey is null ? null : Convert.FromBase64String(settings.TrustKey);
            byte[] key = ChannelInstaller.TrustedKey(baseUri, recordedKey);
            using HttpClient http = ChannelInstaller.CreateHttpClient();
            ChannelInstaller installer = new(http);
            var catalog = await installer.FetchWorldComponentsAsync(baseUri, settings.Channel, key, ct);
            string game = Path.Combine(Path.GetDirectoryName(tools)!, "game");
            string? prepared = SourceIdentityFromSlotKey(DatFolderSlots.PreparedSlotKey(tools, dat, overlay));
            await StageCatalogWorldAsync(installer, baseUri, tools, game, null, PlayerLayout.CacheDirectory(Root),
                isRepair: false, new(dat, overlay, prepared), catalog, null, Log, ct);
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception)
            || exception is HttpRequestException or FormatException)
        {
            Log($"[wizard] world components unavailable for {dat}. {exception.Message}");
        }
    }

    private static async Task StageCatalogWorldAsync(ChannelInstaller installer, Uri baseUri, string tools,
        string game, string? previousGame, string? cacheDirectory, bool isRepair, DatWorldInput input,
        IReadOnlyList<WorldComponentEntry> catalog, string? offeredSource, Action<string> note,
        CancellationToken ct, SetupStageTimer? stages = null, string? label = null)
    {
        if (catalog.Count == 0 && previousGame is null)
        {
            return;
        }
        string targetLabel = label ?? Path.GetFileName(Path.TrimEndingDirectorySeparator(input.DatDirectory));
        try
        {
            MapSourceIdentityProcess observation = MapSourceIdentityProcess.ForToolsDirectory(tools);
            string source = !isRepair && input.PreparedSourceIdentity is string prepared
                ? prepared
                : await TimeOptionalAsync(stages, $"world source ({targetLabel})",
                    () => observation.ComputeWorldSourceAsync(input.DatDirectory, input.Overlay, ct), note);
            if (offeredSource is not null && source != offeredSource)
            {
                note($"DAT iterations for {input.DatDirectory} changed after the update check.");
                return;
            }
            await StageCatalogComponentsAsync(installer, baseUri, tools, game, previousGame, cacheDirectory,
                isRepair, input, observation, source, catalog, note, ct, stages, targetLabel);
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
        {
            note($"World components unavailable for {input.DatDirectory}. {exception.Message}");
        }
    }

    private static async Task StageCatalogComponentsAsync(ChannelInstaller installer, Uri baseUri, string tools,
        string game, string? previousGame, string? cacheDirectory, bool isRepair, DatWorldInput input,
        MapSourceIdentityProcess observation, string source, IReadOnlyList<WorldComponentEntry> catalog,
        Action<string> note, CancellationToken ct, SetupStageTimer? stages = null, string? label = null)
    {
        string targetLabel = label ?? source;
        WorldComponentEntry? worldSet = catalog.SingleOrDefault(entry =>
            entry.Kind == "world-set" && entry.SourceIdentity == source);
        bool worldSetReady = false;
        try
        {
            if (worldSet is not null)
            {
                await TimeOptionalAsync(stages, $"world set ({targetLabel})",
                    () => installer.StageWorldSetAsync(baseUri, worldSet, game, previousGame, ct), note);
                worldSetReady = true;
                note($"World set ready for DAT iterations {source}.");
            }
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
        {
            note($"World set unavailable for DAT iterations {source}. {exception.Message}");
        }
        if (!worldSetReady && previousGame is not null)
        {
            try
            {
                await TimeOptionalAsync(stages, $"retain world set ({targetLabel})",
                    () => installer.RetainWorldSetAsync(baseUri, source, game, previousGame, ct), note);
            }
            catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
            {
                note($"Could not retain the world set for DAT iterations {source}. {exception.Message}");
            }
        }

        WorldComponentEntry? map = catalog.SingleOrDefault(entry =>
            entry.Kind == "world-map" && entry.SourceIdentity == source);
        if (map is null && previousGame is null)
        {
            return;
        }
        MapPackProcessValidator validator = new(ResolvePython(tools), Path.Combine(tools, "map", "map_pack.py"));
        Task<(string Terrain, string Control)>? terrainObservation = null;
        Task<(string Terrain, string Control)> ObserveTerrain() =>
            terrainObservation ??= TimeOptionalAsync(stages, $"map terrain ({targetLabel})",
                () => cacheDirectory is null
                    ? observation.ComputeMapTerrainAsync(input.DatDirectory, input.Overlay, ct)
                    : MapTerrainIdentityCache.GetOrComputeAsync(
                        tools, game, cacheDirectory, input.DatDirectory, input.Overlay, isRepair,
                        token => observation.ComputeMapTerrainAsync(input.DatDirectory, input.Overlay, token),
                        note, ct), note);
        try
        {
            if (map is not null)
            {
                var terrain = await ObserveTerrain();
                await TimeOptionalAsync(stages, $"world map ({targetLabel})",
                    () => installer.StageWorldMapAsync(baseUri, map, game, previousGame, terrain, validator, ct), note);
                note($"Map pack ready for DAT iterations {source}.");
                return;
            }
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
        {
            note($"Map pack unavailable for DAT iterations {source}. {exception.Message}");
        }
        if (previousGame is not null && ChannelInstaller.HasInstalledWorldMap(game, previousGame, source))
        {
            try
            {
                var terrain = await ObserveTerrain();
                await TimeOptionalAsync(stages, $"retain world map ({targetLabel})",
                    () => installer.RetainWorldMapAsync(baseUri, game, previousGame, source,
                        () => Task.FromResult(terrain), validator, ct), note);
            }
            catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
            {
                note($"Could not retain the map pack for DAT iterations {source}. {exception.Message}");
            }
        }
    }

    // ---- world map (ADR 0026) inside the version's game folder ----

    private async Task<(IReadOnlyList<WorldComponentEntry> Catalog, Exception? Error)> FetchWorldComponentsSafeAsync(
        ChannelInstaller installer, ReleasePlan plan, byte[] publicKey, SetupStageTimer stages, CancellationToken ct)
    {
        try
        {
            IReadOnlyList<WorldComponentEntry> catalog = await stages.TimeAsync("fetch world components", () =>
                installer.FetchWorldComponentsAsync(plan.BaseUri, plan.Pointer.Channel, publicKey, ct),
                line => Dispatcher.Invoke(() => Log(line)));
            return (catalog, null);
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
        {
            return ([], exception);
        }
    }

    private async Task<(string?, IReadOnlyList<WorldComponentEntry>)> StageWorldSetAsync(
        ChannelInstaller installer, ReleasePlan plan, byte[] publicKey,
        string toolsDirectory, string? overlay, string gameDirectory, string? previousGameDirectory,
        SetupStageTimer stages, CancellationToken ct,
        string? preparedSource = null,
        Task<(IReadOnlyList<WorldComponentEntry> Catalog, Exception? Error)>? prefetchedCatalog = null)
    {
        string? identity = null;
        IReadOnlyList<WorldComponentEntry> catalog = [];
        try
        {
            MapSourceIdentityProcess observation = MapSourceIdentityProcess.ForToolsDirectory(toolsDirectory);
            identity = preparedSource ?? await stages.TimeAsync("default world source identity", () =>
                observation.ComputeWorldSourceAsync(DatBox.Text, overlay, ct), Log);
            if (prefetchedCatalog is not null)
            {
                (IReadOnlyList<WorldComponentEntry> prefetched, Exception? fetchError) = await prefetchedCatalog;
                if (fetchError is not null)
                {
                    throw fetchError;
                }
                catalog = prefetched;
            }
            else
            {
                catalog = await stages.TimeAsync("fetch world components", () =>
                    installer.FetchWorldComponentsAsync(plan.BaseUri, plan.Pointer.Channel, publicKey, ct), Log);
            }
            WorldComponentEntry? match = catalog.SingleOrDefault(
                entry => entry.Kind == "world-set" && entry.SourceIdentity == identity);
            if (match is not null)
            {
                await stages.TimeAsync("default world set", async () =>
                {
                    Log($"[wizard] world set: verifying files for DAT iterations {identity}");
                    await installer.StageWorldSetAsync(plan.BaseUri, match, gameDirectory, previousGameDirectory, ct);
                    Log($"[wizard] world set: ready for DAT iterations {identity}");
                }, Log);
                return (identity, catalog);
            }
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
        {
            Log($"[wizard] world set update unavailable: {exception.Message}");
        }
        try
        {
            if (identity is not null && await stages.TimeAsync("retain default world set", () =>
                installer.RetainWorldSetAsync(plan.BaseUri, identity, gameDirectory, previousGameDirectory, ct), Log))
            {
                Log($"[wizard] world set: kept compatible set for DAT iterations {identity}");
                return (identity, catalog);
            }
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
        {
            Log($"[wizard] could not keep the previous world set: {exception.Message}");
        }
        Log("[wizard] no compatible world set available; using locally built world data");
        return (identity, catalog);
    }

    private async Task StageMapAsync(string toolsDir, string gameDir, string? previousGame,
        ReleasePlan plan, ChannelInstaller installer, string? source,
        IReadOnlyList<WorldComponentEntry> catalog, string? overlay, string cacheDirectory,
        MapSourceIdentityCache.InputSnapshot? mapInputs, SetupStageTimer? stages,
        CancellationToken cancellationToken,
        int? missingLandblocks = null, string? inputFingerprint = null, bool isRepair = false)
    {
        void WriteMapLog(string line) => Dispatcher.Invoke(() => Log(line));
        int resolvedMissing = missingLandblocks ?? _runner.MissingLandblocks;
        string? resolvedFingerprint = inputFingerprint ?? _runner.InputFingerprint;

        using CancellationTokenSource bounded =
            CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
        bounded.CancelAfter(MapStageTimeout);
        try
        {
            string validatorScript = Path.Combine(toolsDir, "map", "map_pack.py");
            MapPackProcessValidator validator = new(ResolvePython(toolsDir), validatorScript);
            bool useChannel = MapArtifactSelector.CanUseReleaseManifestFallback(_opts, AppContext.BaseDirectory);
            if (useChannel)
            {
                Task<(string Terrain, string Control)>? terrainObservation = null;
                Task<(string Terrain, string Control)> ObserveTerrain() =>
                    terrainObservation ??= TimeOptionalAsync(stages, "default map terrain identity",
                        () => MapTerrainIdentityCache.GetOrComputeAsync(
                            toolsDir, gameDir, cacheDirectory, DatBox.Text, overlay, isRepair,
                            token => MapSourceIdentityProcess.ForToolsDirectory(toolsDir)
                                .ComputeMapTerrainAsync(DatBox.Text, overlay, token),
                            WriteMapLog, bounded.Token), WriteMapLog);
                WorldComponentEntry? match = catalog.SingleOrDefault(
                    entry => entry.Kind == "world-map" && entry.SourceIdentity == source);
                if (match is not null)
                {
                    try
                    {
                        var terrain = await ObserveTerrain();
                        await TimeOptionalAsync(stages, "default server map pack", () =>
                            installer.StageWorldMapAsync(plan.BaseUri, match, gameDir, previousGame,
                                terrain, validator, bounded.Token), WriteMapLog);
                        WriteMapLog($"[wizard] map: server pack ready for DAT iterations {source}");
                        return;
                    }
                    catch (Exception error) when (ChannelInstaller.IsWorldComponentFailure(error))
                    {
                        WriteMapLog($"[wizard] map: server pack update unavailable: {error.Message}");
                    }
                }
                if (source is not null && ChannelInstaller.HasInstalledWorldMap(gameDir, previousGame, source))
                {
                    try
                    {
                        var terrain = await ObserveTerrain();
                        if (await TimeOptionalAsync(stages, "retain default server map pack", () =>
                            installer.RetainWorldMapAsync(plan.BaseUri, gameDir, previousGame,
                                source, () => Task.FromResult(terrain), validator, bounded.Token), WriteMapLog))
                        {
                            WriteMapLog($"[wizard] map: kept the installed pack for DAT iterations {source}");
                            return;
                        }
                    }
                    catch (Exception error) when (ChannelInstaller.IsWorldComponentFailure(error))
                    {
                        WriteMapLog($"[wizard] map: could not keep the previous server pack: {error.Message}");
                    }
                }
                // Sparse DATs can still report the retail iteration. Above, a matching
                // world map was checked against terrain before bypassing the release map.
                if (source != ChannelInstaller.RetailWorldSource || resolvedMissing != 0)
                {
                    WriteMapLog("[wizard] map: no matching pack available for this world; setup can continue");
                    return;
                }
            }
            if (source is null)
            {
                throw new InvalidDataException("map setup could not identify the installed DATs");
            }
            if (source != ChannelInstaller.RetailWorldSource)
            {
                gameDir = ChannelInstaller.WorldMapRoot(gameDir, source);
                Directory.CreateDirectory(gameDir);
            }
            using HttpClient http = new() { Timeout = Timeout.InfiniteTimeSpan };
            MapArtifactActivator activator = new(
                validator, InstalledRuntimeActivation.Instance);
            bool recovered = await activator.RecoverInterruptedAsync(gameDir, bounded.Token);
            if (recovered)
            {
                WriteMapLog("[wizard] map: recovered an interrupted activation transaction");
            }
            // The release names the world map it was published with; explicit map options
            // (development, offline installs) still take precedence.
            StartOptions mapOptions = useChannel
                ? new StartOptions { MapManifestPathOrUrl = plan.Release.MapManifest } : _opts;
            IMapSourceIdentityProvider sourceProvider = MapSourceIdentityProcess.DeferredForToolsDirectory(toolsDir, overlay);
            if (useChannel && !isRepair && resolvedFingerprint is string fingerprint)
            {
                sourceProvider = new MapSourceIdentityCache(sourceProvider, cacheDirectory, fingerprint, mapInputs, WriteMapLog);
            }
            MapArtifactSetup setup = new(http, sourceProvider, validator);
            setup.Progress += (done, total, label) =>
                WriteMapLog($"[wizard] map: {label} ({done / (1 << 20)}/"
                    + $"{total / (1 << 20)} MB)");
            MapArtifactReady ready = await TimeOptionalAsync(stages, "stage release world map", () =>
                setup.StageConfiguredAsync(
                    mapOptions,
                    AppContext.BaseDirectory,
                    DatBox.Text,
                    gameDir,
                    WriteMapLog,
                    bounded.Token), WriteMapLog);
            WriteMapLog("[wizard] map: activating verified map/runtime pair");
            MapActivationResult activation = await TimeOptionalAsync(stages, "activate release world map", () =>
                activator.ActivateAsync(ready, gameDir, bounded.Token), WriteMapLog);
            string disposition = activation.Changed ? "activated" : "already active";
            WriteMapLog($"[wizard] map: {disposition} at "
                + Path.GetDirectoryName(activation.ActivePackPath));
            if (activation.RecoveredInterruptedTransaction && !recovered)
            {
                WriteMapLog("[wizard] map: recovered an interrupted activation transaction");
            }
            if (activation.RecoveryCleanupPending)
            {
                WriteMapLog(
                    "[wizard] map: activation committed; last-known-good cleanup will retry");
            }
        }
        catch (OperationCanceledException) when (
            !cancellationToken.IsCancellationRequested && bounded.IsCancellationRequested)
        {
            TimeoutException timeout = new(
                $"map staging exceeded {MapStageTimeout.TotalHours:N0} hours");
            WriteMapLog($"[wizard] map failed: {timeout.Message}");
            throw timeout;
        }
        catch (Exception exception)
        {
            WriteMapLog($"[wizard] map failed: {exception.Message}");
            throw;
        }
    }

    private static Task<T> TimeOptionalAsync<T>(SetupStageTimer? stages, string stage,
        Func<Task<T>> action, Action<string> log) =>
        stages is null ? action() : stages.TimeAsync(stage, action, log);

    private static Task TimeOptionalAsync(SetupStageTimer? stages, string stage,
        Func<Task> action, Action<string> log) =>
        stages is null ? action() : stages.TimeAsync(stage, action, log);
}
