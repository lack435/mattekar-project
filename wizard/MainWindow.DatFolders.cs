using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;

namespace ACSetupWizard;

public partial class MainWindow
{
    private int _datFoldersReturn = WelcomeStep;

    private void OnDatFolders(object sender, RoutedEventArgs e)
    {
        _datFoldersReturn = _step;
        ShowDatFolders();
    }

    internal void ShowDatFolders(string? note = null, string? selected = null)
    {
        var settings = PlayerLayout.ReadUpdateSettings(Root);
        DatFolderList.ItemsSource = settings?.DatFolders ?? (settings?.DatDirectory is string legacy
            ? [new(PlayerDatFolders.LegacyId, "Existing DAT folder", legacy)] : []);
        DatFolderList.SelectedItem = (DatFolderList.ItemsSource as IReadOnlyList<PlayerDatFolder>)?
            .FirstOrDefault(folder => folder.Id == selected);
        string? current = PlayerLayout.CurrentVersion(Root);
        AddDatFolderBtn.IsEnabled = current is not null && SupportsDatSlots(ToolsForVersion(Root, current));
        DatFolderNote.Text = note ?? (AddDatFolderBtn.IsEnabled ? "" : "Update Mattekar before adding another folder.");
        OnDatFolderSelected();
        Show(DatFoldersStep);
    }

    private void OnDatFolderSelection(object sender, SelectionChangedEventArgs e) => OnDatFolderSelected();

    private void OnDatFolderSelected()
    {
        if (RenameDatFolderBtn is null || RemoveDatFolderBtn is null || PrepareDatFolderBtn is null)
        {
            return;
        }
        var folder = DatFolderList.SelectedItem as PlayerDatFolder;
        DatFolderName.Text = folder?.Name ?? "";
        IReadOnlyList<PlayerDatFolder>? folders = PlayerLayout.ReadUpdateSettings(Root)?.DatFolders;
        bool saved = folder is not null && folders is not null;
        RenameDatFolderBtn.IsEnabled = saved;
        RemoveDatFolderBtn.IsEnabled = saved && folder!.Id != PlayerDatFolders.RetailId &&
            (folder.Id != PlayerDatFolders.LegacyId ||
             PlayerDatFolders.Default(folders)?.Id == PlayerDatFolders.RetailId);
        string? tools = PreparedTools();
        PrepareDatFolderBtn.IsEnabled = saved && tools is not null;
        // #7784: a folder whose DAT files changed since Setup prepared it says so, beside its action.
        bool stale = saved && tools is not null && DatFolderSlots.PreparedBaseKey(tools, folder!.Path) is null;
        if (stale && DatFolderNote.Text.Length == 0)
        {
            DatFolderNote.Text = StaleFolderNote;
        }
        else if (!stale && DatFolderNote.Text == StaleFolderNote)
        {
            DatFolderNote.Text = "";
        }
    }

    private const string StaleFolderNote =
        "This folder's game files changed since Setup prepared them. Choose Prepare now.";

    /// <summary>The current version's tools when it keeps per-folder slots and has prepared them.</summary>
    private string? PreparedTools()
    {
        string? current = PlayerLayout.CurrentVersion(Root);
        string? tools = current is null ? null : ToolsForVersion(Root, current);
        return tools is not null && SupportsDatSlots(tools) && DatFolderSlots.IsPrepared(tools) ? tools : null;
    }

    private void OnRenameDatFolder(object sender, RoutedEventArgs e) => EditDatFolder(remove: false);

    private void OnRemoveDatFolder(object sender, RoutedEventArgs e) => EditDatFolder(remove: true);

