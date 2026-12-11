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
        if (RenameDatFolderBtn is null || RemoveDatFolderBtn is null)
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
        if (ValidateDat(path) is string error)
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
            using FileStream rootLock = PlayerLayout.Lock(Root);
            OpenRunLog(Root);
            RunHeading.Text = "Preparing game data";
            RunIntro.Text = "Mattekar is preparing content from the DAT folder you chose.";
            Show(RunStep);
            PhaseText.Text = "Checking your game files";
            Bar.Value = 0;
            EtaText.Text = "";
            selected = await AddDatFolderAsync(path, cancel.Token);
            note = "Folder ready. Choose it for a server in My servers.";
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
        RequireFreeSpace(Root, GeneratedAllowanceBytes);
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
        int result = await RunContentPassAsync(tools, cache, path, ct, new(makeDefault));
        RequireDatSlot(result, ct);
        await StageNewDatWorldAsync(tools, path, settings, ct);
        await StageLocalWorldMapsAsync(tools, Path.Combine(Path.GetDirectoryName(tools)!, "game"), cache, ct);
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

    private PlayerLayout.UpdateSettings ReadDatSettings() => PlayerLayout.ReadUpdateSettings(Root)
        ?? throw new InvalidDataException("This install has no readable settings. Repair it in Mattekar Setup.");

    private static string ToolsForVersion(string root, string version) =>
        Path.Combine(PlayerLayout.VersionDirectory(root, version), "tools");

    private static bool SupportsDatSlots(string tools) =>
        File.Exists(Path.Combine(tools, "rendition", "dat_source_v1.py"));

    private Task<int> RunContentPassAsync(string tools, string cache, string dat, CancellationToken ct,
        DatSlotRequest? slot = null, string? passLabel = null, bool includesMap = false)
    {
        Dispatcher.Invoke(() => BeginProcessing(passLabel, includesMap, slot));
        return _runner.RunInPlaceAsync(ResolvePython(tools), tools, dat, cache, ct,
            Headless ? null : ConfirmIncompleteDats, slot);
    }

    private void RequireDatSlot(int code, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        if (code != 0)
        {
            throw new IOException(_runner.DatError ?? "Setup could not prepare content for that DAT folder.");
        }
    }

    private async Task<int> PrepareDefaultDatSlotAsync(string tools, string cache,
        string dat, string? installedDat, CancellationToken ct, string? passLabel = null, bool includesMap = false)
    {
        string? legacy = DatFolderSlots.LegacyOverlay(cache, dat, installedDat);
        if (legacy is not null)
        {
            int legacyCode = await RunContentPassAsync(tools, cache, dat, ct, new(true, legacy),
                "Migrating previous server data");
            if (legacyCode != 0) return legacyCode;
        }
        int code = await RunContentPassAsync(tools, cache, dat, ct, new(true), passLabel, includesMap);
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
