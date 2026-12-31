using System.IO;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using ACSetupWizard;

internal static partial class Program
{
    // Setup's windows lay out against the brand palette and theme. A colour renamed in
    // assets/brand/codex_palette.json, or a style a window names that Theme.xaml lacks, fails here
    // rather than as a broken window in front of a player.
    private static Task SetupScreensLayOut() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        foreach ((string name, Window window) in SetupScreens(root.Path))
        {
            Size size = LayOut(window);
            True(size.Width > 0 && size.Height > 0, $"{name} lays out");
        }
        Contains("SIL Open Font License", CodexDialog.LicenceText(), "the faces' licence");
        Contains("MIT License", CodexDialog.LicenceText(), "Mattekar's licence");

        // A root too long for the release says why and what to do, not "something went wrong".
        MainWindow refused = new(new StartOptions { Root = root.Path });
        Equal(Visibility.Visible, refused.SupportLogsLink.Visibility, "welcome offers support logs");
        refused.FinishRun(2, RootTooLongProblem);
        Equal("Setup cannot install here", refused.DoneTitle.Text, "the refusal's title");
        Equal(RootTooLongProblem, refused.DoneText.Text, "the refusal's text");
        Equal(Visibility.Visible, refused.SaveLogsBtn.Visibility, "refusal offers the support button");
        refused.FinishRun(2);
        Equal("Something went wrong", refused.DoneTitle.Text, "any other failure");
    });

    /// <summary>What setup says for a 113-character root and release 2026.09.28.6 with long paths off.</summary>
    private static string RootTooLongProblem => InstallPathLimit.Problem(
        @"D:\Users\player\Documents\My Games\Asheron's Call community builds\Mattekar test installs\September 2026\Mattekar",
        FsrVersion, [FsrPath], longPathsEnabled: false)!;

    private static Task InstalledSetupOpensAtEveryChoice() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        PlayerLayout.WriteCurrent(root.Path, "test", NewVersion, OldVersion);
        string tools = Path.Combine(PlayerLayout.VersionDirectory(root.Path, NewVersion), "tools", "rendition");
        Directory.CreateDirectory(tools);
        File.WriteAllText(Path.Combine(tools, "dat_source_v1.py"), "");
        PlayerLayout.WriteUpdateSettings(root.Path, new("https://example.test/", "test", true,
            null, null, null, true, [new("retail", "Retail", @"C:\Turbine\Asheron's Call")]));

        // As the front door's --setup starts it (#10469).
        MainWindow window = new(new StartOptions { Root = root.Path });
        Equal(Visibility.Visible, window.StepWelcome.Visibility, "installed Setup opens at its first page");
        Equal(Visibility.Visible, window.ChangeFolderLink.Visibility, "which offers moving the install");
        Equal(Visibility.Visible, window.WelcomeDatFoldersLink.Visibility, "and its game data folders");
        window.ShowDatFolders();
        Equal(Visibility.Visible, window.StepDatFolders.Visibility, "Game data folders opens");
        True(window.AddDatFolderBtn.IsEnabled, "the current version can add folders");
        Equal("retail", (window.DatFolderList.Items[0] as PlayerDatFolder)?.Id, "shows this install's saved DAT folder");
    });

    private static Task TermsReadAsPlainText()
    {
        Equal("Terms\n\n1. Files\n\n- The runtime (a_*.dll, FSR\n  and more), #1",
              CodexDialog.WithoutMarkdown("# Terms\n\n## 1. Files\n\n- **The runtime** (`a_*.dll`, **FSR\n  and more**), #1"),
              "headings, bold and code lose their marks");
        return Task.CompletedTask;
    }

    private static Task DetailsShowTheNewestLines() => OnUiThread(() =>
    {
        MainWindow window = new(new StartOptions());
        window.Show(2);
        window.LogBox.Text = string.Join("\n", Enumerable.Range(1, 400).Select(index => $"line {index}"));
        LayOut(window);
        window.DetailsBtn.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
        LayOut(window);
        True(window.LogBox.ViewportHeight > 0, "the details have a size");
        True(window.LogBox.VerticalOffset + window.LogBox.ViewportHeight >= window.LogBox.ExtentHeight - 1,
             "the details open at the newest lines");
    });

    /// <summary>An install whose retail folder is prepared and whose custom folder changed since; returns the
    /// retail folder's path.</summary>
    private static string SavedFoldersWithAChangedOne(string rootPath)
    {
        PlayerLayout.WriteCurrent(rootPath, "test", NewVersion, OldVersion);
        string version = PlayerLayout.VersionDirectory(rootPath, NewVersion);
        string rendition = Path.Combine(version, "tools", "rendition");
        Directory.CreateDirectory(rendition);
        File.WriteAllText(Path.Combine(rendition, "dat_source_v1.py"), "");
        string retail = GameFolder(rootPath, "retail");
        string custom = GameFolder(rootPath, "custom");
        string local = Path.Combine(version, "game", "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        Directory.CreateDirectory(local);
        object Slot(string path, string key) => new
        {
            dat = path, key, overlay = (string?)null,
            dat_files = Directory.EnumerateFiles(path, "*.dat").Select(file => new FileInfo(file)).ToDictionary(
                file => file.Name, file => new
                {
                    bytes = file.Length,
                    mtime_ns = (((decimal)file.LastWriteTimeUtc.Ticks - DateTime.UnixEpoch.Ticks) * 100).ToString(),
                }),
        };
        File.WriteAllBytes(Path.Combine(local, "sources.json"), System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(
            new { slots = new[] { Slot(retail, "2072-982-994-" + new string('a', 64)),
                                  Slot(custom, "10000-10001-994-" + new string('b', 64)) } }));
        File.WriteAllBytes(Path.Combine(custom, "client_cell_1.dat"), [1, 2]);
        PlayerLayout.WriteUpdateSettings(rootPath, new("https://example.test/", "test", true, null, null, null, true,
            [new("retail", "Retail", retail), new("custom", "Dark Destiny", custom)]));
        return retail;
    }

    // #9771: a server's portal and cell DATs alone are accepted, and the player's normal folder supplies the rest;
    // the server's own copy of either file stays.
    private static Task TwoDatFolderIsCompleted() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        string retail = GameFolder(root.Path, "retail");
        File.WriteAllText(Path.Combine(retail, "client_highres.dat"), "normal highres");
        PlayerLayout.WriteUpdateSettings(root.Path, new("https://example.test/", "test", true,
            null, null, null, true, [new("retail", "Retail", retail)]));
        string Server(string name, params string[] files)
        {
            string folder = Directory.CreateDirectory(Path.Combine(root.Path, name)).FullName;
            foreach (string file in files)
            {
                File.WriteAllText(Path.Combine(folder, file), "server");
            }
            return folder;
        }
        SynchronizationContext.SetSynchronizationContext(
            new System.Windows.Threading.DispatcherSynchronizationContext());   // as the running app has
        MainWindow window = new(new StartOptions { Root = root.Path });

        string classic = Server("classic", "client_portal.dat", "client_cell_1.dat");
        Equal(null, window.AddedFolderProblem(classic), "a two-file folder can be added");
        string? copied = window.CopyCompanionDatsAsync(classic, CancellationToken.None).WaitOnDispatcher();
        Contains("client_highres.dat and client_local_English.dat", copied!, "the player is told what was copied");
        Equal("normal highres", File.ReadAllText(Path.Combine(classic, "client_highres.dat")), "from the normal folder");
        Equal(4, Directory.GetFiles(classic).Length, "the folder is complete, with no partial file left");
        Equal("server", File.ReadAllText(Path.Combine(classic, "client_portal.dat")), "its own files are untouched");

        string partly = Server("partly", "client_portal.dat", "client_cell_1.dat", "client_highres.dat");
        window.CopyCompanionDatsAsync(partly, CancellationToken.None).WaitOnDispatcher();
        Equal("server", File.ReadAllText(Path.Combine(partly, "client_highres.dat")), "the server's own copy wins");
        True(File.Exists(Path.Combine(partly, "client_local_English.dat")), "only the missing file is taken");

        Contains("not an Asheron's Call folder", window.AddedFolderProblem(Server("other", "client_cell_1.dat"))!,
            "a folder without its own portal DAT is still refused");
        string[] missing = DatCompanions.Missing(Server("alone", "client_portal.dat", "client_cell_1.dat"));
        Equal(null, DatCompanions.Source([null, Path.Combine(root.Path, "alone")], Path.Combine(root.Path, "alone"), missing),
            "no other folder has them");
    });

    /// <summary>Runs a window's async work to its end on the UI thread that owns the window.</summary>
    private static T WaitOnDispatcher<T>(this Task<T> work)
    {
        System.Windows.Threading.DispatcherFrame frame = new();
        work.ContinueWith(_ => frame.Continue = false, TaskScheduler.Default);
        System.Windows.Threading.Dispatcher.PushFrame(frame);
        return work.GetAwaiter().GetResult();
    }

    // #7784: a saved folder whose DAT files changed since its slot was prepared offers Prepare now; a current one
    // goes straight back to Play with nothing rebuilt.
    private static Task ChangedDatFolderOffersPrepareNow() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        SavedFoldersWithAChangedOne(root.Path);

        MainWindow window = new(new StartOptions { Root = root.Path });
        window.ShowDatFolders(selected: "custom");
        True(window.PrepareDatFolderBtn.IsEnabled, "a saved folder can be prepared again");
        Contains("Prepare now", window.DatFolderNote.Text, "a changed folder says it needs preparing");
        window.DatFolderList.SelectedItem = window.DatFolderList.Items[0];
        Equal("", window.DatFolderNote.Text, "a current folder carries no such note");

        window.PrepareDatFolderBtn.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
        Equal(Visibility.Visible, window.StepDone.Visibility, "a current folder goes straight back to Play");
        Equal("Play now", window.NextBtn.Content as string, "the done page offers Play now");
        Contains("nothing needed rebuilding", window.DoneText.Text, "and says nothing was rebuilt");
    });

    // #8020: the lobby's Prepare now opens Setup on the saved folder at the game's path and prepares it at once;
    // a current folder ends the handoff with 0 at once, a path no saved folder has ends it with 2 on close.
    private static Task LobbyPrepareHandsBackToTheGame() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        string retail = SavedFoldersWithAChangedOne(root.Path);

        List<int> exits = [];
        MainWindow window = new(new StartOptions { Root = root.Path, PrepareDatFolder = retail + "\\" });
        window.ExitLobbyPrepare = exits.Add;
        window.BeginLobbyPrepare();
        Equal(retail, (window.DatFolderList.SelectedItem as PlayerDatFolder)?.Path, "selects the game's folder");
        Equal("0", string.Join(",", exits), "a current folder hands straight back as prepared");

        exits.Clear();
        MainWindow unknown = new(new StartOptions { Root = root.Path, PrepareDatFolder = Path.Combine(root.Path, "gone") });
        unknown.ExitLobbyPrepare = exits.Add;
        unknown.BeginLobbyPrepare();
        Contains("no saved game data folder", unknown.DatFolderNote.Text, "says no saved folder has that path");
        Equal(0, exits.Count, "and waits for the player");
        unknown.Close();
        Equal("2", string.Join(",", exits), "closing reports no such folder");
    });

    private static Task UpdateProgressFollowsContentPasses() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        MainWindow window = new(new StartOptions { Root = root.Path });
        window.ShowUpdating("2026.12.10.4");

        window.BeginProcessing("Migrating previous server data", slot: new(true, root.Path));
        Contains("about 4 min", window.EtaText.Text, "legacy migration budgets a full export");

        void CompleteSteps()
        {
            string[] steps = ["validate", "base", "export", "place"];
            for (int index = 0; index < steps.Length; index++)
            {
                PackMark mark = new(index + 1, steps.Length, steps[index], "start", 0);
                window.OnMarker(mark);
                if (mark.Step == "export")
                {
                    Contains("Step 3 of 4: reading the game's models and textures", window.PhaseText.Text,
                        "the processor's step stays visible");
                }
                window.OnMarker(mark with { Status = "ok" });
            }
        }

        window.BeginProcessing("Game data folder 2 of 2");
        Contains("about 4 min", window.EtaText.Text, "a DAT folder budgets a full export");
        CompleteSteps();
        True(window.Bar.Value > 0 && window.Bar.Value < window.Bar.Maximum, "one pass leaves work to do");
        Contains("under a minute", window.EtaText.Text, "the estimate stays visible between passes");

        for (int pass = 1; pass <= 2; pass++)
        {
            string label = $"Server overlay {pass} of 2";
            window.BeginProcessing(label, slot: new(false, root.Path));
            Equal(0d, window.Bar.Value, "each server overlay starts a fresh pass");
            Contains("under a minute", window.EtaText.Text, "a warm overlay gets a short estimate");
            CompleteSteps();
            Contains(label, window.PhaseText.Text, "the step identifies its server overlay");
            True(window.Bar.Value < window.Bar.Maximum, "the bar stays below full until Setup succeeds");
            Contains("under a minute", window.EtaText.Text, "the estimate remains through the overlay");
        }

        window.FinishRun(0);
        Equal(window.Bar.Maximum, window.Bar.Value, "Setup success fills the bar");
        Equal("", window.EtaText.Text, "Setup success clears the estimate");
    });

    // Install needs the player's agreement to the terms (#1806), on both install pages.
    private static Task InstallNeedsTheTerms() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        MainWindow window = new(new StartOptions { Root = root.Path });
        False(window.NextBtn.IsEnabled, "Install before agreeing");
        window.AgreeBox.IsChecked = true;
        True(window.NextBtn.IsEnabled, "Install once agreed");
        window.Show(1);
        window.DatBox.Text = root.Path;                  // no .dat files there
        False(window.NextBtn.IsEnabled, "agreed, but no game files");
        window.AgreeBox.IsChecked = false;
        window.FinishRun(0);
        True(window.NextBtn.IsEnabled, "Play now needs no agreement");
    });

    // A finished install offers Play now, with Close beside it (#7495); a failed, refused or
    // stopped run offers only Close.
    private static Task DonePageOffersPlayNowAfterAnInstall() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        MainWindow window = new(new StartOptions { Root = root.Path });
        window.FinishRun(0);
        Equal("Play now", window.NextBtn.Content as string, "the page's action after an install");
        True(window.NextBtn.IsDefault, "Enter plays");
        Equal(Visibility.Visible, window.CloseBtn.Visibility, "Close beside it");
        window.ShowMods();
        Equal(Visibility.Collapsed, window.CloseBtn.Visibility, "the Mods page has its own Close");
        window.Show(3);
        Equal("Play now", window.NextBtn.Content as string, "back from the Mods page");

        foreach ((int code, string? refusal) in new[] { (1, (string?)null), (-1, null), (2, RootTooLongProblem) })
        {
            window.FinishRun(code, refusal);
            Equal("Close", window.NextBtn.Content as string, $"code {code}: no Play now");
            Equal(Visibility.Collapsed, window.CloseBtn.Visibility, $"code {code}: one Close");
              Equal(code == -1 ? Visibility.Collapsed : Visibility.Visible,
                    window.SaveLogsBtn.Visibility, $"code {code}: support button on failure");
        }
    });

    // A game folder with the DATs alone (a copy of the DATs) installs with nothing more to set: player
    // builds run native, with no acclient.exe (#6607).
    private static Task GameFolderWithoutClientInstallsWithoutANote() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        string datsOnly = GameFolder(root.Path, "dats-only");

        MainWindow window = new(new StartOptions { Root = root.Path });
        window.AgreeBox.IsChecked = true;
        window.Show(1);
        window.DatBox.Text = datsOnly;
        True(window.NextBtn.IsEnabled, "a folder without the client installs");
        Equal("Found the game files.", window.DatStatus.Text, "no client note");
        window.FinishRun(0);
        False(window.DoneNote.Text.Contains(PlayerLayout.HostConfigName), "no note on the done page");
    });

    /// <summary>A game folder with setup's four DATs.</summary>
    private static string GameFolder(string parent, string name)
    {
        string folder = Path.Combine(parent, name);
        Directory.CreateDirectory(folder);
        foreach (string file in new[] { "client_portal.dat", "client_cell_1.dat", "client_highres.dat",
                                        "client_local_English.dat" })
        {
            File.WriteAllBytes(Path.Combine(folder, file), [0]);
        }
        return folder;
    }

    /// <summary>`render-screens &lt;dir&gt;`: every setup screen as a PNG (2x), drawn offscreen with no
    /// window shown, for reviewing the look against assets/brand/README.md.</summary>
    private static async Task<int> RenderSetupScreens(string directory)
    {
        await OnUiThread(() =>
        {
            Directory.CreateDirectory(directory);
            using TestDirectory root = new();
            foreach ((string name, Window window) in SetupScreens(root.Path))
            {
                string path = Path.Combine(directory, name + ".png");
                Render(window, path);
                Console.WriteLine(path);
            }
        });
        return 0;
    }

    /// <summary>Every page of the setup window and every dialog, in a representative state.</summary>
    private static IEnumerable<(string Name, Window Window)> SetupScreens(string root)
    {
        MainWindow Page(string? dat = null) => new(new StartOptions { Root = root, DatDir = dat });

        yield return ("01-welcome", Page());
        foreach ((string name, Window window) in FolderScreens(root))
        {
            yield return (name, window);
        }
        MainWindow missing = Page(FindRepoRoot());   // a folder, but no .dat files: the error state
        missing.Show(1);
        yield return ("02-game-files-missing", missing);
        string dats = GameFolder(root, "dats");
        MainWindow custom = Page(dats);
        custom.Show(1);
        yield return ("03-game-files", custom);
        MainWindow betaOnly = Page(dats);
        betaOnly.Show(1);
        betaOnly.HideUnpublishedChannels(new HashSet<string> { "stable" });
        yield return ("03b-game-files-beta-only", betaOnly);

        MainWindow running = Page();
        running.Show(2);
        running.PhaseText.Text = "Step 3 of 5: reading the game's models and textures";
        running.Bar.Value = 42;
        running.EtaText.Text = "Very rough time remaining: about 3 min";
        yield return ("04-installing", running);
        MainWindow details = Page();
        details.Show(2);
        details.PhaseText.Text = "Downloading Mattekar: 905 of 2,081 MB (8,112 of 19,080 files)";
        details.Bar.Value = 43;
        details.DetailsBtn.Content = "Hide details";
        details.LogBox.Visibility = Visibility.Visible;
        details.LogBox.Text = string.Join("\n", Enumerable.Range(1, 12).Select(
            index => $"[wizard] download: {index * 76:N0} of 2,081 MB ({index * 700:N0} of 19,080 files)"));
        yield return ("05-installing-details", details);
        MainWindow worldUpdate = Page();
        worldUpdate.ShowWorldComponentUpdate();
        worldUpdate.OnDownloadProgress(new(820L << 20, 1312L << 20, "220 of 456 files", 62L << 20, 108_974_701));
        yield return ("05b-world-update", worldUpdate);
        MainWindow updating = Page();
        updating.ShowUpdating("2026.10.02.1");
        updating.PhaseText.Text = "Step 4 of 5: installing the content";
        updating.Bar.Value = 71;
        updating.EtaText.Text = "Very rough time remaining: under a minute";
        yield return ("06-updating", updating);

        foreach ((string name, int code) in new[] { ("07-done", 0), ("08-stopped", -1), ("09-failed", 1) })
        {
            MainWindow done = Page();
            done.FinishRun(code);
            yield return (name, done);
        }
        MainWindow refused = Page();
        refused.FinishRun(2, RootTooLongProblem);
        yield return ("09b-root-too-long", refused);

        string installed = Path.Combine(root, "installed");
        Directory.CreateDirectory(installed);
        ModsRoot(installed, ["AcSampleUiMod", "Compass", "OldRadar"],
            "[host] mods: loading AcSampleUiMod",
            "[host] mods: skipped OldRadar: it was cooked by engine 5.7.4; this build is 5.8.3");
        MainWindow mods = new(new StartOptions { Root = installed });
        mods.ShowMods();
        yield return ("07c-mods", mods);

        const string version = "2026.10.02.1";
        string tools = Path.Combine(PlayerLayout.VersionDirectory(installed, version), "tools", "rendition");
        Directory.CreateDirectory(tools);
        File.WriteAllText(Path.Combine(tools, "dat_source_v1.py"), "");
        PlayerLayout.WriteCurrent(installed, "stable", version, null);
        PlayerLayout.WriteUpdateSettings(installed, new PlayerLayout.UpdateSettings(
            "https://example.test/", "stable", true, null, null, null, true,
            [new("retail", "Retail", @"C:\Turbine\Asheron's Call"),
             new("custom", "Example server", @"D:\Games\Example DATs")]));
        MainWindow folders = new(new StartOptions { Root = installed });
        folders.ShowDatFolders(selected: "custom");
        yield return ("07d-game-data-folders", folders);
        string[] taken = ["client_highres.dat", "client_local_English.dat"];
        MainWindow completing = new(new StartOptions { Root = installed });
        completing.Show(2);
        completing.RunHeading.Text = "Preparing game data";
        completing.RunIntro.Text = "Mattekar is preparing content from the DAT folder you chose. "
            + DatCompanions.Copied(taken);
        completing.PhaseText.Text = "Checking your game files";
        yield return ("07e-game-data-folder-completed", completing);
        MainWindow completed = new(new StartOptions { Root = installed });
        completed.ShowDatFolders(MainWindow.ReadyNote(DatCompanions.Copied(taken)), "custom");
        yield return ("07f-game-data-folder-ready", completed);
        MainWindow noSource = new(new StartOptions { Root = installed });
        noSource.ShowDatFolders(DatCompanions.NoSource(taken), "custom");
        yield return ("07g-game-data-folder-no-source", noSource);
        MainWindow updates = new(new StartOptions { Root = installed });
        updates.ShowUpdates();
        yield return ("07h-update-settings", updates);

        yield return ("10-update-prompt", new UpdatePrompt("2026.09.27.1", "2026.10.02.1"));
        BackgroundUpdateNotice bgDownloading = new("2026.12.27.2");
        bgDownloading.ShowDownloading("2026.12.27.2", 42);
        yield return ("10c-bg-notice-downloading", bgDownloading);
        BackgroundUpdateNotice bgPreparing = new("2026.12.27.2");
        bgPreparing.ShowPreparing("2026.12.27.2", 2, 3, 66);
        yield return ("10d-bg-notice-preparing", bgPreparing);
        yield return ("10b-world-update-prompt", MainWindow.WorldComponentUpdatePrompt(WorldComponentSummary.Describe(
        [
            new("world-set", "your \"Dark Destiny\" game files", (long)(1.2 * (1 << 30))),
            new("world-map", "your \"Dark Destiny\" game files", 40L << 20),
            new("world-map", "your \"Retail\" game files as patched by play.example.test:9000", 3L << 20),
        ])));
        yield return ("12-stop-setup", MainWindow.StopDialog(null));
        yield return ("13-game-not-found", MainWindow.GameNotFoundDialog("Folder not found."));
        yield return ("14-update-not-finished", MainWindow.UpdateNotFinishedDialog(
            "2026.10.02.1", "2026.09.27.1", "it did not finish (code 1)."));
        yield return ("14b-update-root-too-long", MainWindow.UpdateNotFinishedDialog(
            "2026.10.02.1", "2026.09.27.1", RootTooLongProblem));
        yield return ("14h-update-disk-full", MainWindow.UpdateNotFinishedDialog(
            "2026.10.02.1", "2026.09.27.1", DiskSpace.Problem("drive C", 12L << 30, (15L << 30) + 1)!));
        yield return ("14g-update-blocked-by-security", MainWindow.UpdateBlockedBySecurityDialog(
            "2026.10.02.1", "2026.09.27.1"));
        yield return ("14c-newer-setup-needed", MainWindow.NewerSetupNeededDialog("2026.09.27.1",
            new NewerSetupNeededException(PlayerRelease.NewerSetupNeeded("2026.10.02.1")).Message));
        yield return ("14f-check-for-updates", MainWindow.CheckRequestedDialog(
            "You have the latest Mattekar (2026.10.02.1)."));
        yield return ("14d-incomplete-dats",new IncompleteDatsPrompt(1));
        yield return ("14e-system-check", new SystemCheckPrompt(OldPascalDriverReport()));
        yield return ("15-terms-and-licences", CodexDialog.TermsAndLicences());
        yield return ("16-uninstall-prompt", new UninstallPrompt(PlayerLayout.DefaultRoot, hasSettings: true));
        yield return ("17-uninstalling", new UninstallProgress());
        yield return ("18-uninstalled", UninstallCommand.ResultDialog(PlayerLayout.DefaultRoot, [], [], settingsKept: true,
            passwordsKept: true));
        yield return ("19-uninstalled-with-leftovers", UninstallCommand.ResultDialog(
            PlayerLayout.DefaultRoot, [Path.Combine(PlayerLayout.DefaultRoot, "versions", "2026.09.29.1", "game", "install.lock")],
            [Path.Combine(PlayerLayout.DefaultRoot, "notes.txt")], settingsKept: false,
            passwordsKept: false));
    }

    /// <summary>Lays a window's content out at the size the window would give it; returns that size.</summary>
    private static Size LayOut(Window window)
    {
        FrameworkElement content = (FrameworkElement)window.Content;
        double width = double.IsNaN(window.Width) ? 640 : window.Width - 16;
        double height = window.SizeToContent == SizeToContent.Height ? double.PositiveInfinity : window.Height - 39;
        content.Measure(new Size(width, height));
        Size size = new(width, double.IsInfinity(height) ? content.DesiredSize.Height : height);
        content.Arrange(new Rect(size));
        content.UpdateLayout();
        return size;
    }

    private static void Render(Window window, string path, double scale = 2)
    {
        Size size = LayOut(window);
        DrawingVisual page = new();
        using (DrawingContext drawing = page.RenderOpen())
        {
            drawing.DrawRectangle(window.Background, null, new Rect(size));
            // The window's own area, not the painted content's bounds (margins stay margins).
            VisualBrush content = new((Visual)window.Content)
            {
                ViewboxUnits = BrushMappingMode.Absolute,
                Viewbox = new Rect(size),
                Stretch = Stretch.None,
            };
            drawing.DrawRectangle(content, null, new Rect(size));
        }
        RenderTargetBitmap bitmap = new((int)(size.Width * scale), (int)(size.Height * scale), 96 * scale,
                                        96 * scale, PixelFormats.Pbgra32);
        bitmap.Render(page);
        PngBitmapEncoder encoder = new();
        encoder.Frames.Add(BitmapFrame.Create(bitmap));
        using FileStream stream = File.Create(path);
        encoder.Save(stream);
    }

    /// <summary>Runs WPF work on a fresh STA thread under setup's own App (its theme resources).</summary>
    private static Task OnUiThread(Action work)
    {
        TaskCompletionSource done = new(TaskCreationOptions.RunContinuationsAsynchronously);
        Thread thread = new(() =>
        {
            try
            {
                if (Application.Current is null)
                {
                    new App().InitializeComponent();
                }
                work();
                done.SetResult();
            }
            catch (Exception exception)
            {
                done.SetException(exception);
            }
        });
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        return done.Task;
    }
}