    private void EditDatFolder(bool remove)
    {
        if (DatFolderList.SelectedItem is not PlayerDatFolder selected)
        {
            return;
        }
        string name = DatFolderName.Text.Trim();
        if (!remove && name.Length == 0)
        {
            DatFolderNote.Text = "Enter a name for the folder.";
            return;
        }
        try
        {
            PreparedUpdate.Clear(Root);
            BackgroundEnvironment.SignalHardStop(Root);
            using FileStream rootLock = PlayerLayout.Lock(Root);
            var settings = ReadDatSettings();
            if (settings.DatFolders is not { } folders || !folders.Any(folder => folder.Id == selected.Id))
            {
                ShowDatFolders("This folder has already been removed.");
                return;
            }
            if (remove && PlayerDatFolders.Default(folders)?.Id == selected.Id)
            {
                DatFolderNote.Text = "Keep a default game data folder.";
                return;
            }
            PlayerDatFolder[] updated = remove
                ? folders.Where(folder => folder.Id != selected.Id).ToArray()
                : folders.Select(folder => folder.Id == selected.Id ? folder with { Name = name } : folder).ToArray();
            PlayerLayout.WriteUpdateSettings(Root, settings with { DatFolders = updated });
            PreparedUpdate.Clear(Root);
            BackgroundEnvironment.SignalHardStop(Root);
            ShowDatFolders(remove ? "Folder removed. Any server using it needs another folder." : "Folder renamed.",
                remove ? null : selected.Id);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            DatFolderNote.Text = error.Message;
        }
    }

    private async void OnAddDatFolder(object sender, RoutedEventArgs e)
    {
        var dialog = new Microsoft.Win32.OpenFolderDialog { Title = "Choose a folder with DAT files" };
        if (dialog.ShowDialog(this) != true)
        {
            return;
        }
        string path = dialog.FolderName;
        if (AddedFolderProblem(path) is string error)
        {
            DatFolderNote.Text = error;
            return;
        }
        _running = true;
        using CancellationTokenSource cancel = new();
        _cts = cancel;
        string? selected = null;
        string note;
        string heading = RunHeading.Text;
        string intro = RunIntro.Text;
        try
        {
            PreparedUpdate.Clear(Root);
            BackgroundEnvironment.SignalHardStop(Root);
            using FileStream rootLock = PlayerLayout.Lock(Root);
            OpenRunLog(Root);
            RunHeading.Text = "Preparing game data";
            RunIntro.Text = "Mattekar is preparing content from the DAT folder you chose.";
            Show(RunStep);
            PhaseText.Text = "Checking your game files";
            Bar.Value = 0;
            EtaText.Text = "";
            string? copied = await CopyCompanionDatsAsync(path, cancel.Token);
            selected = await AddDatFolderAsync(path, cancel.Token);
            note = ReadyNote(copied);
        }
        catch (OperationCanceledException)
        {
            note = "Adding the folder was cancelled.";
        }
        catch (Exception exception)
        {
            Log($"[wizard] DAT folder: {exception.Message}");
            note = exception.Message;
        }
        finally
        {
            _tick?.Stop();
            _runLog?.Dispose();
            _runLog = null;
            _cts = null;
            _running = false;
            _processing = false;
            RunHeading.Text = heading;
            RunIntro.Text = intro;
        }
        ShowDatFolders(note, selected);
    }

    internal static string ReadyNote(string? copied) =>
        (copied is null ? "" : copied + " ") + "Folder ready. Choose it for a server in My servers.";

    /// <summary>The player's normal game folders, best first: the retail one, the default, the usual install.</summary>
    private string?[] NormalDatFolders()
    {
        var settings = PlayerLayout.ReadUpdateSettings(Root);
        return [settings?.DatFolders?.FirstOrDefault(folder => folder.Id == PlayerDatFolders.RetailId)?.Path,
            settings?.DatDirectory, DefaultDatDir];
    }

    /// <summary>Why a folder cannot be added, or null. A server's folder may leave out the files that
    /// <see cref="DatCompanions"/> takes from the player's normal one.</summary>
    internal string? AddedFolderProblem(string path)
    {
        string[] missing = Directory.Exists(path) ? DatCompanions.Missing(path) : [];
        return missing.Length == 0 ? ValidateDat(path)
            : DatCompanions.Source(NormalDatFolders(), path, missing) is null ? DatCompanions.NoSource(missing) : null;
    }

    /// <summary>Completes a server's folder from the player's normal one; returns the line that says so.</summary>
    internal async Task<string?> CopyCompanionDatsAsync(string path, CancellationToken ct)
    {
        string[] missing = DatCompanions.Missing(path);
        if (missing.Length == 0)
        {
            return null;
        }
        string source = DatCompanions.Source(NormalDatFolders(), path, missing)
            ?? throw new InvalidDataException(DatCompanions.NoSource(missing));
        await Task.Run(() => DatCompanions.Copy(source, path, missing, ct), ct);
        string copied = DatCompanions.Copied(missing);
        Log($"[wizard] {copied} ({source} -> {path})");
        RunIntro.Text += " " + copied;
        return copied;
    }

    private async Task<string> AddDatFolderAsync(string path, CancellationToken ct)
    {
        var settings = ReadDatSettings();
        string current = PlayerLayout.CurrentVersion(Root)
            ?? throw new InvalidDataException("Install Mattekar before adding a DAT folder.");
        string tools = ToolsForVersion(Root, current);
        if (!SupportsDatSlots(tools))
        {
            throw new InvalidDataException("Update Mattekar before adding another folder.");
        }
        var identity = MapSourceIdentityProcess.ForToolsDirectory(tools);
        string previous = settings.DatDirectory
            ?? throw new InvalidDataException("Choose a default game data folder in Setup first.");
        IReadOnlyList<PlayerDatFolder> folders = settings.DatFolders ??
            PlayerDatFolders.RecordDefault(null, previous, await identity.ComputeWorldSourceAsync(previous, null, ct));
        if (folders.Any(folder => DatFolderSlots.SamePath(folder.Path, path)))
        {
            throw new InvalidDataException("That folder is already configured.");
        }
        string source = await identity.ComputeWorldSourceAsync(path, null, ct);
        bool makeDefault = folders.All(folder => folder.Id != PlayerDatFolders.RetailId)
            && source == PlayerDatFolders.RetailWorldSource;
        string cache = PlayerLayout.CacheDirectory(Root);
        DiskSpace.Require(Root, DiskSpace.InstallAllowanceBytes);
        if (!DatFolderSlots.IsPrepared(tools))
        {
            int code = await PrepareDefaultDatSlotAsync(tools, cache, previous, previous, ct);
            RequireDatSlot(code, ct);
            var previousDefault = PlayerDatFolders.Default(folders);
            if (previousDefault is not null && _runner.SourceSlotKey is string baseKey)
            {
                var overlays = DatFolderSlots.ServerOverlays(Root, baseKey, previousDefault.Id, previousDefault.Id);
                for (int index = 0; index < overlays.Count; index++)
                {
                    code = await RunContentPassAsync(tools, cache, previous, ct, new(false, overlays[index]),
                        $"Server overlay {index + 1} of {overlays.Count}");
                    RequireDatSlot(code, ct);
                }
            }
        }
        await PrepareFolderContentAsync(tools, cache, path, settings, makeDefault, ct);
        if (makeDefault)
        {
            // A failed final settings write must leave any newly explicit legacy assignments usable.
            if (settings.DatFolders is null)
            {
                PlayerLayout.WriteUpdateSettings(Root, settings with { DatFolders = folders });
            }
            PreserveLegacyAssignments(Root);
        }
        string id = makeDefault ? PlayerDatFolders.RetailId : Guid.NewGuid().ToString("N");
        string name = makeDefault ? "Retail" : new DirectoryInfo(path).Name;
        PlayerLayout.WriteUpdateSettings(Root, settings with { DatFolders = [.. folders, new(id, name, path)] });
        return id;
    }

    /// <summary>Prepare one folder's Local slot, then stage its world and maps. A slot is registered only
    /// once its activation committed, so a failure leaves the other slots and the install as they were.</summary>
    private async Task PrepareFolderContentAsync(string tools, string cache, string path,
        PlayerLayout.UpdateSettings settings, bool makeDefault, CancellationToken ct)
    {
        int result = await RunContentPassAsync(tools, cache, path, ct, new(makeDefault));
        RequireDatSlot(result, ct);
        await StageNewDatWorldAsync(tools, path, settings, ct);
        await StageLocalWorldMapsAsync(tools, Path.Combine(Path.GetDirectoryName(tools)!, "game"), cache, ct);
    }

    /// <summary>#7784: prepare a saved folder again after its DAT files changed (a server's patch, say).
    /// The folder's assignment and the other folders' slots are kept; on success the done page offers Play now.
    /// A change of timestamps alone is confirmed by hashing and rebuilds nothing.</summary>
    private async void OnPrepareDatFolder(object sender, RoutedEventArgs e)
    {
        if (DatFolderList.SelectedItem is not PlayerDatFolder folder || PreparedTools() is not string tools)
        {
            return;
        }
        if (ValidateDat(folder.Path) is string invalid)
        {
            DatFolderNote.Text = invalid;
            return;
        }
        // The stamp check runs inside the running lifetime too, so closing Setup stops it (and waits for it)
        // before its root lock is released, rather than leaving it to publish sources.json unguarded.
        _running = true;
        using CancellationTokenSource cancel = new();
        _cts = cancel;
        string? note = null;
        bool unchanged = false;
        string heading = RunHeading.Text;
        string intro = RunIntro.Text;
        try
        {
            if (DatFolderSlots.PreparedBaseKey(tools, folder.Path) is null)
            {
                DatFolderNote.Text = "Checking the folder's game files...";
                PrepareDatFolderBtn.IsEnabled = false;
                await PackRunner.RefreshDatStampsAsync(Path.Combine(Path.GetDirectoryName(tools)!, "setup"),
                    folder.Path, cancel.Token);
            }
            unchanged = DatFolderSlots.PreparedBaseKey(tools, folder.Path) is not null;
            if (!unchanged)
            {
                await PrepareChangedFolderAsync(tools, folder, cancel.Token);
            }
        }
        catch (OperationCanceledException)
        {
            note = "Preparing the folder was cancelled. Choose Prepare now to finish preparing it.";
        }
        catch (Exception exception)
        {
            Log($"[wizard] DAT folder: {exception.Message}");
            note = exception.Message;
        }
        finally
        {
            _tick?.Stop();
            _runLog?.Dispose();
            _runLog = null;
            _cts = null;
            _running = false;
            _processing = false;
            RunHeading.Text = heading;
            RunIntro.Text = intro;
        }
        if (note is null && _opts.PrepareDatFolder is not null)
        {
            // The lobby's handoff (#8020): back to the waiting game, which plays the folder's new content.
            Log($"[wizard] {folder.Name} prepared for the lobby");
            EndLobbyPrepare(LobbyPrepared);
            return;
        }
        if (note is null)
        {
            ShowPreparedFolder(folder, unchanged
                ? "Its game files are unchanged, so nothing needed rebuilding."
                : "Setup prepared content from its changed game files.");
            return;
        }
        ShowDatFolders(note, folder.Id);
    }

    /// <summary>--prepare-dat-folder exit codes: prepared, closed without it prepared, no saved folder there.</summary>
    internal const int LobbyPrepared = 0;
    internal const int LobbyNotPrepared = 1;
    internal const int LobbyNoSuchFolder = 2;

    private int _lobbyPrepareExit = LobbyNotPrepared;

    /// <summary>How a lobby handoff ends Setup; tests replace it to keep their process.</summary>
    internal Action<int> ExitLobbyPrepare = code => Application.Current.Shutdown(code);

    /// <summary>#8020: the lobby's Prepare now. Select the saved folder at the path the game named and prepare
    /// it at once; a failure or cancel leaves the player on Game data folders with the note.</summary>
    internal void BeginLobbyPrepare()
    {
        string path = _opts.PrepareDatFolder!;
        PlayerDatFolder? folder = (DatFolderList.ItemsSource as IReadOnlyList<PlayerDatFolder>)?
            .FirstOrDefault(saved => DatFolderSlots.SamePath(saved.Path, path));
        if (folder is null)
        {
            _lobbyPrepareExit = LobbyNoSuchFolder;
            DatFolderNote.Text = $"Setup has no saved game data folder at {path}. Add it here, then return to Mattekar.";
            return;
        }
        DatFolderList.SelectedItem = folder;
        if (PreparedTools() is null)
        {
            DatFolderNote.Text = "Update Mattekar before preparing this folder.";
            return;
        }
        OnPrepareDatFolder(this, new RoutedEventArgs());
    }

    private void EndLobbyPrepare(int code)
    {
        _lobbyPrepareExit = code;
        ExitLobbyPrepare(code);
    }

    protected override void OnClosed(EventArgs e)
    {
        base.OnClosed(e);
        _closed?.TrySetResult();
        if (_opts.PrepareDatFolder is not null)
        {
            ExitLobbyPrepare(_lobbyPrepareExit);
        }
    }

    private async Task PrepareChangedFolderAsync(string tools, PlayerDatFolder folder, CancellationToken cancellationToken)
    {
        using FileStream rootLock = PlayerLayout.Lock(Root);
        OpenRunLog(Root);
        RunHeading.Text = "Preparing game data";
        RunIntro.Text = $"Mattekar is preparing content from the changed files in {folder.Name}.";
        Show(RunStep);
        PhaseText.Text = "Checking your game files";
        Bar.Value = 0;
        EtaText.Text = "";
        var settings = ReadDatSettings();
        if (settings.DatFolders?.FirstOrDefault(saved => saved.Id == folder.Id) is not { } current)
        {
            throw new InvalidDataException("This folder has been removed.");
        }
        DiskSpace.Require(Root, DiskSpace.InstallAllowanceBytes);
        bool makeDefault = PlayerDatFolders.Default(settings.DatFolders)?.Id == current.Id;
        await PrepareFolderContentAsync(tools, PlayerLayout.CacheDirectory(Root), current.Path, settings,
            makeDefault, cancellationToken);
        WaitingFolders.Ready(Root, PlayerLayout.CurrentVersion(Root)!, current.Path);
    }

    /// <summary>Back to Play: the done page with Play now, which starts Mattekar's front door.</summary>
    private void ShowPreparedFolder(PlayerDatFolder folder, string detail)
    {
        FinishRun(0);
        DoneTitle.Text = "Ready to play";
        DoneText.Text = $"{folder.Name} is ready. {detail} Play now starts Mattekar; a server using this folder "
                      + "now plays with its new files.";
        DoneNote.Text = "If Mattekar is still open, close it first so it loads the new content.";
    }

    private PlayerLayout.UpdateSettings ReadDatSettings() => PlayerLayout.ReadUpdateSettings(Root)
        ?? throw new InvalidDataException("This install has no readable settings. Repair it in Mattekar Setup.");

    private static string ToolsForVersion(string root, string version) =>
        Path.Combine(PlayerLayout.VersionDirectory(root, version), "tools");

    private static bool SupportsDatSlots(string tools) =>
        File.Exists(Path.Combine(tools, "rendition", "dat_source_v1.py"));

    /// <summary>How long a pass waits for a closed game that is still exiting (#9473).</summary>
    internal TimeSpan ClosingGameLimit { get; init; } = TimeSpan.FromSeconds(60);

    // The content can be taken again between two passes (another game starting); not for ever.
    private const int MaximumPassAttempts = 4;

    private TaskCompletionSource<bool>? _forceCloseChoice;   // open while the closing-game page asks; true = force

    /// <summary>One processor pass. A game that holds the content stops it before it changes anything: once
    /// that game has gone the pass runs again, and a game that stays is a GameRunningException.</summary>
    private async Task<int> RunContentPassAsync(string tools, string cache, string dat, CancellationToken ct,
        DatSlotRequest? slot = null, string? passLabel = null, bool includesMap = false)
    {
        bool? incompleteAccepted = null;   // the player answers once, however often the pass runs
        bool ConfirmOnce(int missing) => incompleteAccepted ??= ConfirmIncompleteDats(missing);
        for (int attempt = 1; ; attempt++)
        {
            Dispatcher.Invoke(() => BeginProcessing(passLabel, includesMap, slot));
            int code = await _runner.RunInPlaceAsync(ResolvePython(tools), tools, dat, cache, ct,
                Headless ? null : ConfirmOnce, slot);
            if (code is 0 or -1 || _runner.InstallInUse is not string heldLock)
            {
                return code;
            }
            await WaitForGameAsync(heldLock, RunningGame.ProgramFor(tools), ct);
            if (attempt == MaximumPassAttempts)
            {
                throw new GameRunningException(RunningGame.StillClosing);
            }
            Dispatcher.Invoke(() => Log("[wizard] Mattekar has closed; going on"));
        }
    }

    /// <summary>Return once no game holds the lock. One that has not finished closing after ClosingGameLimit
    /// is the player's choice: another wait, or a forced close.</summary>
    private async Task WaitForGameAsync(string heldLock, string gameProgram, CancellationToken ct)
    {
        while (true)
        {
            Dispatcher.Invoke(ShowWaitingForGame);
            InstallLockState state = await RunningGame.WaitAsync(heldLock, ClosingGameLimit, ct);
            if (state == InstallLockState.Closing && !Headless)
            {
                (state, bool force) = await AskAboutClosingGameAsync(heldLock, ct);
                if (state == InstallLockState.Closing && !force)
                {
                    continue;
                }
                if (state == InstallLockState.Closing)
                {
                    Dispatcher.Invoke(() => PhaseText.Text = "Closing Mattekar");
                    state = await Task.Run(() => RunningGame.ForceCloseAsync(heldLock, gameProgram,
                        line => Dispatcher.Invoke(() => Log($"[wizard] {line}")), ct), ct);
                    if (state == InstallLockState.Closing)
                    {
                        throw new GameRunningException(RunningGame.CouldNotClose);
                    }
                }
            }
            if (state == InstallLockState.Free)
            {
                return;
            }
            throw new GameRunningException(
                state == InstallLockState.Open ? RunningGame.StillOpen : RunningGame.StillClosing);
        }
    }

    /// <summary>Show the choice until the player makes it, or until the game goes or shows a window by
    /// itself (then the state says which).</summary>
    private async Task<(InstallLockState State, bool Force)> AskAboutClosingGameAsync(string heldLock,
        CancellationToken ct)
    {
        TaskCompletionSource<bool> choice = new(TaskCreationOptions.RunContinuationsAsynchronously);
        using CancellationTokenSource watch = CancellationTokenSource.CreateLinkedTokenSource(ct);
        Dispatcher.Invoke(() =>
        {
            Log("[wizard] Mattekar has not finished closing; asking what to do");
            _forceCloseChoice = choice;
            Show(ClosingGameStep);
        });
        try
        {
            Task<InstallLockState> change = RunningGame.WaitAsync(heldLock, TimeSpan.MaxValue, watch.Token);
            if (await Task.WhenAny(choice.Task, change) == change)
            {
                return (await change, false);
            }
            return (InstallLockState.Closing, await choice.Task);
        }
        finally
        {
            watch.Cancel();
            Dispatcher.Invoke(() =>
            {
                _forceCloseChoice = null;
                Show(RunStep);
            });
        }
    }

    private void OnKeepWaiting(object sender, RoutedEventArgs e) => _forceCloseChoice?.TrySetResult(false);

    private void OnForceClose(object sender, RoutedEventArgs e) => _forceCloseChoice?.TrySetResult(true);

    private void RequireDatSlot(int code, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        if (code != 0)
        {
            throw new IOException(_runner.DatError ?? "Setup could not prepare content for that DAT folder.");
        }
    }

    private async Task<int> PrepareDefaultDatSlotAsync(string tools, string cache,
        string dat, string? installedDat, CancellationToken ct, string? passLabel = null,
        bool includesMap = false, SetupStageTimer? stages = null,
        string? previousLocal = null, bool verifyLocal = false, int? exportWorkers = null,
        bool lowPriority = false)
    {
        string? legacy = DatFolderSlots.LegacyOverlay(cache, dat, installedDat);
        if (legacy is not null)
        {
            int legacyCode = await TimeOptionalAsync(stages, "migrate legacy server overlay",
                () => RunContentPassAsync(tools, cache, dat, ct,
                    new(true, legacy, previousLocal, verifyLocal, exportWorkers, lowPriority),
                    "Migrating previous server data"), Log);
            if (legacyCode != 0) return legacyCode;
        }
        int code = await TimeOptionalAsync(stages, "default DAT folder",
            () => RunContentPassAsync(tools, cache, dat, ct,
                new(true, null, previousLocal, verifyLocal, exportWorkers, lowPriority), passLabel, includesMap), Log);
        if (code != 0 || _runner.SourceSlotKey is not string key)
        {
            return code == 0 ? 1 : code;
        }
        DatFolderSlots.ImportLegacyOverlays(cache, dat, installedDat, key);
        return 0;
    }

    private static void PreserveLegacyAssignments(string root)
    {
        string path = Path.Combine(root, "Login", "lobby.json");
        if (!File.Exists(path))
        {
            return;
        }
        if (new FileInfo(path).Length > 1024 * 1024)
        {
            throw new InvalidDataException("The saved server list is too large.");
        }
        JsonNode state = JsonNode.Parse(File.ReadAllText(path))
            ?? throw new InvalidDataException("The saved server list is empty.");
        if (state["servers"] is not JsonArray servers)
        {
            throw new InvalidDataException("The saved server list is unreadable.");
        }
        bool changed = false;
        foreach (JsonObject server in servers.OfType<JsonObject>())
        {
            if (server["dat_folder"] is null)
            {
                server["dat_folder"] = PlayerDatFolders.LegacyId;
                changed = true;
            }
        }
        if (changed)
        {
            PlayerLayout.WriteAtomically(path, System.Text.Encoding.UTF8.GetBytes(state.ToJsonString()));
        }
    }
}
