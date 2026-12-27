using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;

namespace ACSetupWizard;

/// <summary>
/// The wizard window: a fixed sequence of step panels over one shared nav bar.
/// Setup installs an ADR 0047 player release from a signed channel into
/// %LocalAppData%\Mattekar: download and verify the release into versions\&lt;version&gt;\, run
/// that version's content processor in place, activate its world map, place the Mattekar.exe
/// front door, and write current.json last. All content logic lives in the headless
/// processor; this class validates picker input (for instant feedback -- the processor
/// re-validates authoritatively), renders progress, and launches/cancels the run.
/// </summary>
public partial class MainWindow : Window
{
    private static readonly string[] RequiredDats =
        { "client_portal.dat", "client_cell_1.dat", "client_highres.dat",
          "client_local_English.dat" };
    /// <summary>The retail default install; prefilled everywhere and the basis of Typical mode.</summary>
    private const string DefaultDatDir = @"C:\Turbine\Asheron's Call";
    private static readonly TimeSpan MapStageTimeout = TimeSpan.FromHours(2);
    /// <summary>The welcome page's download line in "You will need" (MainWindow.xaml NeedsList).</summary>
    private const int DownloadNeedIndex = 2;
    /// <summary>The welcome page's disk line, set from DiskSpace.</summary>
    private const int DiskNeedIndex = 1;

    private const int WelcomeStep = 0, DatsStep = 1, RunStep = 2, DoneStep = 3, ModsStep = 4, DatFoldersStep = 5,
        ClosingGameStep = 6, UpdatesStep = 7;

    private readonly StartOptions _opts;
    private readonly string? _fixedRoot;
    private readonly string? _packagedChannel;
    private readonly string _startingChannel;
    private readonly PackRunner _runner = new();
    private const string MapStep = "map";
    private const double MapExpectedSeconds = 25;
    // The saved overlays in the beta update took about 16 seconds each with warm exports.
    private static readonly IReadOnlyDictionary<string, double> OverlayExpectedSeconds =
        new Dictionary<string, double> { ["validate"] = 4, ["base"] = 1, ["export"] = 5, ["place"] = 15 };
    private IReadOnlyDictionary<string, double> _expectedSeconds = PackRunner.CooklessExpectedSeconds;
    private string? _passLabel;
    private bool _includesMap;
    private int _processorSteps = 4;     // the processor's own step count (from its markers)
    private System.Windows.Threading.DispatcherTimer? _tick;   // refreshes the bar while it runs
    private readonly List<StackPanel> _steps = new();
    private int _step;
    private CancellationTokenSource? _cts;
    private bool _running;
    private SetupRunLog? _runLog;
    private int _logLines;               // lines in LogBox since it was last cleared
    private DateTime _phaseStart;
    private PackMark? _current;
    private double _doneSeconds;         // expected-seconds already completed
    private double _totalSeconds;        // sum of expected for all phases in this pass
    private bool _processing;            // the bar follows the processor (else the download)
    private byte[]? _trustKey;           // an update: the loopback key update.json recorded
    private string? _channelChoice;      // Custom: the channel the player picked
    private string? _installRoot;        // the root resolved for the run on the done page
    private UpdateOffer? _updating;      // the launch-time update being installed (else a setup run)
    private StreamWriter? _checkLog;     // update-check.log while a launch-time check runs
    private string? _refusal;            // why the last run could not install here, for the player
    private bool _gameRunning;           // _refusal is a game that has to close first
    private bool _securityBlocked;       // the last run failed because Windows Security stopped a file
    private string? _datRefusal;         // a DAT validation failure after the release download
    private int _modsReturn = WelcomeStep;   // the page Back leaves the Mods page for
    private bool _showingMods;           // filling the Mods page: its toggle is not the player's change
    private bool _canPlay;               // the done page follows a finished install: it offers Play now
    private bool _channelsProbed;        // the Custom page has asked the host which channels it has
    /// <summary>How long the Custom page waits to learn which channels have a release; past it,
    /// every channel stays offered.</summary>
    private static readonly TimeSpan ChannelProbeBudget = TimeSpan.FromSeconds(10);
    /// <summary>Set to skip the launch-time prompt (update / play / skip): the release rehearsal
    /// drives the front door's update flow with it.</summary>
    public const string UpdateAnswerVariable = "MATTEKAR_UPDATE_ANSWER";
    private const string CheckLogFileName = "update-check.log";

    public MainWindow(StartOptions opts)
    {
        _opts = opts;
        _fixedRoot = opts.Root ?? PlayerLayout.RootOfVersionSetup(AppContext.BaseDirectory);
        _packagedChannel = ChannelInstaller.PackagedChannelUrl();
        _startingChannel = ChannelInstaller.StartingChannel(_fixedRoot, _packagedChannel);
        if (!string.IsNullOrWhiteSpace(opts.ChannelUrl))
        {
            string option = opts.ChannelUrl.Trim();
            _startingChannel = PlayerRelease.Channels.Contains(option) ? option
                : ChannelInstaller.StartingChannel(null, option);
        }
        InitializeComponent();
        _steps.AddRange(new[] { StepWelcome, StepDats, StepRun, StepDone, StepMods, StepDatFolders,
                                StepClosingGame, StepUpdates });
        // An existing install's mods and update settings are one link away (ADR 0050 / #9913).
        WelcomeModsLink.Visibility = PlayerLayout.CurrentVersion(Root) is null ? Visibility.Collapsed : Visibility.Visible;
        WelcomeDatFoldersLink.Visibility = WelcomeModsLink.Visibility;
        UpdateSettingsLink.Visibility = WelcomeModsLink.Visibility;
        DatBox.Text = opts.DatDir ?? DatDirectoryFor(Root);
        TypicalHint.Text = $"Install uses the game files in {DatBox.Text} and installs "
                         + $"Mattekar ({PlayerRelease.ChannelTitle(_startingChannel)}) in {Root}.";
        // setup-package measures the release its channel names, so the figure follows the release.
        if (ChannelInstaller.PackagedDownloadGigabytes() is int gigabytes)
        {
            NeedsList.Items[DownloadNeedIndex] = $"An internet connection for a download of about {gigabytes} GB";
        }
        ShowRequirementsNeeds();
        if (opts.PrepareDatFolder is not null)
        {
            ShowDatFolders();
            Loaded += (_, _) => BeginLobbyPrepare();
        }
        else if (opts.GameDataFolders)
            ShowDatFolders();
        else
            Show(WelcomeStep);
        // Test is unlisted. A test setup or an explicit test selection can offer it.
        BetaChannel.IsChecked = _startingChannel == "beta";
        TestChannel.IsChecked = _startingChannel == PlayerRelease.TestChannel;
        TestChannel.Visibility = _startingChannel == PlayerRelease.TestChannel
            || ChannelInstaller.OffersTestChannel(_fixedRoot, _packagedChannel)
            ? Visibility.Visible : Visibility.Collapsed;
        ChannelChoicesPanel.IsEnabled = string.IsNullOrWhiteSpace(opts.ChannelUrl);

        _runner.Marker += m => Dispatcher.Invoke(() => OnMarker(m));
        _runner.Line += l => Dispatcher.Invoke(() => Log(l));
        _runner.ItemIconProgress += (processed, total) => Dispatcher.Invoke(() => OnItemIconProgress(processed, total));
    }

    /// <summary>Why the last run could not go on, for the player; or null.</summary>
    internal string? Refusal => _refusal;

    private string Root => _installRoot ?? _fixedRoot ?? PlayerLayout.DefaultRootFor(_startingChannel);

    private static string DatDirectoryFor(string root) =>
        PlayerLayout.ReadUpdateSettings(root)?.DatDirectory ?? DefaultDatDir;

    // ---- headless mode (--auto): no window, run and exit with the install's code ----
    public async void RunAuto()
    {
        if (!_opts.AcceptTerms)
        {
            // Headless installs agree to the terms explicitly, as the Install page's checkbox does.
            Console.Error.WriteLine("[wizard] --auto needs --accept-terms: installing Mattekar means agreeing "
                                    + "to its terms (TERMS.md)");
            Application.Current.Shutdown(2);
            return;
        }
        if (ValidateDat(DatBox.Text) is string datErr)
        {
            Console.Error.WriteLine($"[wizard] --dat invalid: {datErr}");
            Application.Current.Shutdown(2);
            return;
        }
        // Headless installs report the check in the run log and go on; nobody is there to decide.
        _systemCheck = SystemCheck.IsSettled(Root) ? null : await SystemCheck.RunAsync(Root, CancellationToken.None);
        int rc;
        try
        {
            rc = await InstallAsync(CancellationToken.None);
        }
        catch (Exception ex)
        {
            // async void: an escaped exception re-throws on the dispatcher and tears the
            // process down as a raw crash (observed exit 127).
            Console.Error.WriteLine($"[wizard] {ex.Message}");
            rc = 1;
        }
        Application.Current.Shutdown(rc);
    }

    // ---- launch-time update (--check-update, run by the Mattekar.exe front door) ----

    /// <summary>Check the player's channel and, when it offers a newer release and the player
    /// accepts, install it -- by handing the update
    /// to that release's own setup when its pointer names an updater (#3771). With --apply-update
    /// (the handed-over run) there is no prompt: the named version is applied if still offered.
    /// Exits 10 when current.json changed, else 0 -- the
    /// front door plays whatever current.json then names. Nothing here ever blocks play.</summary>
    public async void RunCheckUpdate()
    {
        int rc = UpdateCheck.PlayCurrentExitCode;
        try
        {
            string root = PlayerLayout.RootForInstalledCommand(_fixedRoot);
            _installRoot = root;
            // A handed-over run adds to the log of the check that handed it over.
            OpenCheckLog(root, append: _opts.ApplyUpdate is not null);
            if (_opts.RunningElevated)
            {
                NoteCheck(ElevationWarning.LogLine);
            }
            rc = await CheckUpdateAsync(root, NoteCheck);
        }
        catch (Exception exception)
        {
            NoteCheck($"check failed: {exception.Message}");
        }
        NoteCheck($"exit {rc}");
        CloseCheckLog();
        // The front door waits for this exit before it plays: nothing may keep the process up (#8492).
        ExitWatchdog.Arm(rc, ExitWatchdog.Grace,
                         _installRoot is null ? null : Path.Combine(_installRoot, CheckLogFileName));
        Application.Current.Shutdown(rc);
    }

    private void NoteCheck(string line)
    {
        try
        {
            _checkLog?.WriteLine($"{DateTime.Now:yyyy-MM-dd HH:mm:ss} {line}");
        }
        catch (IOException) { }
        if (_opts.Auto) Console.WriteLine($"[update] {line}");
    }

    private void OpenCheckLog(string root, bool append)
    {
        try
        {
            _checkLog = new StreamWriter(Path.Combine(root, CheckLogFileName), append) { AutoFlush = true };
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            _checkLog = null;
        }
    }

    private void CloseCheckLog()
    {
        _checkLog?.Dispose();
        _checkLog = null;
    }

    /// <summary>The launch-time check (the front door runs the current version's setup, under the root
    /// lock) retires every version older than the current one: an update cannot move one still in use,
    /// such as the folder the setup that handed it over runs from. Housekeeping never stops the launch.</summary>
    private static void RetireReplacedVersion(string root, Action<string> note)
    {
        try
        {
            IReadOnlyList<string> retired = PlayerLayout.RetireOlderVersions(root, note);
            if (retired.Count > 0)
            {
                note($"retired {string.Join(", ", retired)}");
            }
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            note($"older versions were not retired: {exception.Message} (the next launch retries)");
        }
    }

    private async Task<int> CheckUpdateAsync(string root, Action<string> note)
    {
        // Stop any post-quit background preparation for this root immediately so launch never stalls.
        BackgroundEnvironment.SignalPrepareStop(root);
        FileStream? held = PlayerLayout.TryLock(root, out string? lockRefusal);
        if (held is null && lockRefusal is null)
        {
            for (int wait = 0; wait < 20 && held is null && lockRefusal is null; wait++)
            {
                await Task.Delay(150);
                held = PlayerLayout.TryLock(root, out lockRefusal);
            }
        }
        using FileStream? ownedLock = held;
        if (held is null && lockRefusal is not null)
        {
            note($"cannot take the install lock: {lockRefusal}; playing the installed version");
            ReportRequestedCheck(CheckRequestedDialog(lockRefusal));
            return UpdateCheck.PlayCurrentExitCode;
        }
        if (held is null)
        {
            note("another setup is updating this install; playing the installed version");
            ReportRequestedCheck(CheckRequestedDialog("Mattekar Setup is already updating this install. "
                                                      + "Try again once it has finished."));
            return UpdateCheck.PlayCurrentExitCode;
        }
        if (_opts.ApplyUpdate is null)
        {
            RetireReplacedVersion(root, note);
        }
        if (_opts.CheckRequested)
        {
            note("the player asked to check for updates; any skipped version is offered again");
            try
            {
                UpdateCheck.ForgetSkippedVersion(root);
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                // This check offers it anyway; only later launch-time checks still skip it.
                note($"the skipped version was not forgotten: {exception.Message}");
            }
        }
        // The player is waiting on a check they asked for, or on the update they accepted (the
        // handed-over run re-checks for itself): neither is the short launch-time check.
        bool requested = _opts.CheckRequested || _opts.ApplyUpdate is not null;
        UpdateCheckResult result;
        using (HttpClient http = ChannelInstaller.CreateHttpClient())
        {
            result = await UpdateCheck.CheckAsync(root, http, requested ? ChannelInstaller.StallTimeout
                                                  : UpdateCheck.Budget, CancellationToken.None,
                                                  checkWorldComponents: _opts.ApplyUpdate is null, requested: requested);
        }
        note(result.Reason);
        if (result.Offer is not UpdateOffer offer)
        {
            if (result.UpToDate)
            {
                PreparedUpdate.Clear(root);
            }
            // Note: when offline or the channel cannot be reached (UpToDate == false, Offer == null),
            // keep any prepared-update.json intact so a later online launch can switch over (#9913).
            if (result.ComponentOffer is WorldComponentOffer components)
            {
                await RunWorldComponentUpdateAsync(root, components, note);
            }
            else if (_opts.ApplyUpdate is string unconfirmed)
            {
                // The player accepted this version, so a recheck that cannot confirm it says why.
                await ReportAcceptedNotConfirmedAsync(unconfirmed, PlayerLayout.CurrentVersion(root) ?? "",
                                           $"the update server could not confirm it ({result.Reason}).");
            }
            else
            {
                ReportRequestedCheck(result.UpToDate
                    ? CheckRequestedDialog($"You have the latest Mattekar ({PlayerLayout.CurrentVersion(root)}).")
                    : CheckRequestedDialog($"Mattekar could not check for updates: {result.Reason}. "
                                           + "Try again later."));
            }
            return UpdateCheck.PlayCurrentExitCode;
        }
        // The handed-over run applies only the version the player accepted.
        if (_opts.ApplyUpdate is string accepted && offer.Pointer.Version != accepted)
        {
            note($"asked to apply {accepted}, but the channel now offers {offer.Pointer.Version}; "
                 + "playing the installed version (it is offered next time)");
            await ReportAcceptedNotConfirmedAsync(accepted, offer.Current,
                                       $"the channel now offers {offer.Pointer.Version} instead.");
            return UpdateCheck.PlayCurrentExitCode;
        }

        // Fast automatic switch-over when this exact version was already downloaded and prepared
        // in the background (all configured DAT folders verified; #9913).
        if (_opts.ApplyUpdate is null && offer.Settings.BackgroundUpdates && PreparedUpdate.Read(root) is not null)
        {
            if (PreparedUpdate.TrySwitchOver(root, offer, note, out _))
            {
                return UpdateCheck.UpdatedExitCode;
            }
        }

        UpdateAnswer answer = _opts.ApplyUpdate is null ? AskAboutUpdate(offer) : UpdateAnswer.Update;
        note($"answer: {answer}");
        if (answer == UpdateAnswer.Skip)
        {
            try
            {
                PlayerLayout.WriteUpdateSettings(root, offer.Settings with { SkippedVersion = offer.Pointer.Version });
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
                note($"the skipped version was not saved: {exception.Message} (it is offered again next launch)");
            }
        }
        if (answer != UpdateAnswer.Update)
        {
            return UpdateCheck.PlayCurrentExitCode;
        }

        // The update is an install of the offered release beside the current one (hardlinked,
        // with the recorded DAT folder), under the lock this check already holds.
        DatBox.Text = offer.Settings.DatDirectory ?? DefaultDatDir;
        if (ValidateDat(DatBox.Text) is string datError)
        {
            note($"cannot update: the game files at {DatBox.Text}: {datError}");
            await ReportUpdateNotAppliedAsync(offer, $"your Asheron's Call files were not found at {DatBox.Text}.");
            return UpdateCheck.PlayCurrentExitCode;
        }
        // The offered release's own setup applies it (#3771); a release published before updaters
        // existed is applied here, as it always was.
        if (_opts.ApplyUpdate is null && offer.Pointer.Updater is not null)
        {
            return await HandOffAsync(root, offer, held, note);
        }
        _opts.ChannelUrl = ChannelInstaller.ChannelUrl(offer.BaseUri, offer.Pointer.Channel);
        _trustKey = offer.Settings.TrustKey is null ? null : Convert.FromBase64String(offer.Settings.TrustKey);
        _updating = offer;
        if (!Headless)
        {
            ShowUpdating(offer.Pointer.Version);
            base.Show();
        }
        _running = true;
        _cts = new CancellationTokenSource();
        int installed = await InstallAsync(_cts.Token, held);
        _running = false;
        string? now = PlayerLayout.CurrentVersion(root);
        note($"update: exit {installed}; current is {now}");
        // current.json is the commit point: once it names a different version the update happened.
        if (now is not null && now != offer.Current)
        {
            return UpdateCheck.UpdatedExitCode;
        }
        await ReportUpdateNotAppliedAsync(offer, installed == -1 ? "it was cancelled."
                                                 : _refusal ?? $"it did not finish (code {installed}).",
                                          securityBlocked: installed != -1 && _securityBlocked);
        return UpdateCheck.PlayCurrentExitCode;
    }

    /// <summary>No modal windows: --auto, background update, or an answer preset for the prompt.</summary>
    private bool Headless =>
        _opts.Auto || _opts.BackgroundUpdate || !string.IsNullOrEmpty(Environment.GetEnvironmentVariable(UpdateAnswerVariable));

    private UpdateAnswer AskAboutUpdate(UpdateOffer offer)
    {
        if (PresetUpdateAnswer() is UpdateAnswer answer)
        {
            return answer;
        }
        UpdatePrompt prompt = new(offer.Current, offer.Pointer.Version);
        prompt.ShowDialog();
        return prompt.Answer;
    }

    private static UpdateAnswer? PresetUpdateAnswer()
    {
        string? preset = Environment.GetEnvironmentVariable(UpdateAnswerVariable);
        if (string.IsNullOrEmpty(preset))
        {
            return null;
        }
        return Enum.TryParse(preset, ignoreCase: true, out UpdateAnswer answer) ? answer : UpdateAnswer.Play;
    }

    /// <summary>The run page as the launch-time update shows it.</summary>
    internal void ShowUpdating(string version)
    {
        Title = $"Updating Mattekar to {version}";
        RunHeading.Text = "Updating Mattekar";
        RunIntro.Text = $"Mattekar {version} downloads only what changed, then rebuilds your content from "
                      + "your game files. The game starts when it is done.";
        Show(RunStep);
    }

    // ---- setup's own dialogs (the renderer in wizard/tests draws these too) ----

    internal static CodexDialog NewerSetupNeededDialog(string current, string why) =>
        CodexDialog.Message("Mattekar update", "A newer setup is needed",
                            $"{why} Mattekar {current} starts now.");

    internal static CodexDialog GameNotFoundDialog(string error) =>
        CodexDialog.Message("Mattekar Setup", "Asheron's Call was not found",
                            $"Setup looked in {DefaultDatDir}: {error} Choose your game folder on the next page.");

    internal static CodexDialog StopDialog(UpdateOffer? updating) => updating is null
        ? CodexDialog.Question("Mattekar Setup", "Stop setup?",
                               "You can run setup again later: the work already done is reused.",
                               "Stop", "Keep installing")
        : CodexDialog.Question("Mattekar update", "Stop the update?",
                               $"Mattekar {updating.Current} starts instead, and the update is offered again "
                               + "next time.", "Stop", "Keep updating");

    protected override void OnClosing(System.ComponentModel.CancelEventArgs e)
    {
        // Closing the window mid-run asks to stop, like Cancel; it never abandons a running step.
        if (_running)
        {
            e.Cancel = true;
            CancelRun();
        }
        base.OnClosing(e);
    }

    // ---- navigation: the page's one action is always the button at the bottom right ----
    internal void Show(int step)
    {
        _step = step;
        for (int i = 0; i < _steps.Count; i++)
            _steps[i].Visibility = i == step ? Visibility.Visible : Visibility.Collapsed;
        BackBtn.Visibility = step is DatsStep or ModsStep or DatFoldersStep or UpdatesStep
            ? Visibility.Visible : Visibility.Collapsed;
        CloseBtn.Visibility = step == DoneStep && _canPlay ? Visibility.Visible : Visibility.Collapsed;
        AgreeRow.Visibility = IsInstallStep ? Visibility.Visible : Visibility.Collapsed;
        NextBtn.Content = step switch
        {
            RunStep or ClosingGameStep => "Cancel",
            DoneStep when _canPlay => "Play now",
            DoneStep or ModsStep or DatFoldersStep or UpdatesStep => "Close",
            _ => "Install",
        };
        // Cancel is never the page's purpose, so it is the plain button, and Enter does not press it.
        bool cancels = step is RunStep or ClosingGameStep;
        NextBtn.Style = (Style)FindResource(cancels ? "Codex.Button" : "Codex.PrimaryButton");
        NextBtn.IsDefault = !cancels;
        UpdateInstallEnabled();
        if (step == DatsStep)
        {
            OfferPublishedChannels();
        }
    }

    private bool IsInstallStep => _step is WelcomeStep or DatsStep;

    /// <summary>Install needs the player's agreement to the terms (#1806) and, on the game-files
    /// page, a valid game folder.</summary>
    private void UpdateInstallEnabled()
    {
        NextBtn.IsEnabled = !IsInstallStep
            || (AgreeBox.IsChecked == true && (_step != DatsStep || ValidateDat(DatBox.Text) is null));
    }

    private void OnAgreeChanged(object sender, RoutedEventArgs e) => UpdateInstallEnabled();

    private void OnBack(object sender, RoutedEventArgs e) => Show(_step switch
    {
        ModsStep => _modsReturn,
        DatFoldersStep => _datFoldersReturn,
        UpdatesStep => _updatesReturn,
        _ => WelcomeStep,
    });

    private async void OnNext(object sender, RoutedEventArgs e)
    {
        if (IsInstallStep && AgreeBox.IsChecked != true)
        {
            return;
        }
        switch (_step)
        {
            case WelcomeStep: OnTypical(sender, e); break;   // Install on Welcome is the Typical install
            case DatsStep:
                _channelChoice = SelectedChannel;
                if (!await PassSystemCheckAsync(RootForChoice))
                {
                    break;
                }
                Show(RunStep);
                await StartRun();
                break;
            case RunStep or ClosingGameStep: CancelRun(); break;
            case DoneStep when _canPlay: PlayNow(); break;
            case DoneStep: Close(); break;
            case ModsStep: Close(); break;
            case DatFoldersStep: Close(); break;
            case UpdatesStep: Close(); break;
        }
    }

    private void OnClose(object sender, RoutedEventArgs e) => Close();

    /// <summary>Play now (#7495): start the front door the done page names, as the Start-menu
    /// shortcut does, then close setup. The run has already let go of the install lock and the run
    /// log (InstallAsync's using and finally), so the front door's update check finds them free.
    /// Started through the shell, detached: it runs as this setup does (setup is per-user and
    /// asks for no elevation), and closing setup leaves it running.</summary>
    private void PlayNow()
    {
        ProcessStartInfo frontDoor = new(Path.Combine(Root, PlayerLayout.FrontDoorName))
        {
            UseShellExecute = true,
            WorkingDirectory = Root,
        };
        try
        {
            Process.Start(frontDoor)?.Dispose();
        }
        catch (Exception exception) when (exception is System.ComponentModel.Win32Exception
                                                     or InvalidOperationException or IOException)
        {
            Log($"[wizard] {frontDoor.FileName} did not start: {exception.Message}");
            CodexDialog.Message("Mattekar Setup", "Mattekar did not start",
                                WindowsSecurityBlock.Caused(exception)
                                    ? $"{WindowsSecurityBlock.Stopped}\n\n{WindowsSecurityBlock.HowToAllow} "
                                      + "Then start Mattekar again."
                                    : $"{frontDoor.FileName}: {exception.Message} Start it from the Start menu "
                                      + "instead.").ShowOver(this);
            return;
        }
        Close();
    }

    // ---- the player's UI mods (ADR 0050) ----
    private void OnMods(object sender, RoutedEventArgs e)
    {
        _modsReturn = _step;
        ShowMods();
    }

    /// <summary>The Mods page, filled from &lt;root&gt;\Mods, the last launch's host log and update.json.</summary>
    internal void ShowMods()
    {
        IReadOnlyList<PlayerMods.Mod> mods = PlayerMods.List(Root);
        ModList.ItemsSource = mods;
        NoModsText.Visibility = mods.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        PlayerLayout.UpdateSettings? settings = PlayerLayout.ReadUpdateSettings(Root);
        _showingMods = true;
        LoadModsBox.IsChecked = settings?.Mods ?? true;
        _showingMods = false;
        LoadModsBox.IsEnabled = settings is not null;   // the setting lives in an install's update.json
        Show(ModsStep);
    }

    private void OnOpenMods(object sender, RoutedEventArgs e)
    {
        string folder = PlayerMods.Folder(Root);
        try
        {
            Directory.CreateDirectory(folder);
            Process.Start(new ProcessStartInfo("explorer.exe", $"\"{folder}\"") { UseShellExecute = true });
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException
                                                     or System.ComponentModel.Win32Exception)
        {
            CodexDialog.Message("Mattekar Setup", "Setup could not open the Mods folder",
                                $"{folder}: {exception.Message}").ShowOver(this);
        }
    }

    /// <summary>The toggle is update.json's "mods", which the host reads at every launch.</summary>
    internal void OnLoadModsChanged(object sender, RoutedEventArgs e)
    {
        if (_showingMods || PlayerLayout.ReadUpdateSettings(Root) is not PlayerLayout.UpdateSettings settings)
        {
            return;
        }
        try
        {
            PlayerLayout.WriteUpdateSettings(Root, settings with { Mods = LoadModsBox.IsChecked == true });
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            // The box shows what the host will do: the saved choice.
            _showingMods = true;
            LoadModsBox.IsChecked = settings.Mods;
            _showingMods = false;
            CodexDialog.Message("Mattekar Setup", "Setup could not save the mods setting",
                                $"{Path.Combine(Root, PlayerLayout.UpdateFileName)}: {exception.Message}").ShowOver(this);
        }
    }

    // ---- step 0: Typical vs Custom ----
    private async void OnTypical(object s, RoutedEventArgs e)
    {
        _channelChoice = null;
        string datDirectory = _opts.DatDir ?? DatDirectoryFor(Root);
        if (ValidateDat(datDirectory) is string err)
        {
            GameNotFoundDialog(err).ShowOver(this);
            Show(DatsStep);
            return;
        }
        DatBox.Text = datDirectory;
        if (!await PassSystemCheckAsync(RootForChoice))
        {
            return;
        }
        Show(RunStep);
        await StartRun();
    }

    private void OnCustom(object s, RoutedEventArgs e) => Show(DatsStep);

    // ---- step 1: only channels with a release on the host are offered (#7494) ----

    /// <summary>The Custom page's channel choices, in the order it lists them.</summary>
    private (string Channel, RadioButton Choice)[] ChannelChoices =>
        [("stable", StableChannel), ("beta", BetaChannel), (PlayerRelease.TestChannel, TestChannel)];

    private string SelectedChannel => ChannelChoices.First(choice => choice.Choice.IsChecked == true).Channel;

    /// <summary>Once, when the Custom page first opens: ask the release host which of the offered
    /// channels have a pointer. Best effort: with no host or no answer, every channel stays.</summary>
    private async void OfferPublishedChannels()
    {
        if (_channelsProbed)
        {
            return;
        }
        _channelsProbed = true;
        try
        {
            if (!string.IsNullOrWhiteSpace(_opts.ChannelUrl)
                || ChannelInstaller.ReleaseHost(_packagedChannel, Root) is not Uri host)
            {
                return;
            }
            string[] offered = ChannelChoices.Where(choice => choice.Choice.Visibility == Visibility.Visible)
                                             .Select(choice => choice.Channel).ToArray();
            using HttpClient http = ChannelInstaller.CreateHttpClient(offered.Length);
            using CancellationTokenSource limit = new(ChannelProbeBudget);
            HideUnpublishedChannels(await new ChannelInstaller(http).UnpublishedChannelsAsync(
                host, offered, limit.Token));
        }
        catch (Exception exception) when (exception is IOException or InvalidDataException
                                                     or UriFormatException or HttpRequestException)
        {
            // The install reports a channel it cannot reach; the page offers what it always did.
        }
    }

    /// <summary>Collapse the unpublished channels, moving the choice to the first one left. When
    /// none is left (an empty or wrong host) the page stays as it was: the install then says
    /// nothing is published on the channel picked.</summary>
    internal void HideUnpublishedChannels(IReadOnlySet<string> unpublished)
    {
        (string Channel, RadioButton Choice)[] offered =
            ChannelChoices.Where(choice => choice.Choice.Visibility == Visibility.Visible).ToArray();
        if (offered.All(choice => unpublished.Contains(choice.Channel)))
        {
            return;
        }
        foreach ((_, RadioButton choice) in offered.Where(choice => unpublished.Contains(choice.Channel)))
        {
            choice.Visibility = Visibility.Collapsed;
            choice.IsChecked = false;
        }
        RadioButton[] left = offered.Select(choice => choice.Choice)
                                    .Where(choice => choice.Visibility == Visibility.Visible).ToArray();
        if (!left.Any(choice => choice.IsChecked == true))
        {
            left[0].IsChecked = true;
        }
    }

    // ---- step 1 validation (instant feedback; the processor re-validates) ----
    private static string? ValidateDat(string dir)
    {
        if (string.IsNullOrWhiteSpace(dir) || !Directory.Exists(dir))
            return "Folder not found.";
        var missing = RequiredDats.Where(d => !File.Exists(Path.Combine(dir, d))).ToList();
        if (missing.Count == 1 && missing[0] == "client_local_English.dat")
            return "Mattekar needs the English Asheron's Call client for now, and this folder has no "
                 + "client_local_English.dat.";
        return missing.Count == 0 ? null
            : $"This is not an Asheron's Call folder: it has no {string.Join(", ", missing)}.";
    }

    private void OnDatChanged(object s, TextChangedEventArgs e)
    {
        var err = ValidateDat(DatBox.Text);
        // The DATs are all a player build needs: it runs native, with no acclient.exe (#6607).
        DatStatus.Text = err ?? "Found the game files.";
        DatStatus.Foreground = CodexTheme.Brush(err is null ? "hide" : "eye");
        UpdateInstallEnabled();
    }

    private void OnBrowseDat(object s, RoutedEventArgs e)
    {
        var dlg = new Microsoft.Win32.OpenFolderDialog();
        if (dlg.ShowDialog() == true) DatBox.Text = dlg.FolderName;
    }

    // ---- step 2: install ----
    private async Task StartRun()
    {
        _running = true;
        _cts = new CancellationTokenSource();
        int rc;
        try
        {
            rc = await InstallAsync(_cts.Token);
        }
        catch (Exception ex)
        {
            // Same async-void escape hatch as RunAuto: show the error step, never crash.
            Log($"[wizard] {ex.Message}");
            _securityBlocked = WindowsSecurityBlock.Caused(ex);
            rc = 1;
        }
        _running = false;
        FinishRun(rc, _refusal);
    }

    /// <summary>The whole install; returns the exit code (0 ok, 1 a step failed, 2 bad or
    /// untrusted input, -1 cancelled). Nothing before the last step touches current.json, so a
    /// failed or cancelled run leaves any earlier install exactly as it was.</summary>
    internal async Task<int> InstallAsync(CancellationToken ct, FileStream? heldLock = null)
    {
        _refusal = null;
        _gameRunning = false;
        _securityBlocked = false;
        _datRefusal = null;
        try
        {
            string selected = _channelChoice ?? _startingChannel;
            string channelUrl = ChannelInstaller.ResolveChannelUrl(_opts.ChannelUrl, _packagedChannel, Root, selected);
            (string channel, Uri baseUri) = ChannelInstaller.ParseChannelUrl(channelUrl);
            string root = _installRoot ?? _fixedRoot ?? PlayerLayout.DefaultRootFor(channel);
            _installRoot = root;
            PlayerLayout.RequireChannel(root, channel);
            using FileStream? rootLock = heldLock is null ? PlayerLayout.Lock(root) : null;
            PlayerLayout.RequireChannel(root, channel);
            OpenRunLog(root);
            return await InstallLockedAsync(root, channelUrl, baseUri, ct);
        }
        catch (Exception exception)
        {
            Log($"[wizard] install failed: {exception.Message}");
            _refusal = exception is SetupRefusalException ? exception.Message : null;
            _gameRunning = exception is GameRunningException;
            _securityBlocked = !ct.IsCancellationRequested && WindowsSecurityBlock.Caused(exception);
            return MapStageFailurePolicy.ExitCode(exception, ct.IsCancellationRequested);
        }
        finally
        {
            _tick?.Stop();   // however the run ended
            _runLog?.Dispose();
            _runLog = null;
        }
    }

    private async Task<int> InstallLockedAsync(string root, string channelUrl, Uri baseUri, CancellationToken ct)
    {
        SetupStageTimer stages = new();
        try
        {
            Log($"[wizard] installing Mattekar into {root} from {channelUrl}");
            RecordSystemCheck(root);
            byte[]? trustKey = _trustKey ?? (_opts.TrustKeyPath is null ? null
                : PlayerRelease.ReadPublicKey(await File.ReadAllBytesAsync(_opts.TrustKeyPath, ct)));
            using HttpClient http = ChannelInstaller.CreateHttpClient();
            ChannelInstaller installer = new(http);
            // Queued, not waited for: the download's workers never block on the window.
            installer.Progress += (done, total, label) =>
                Dispatcher.InvokeAsync(() => OnDownloadProgress(done, total, label));
            installer.Note += line => Dispatcher.InvokeAsync(() => Log($"[wizard] {line}"));

            byte[] publicKey = ChannelInstaller.TrustedKey(baseUri, trustKey);
            ReleasePlan plan = await stages.TimeAsync(
                "fetch release plan", () => installer.FetchAsync(channelUrl, publicKey, ct), Log);
            string version = plan.Pointer.Version;
            // A launch-time update installs the version the player accepted (and, handed over, the one
            // staged), never one the channel moved to since.
            if (_updating is not null && version != _updating.Pointer.Version)
            {
                throw new SetupRefusalException(
                    $"Mattekar {version} was published while the update was starting; it is offered next time.");
            }
            Log($"[wizard] release {version} ({plan.Pointer.Channel}, published {plan.Pointer.Published}"
                + $"{(plan.Pointer.Rehearsal ? ", rehearsal" : "")}): {plan.Release.Files.Count:N0} files, "
                + $"{plan.Release.SizeBytes / (double)(1 << 30):N2} GiB");
            string? current = PlayerLayout.CurrentVersion(root);
            if (current is not null && PlayerRelease.CompareVersions(version, current) < 0)
            {
                Log($"[wizard] {current} is installed, newer than {plan.Pointer.Channel}'s {version}; keeping {current}");
                return 0;
            }
            string versionDir = PlayerLayout.VersionDirectory(root, version);
            PlayerLayout.UpdateSettings? installedSettings = null;
            string dat = DatBox.Text;
            InstallSeed? seed = null;
            stages.Time("check install plan and disk space", () =>
            {
                installer.RequireInstallPathFits(plan, versionDir);
                // A newer release hardlinks every file the installed version already has.
                seed = current is not null && current != version
                    ? ChannelInstaller.LoadSeed(root, current) : null;
                // A new version always generates its own Local set and map, even when every release file
                // is hardlinked; only a re-run on a complete version (a repair) needs nothing new.
                long missing = ChannelInstaller.MissingBytes(plan.Release, versionDir, seed);
                installedSettings = PlayerLayout.ReadUpdateSettings(root);
                if (missing > 0 || current != version)
                {
                    // The new version is not on disk yet, so the installed one says which sources are prepared.
                    string installedTools = Path.Combine(PlayerLayout.VersionDirectory(root, current ?? version), "tools");
                    int extraSources = DatFolderSlots.ExtraInputs(root, installedTools, installedSettings?.DatFolders, dat).Length;
                    DiskSpace.Require(root, missing + DiskSpace.AllowanceBytes(update: seed is not null, extraSources));
                }
            }, Log);
            DownloadSummary summary = await stages.TimeAsync("download release", async () =>
            {
                DownloadSummary result = await installer.DownloadAsync(
                    plan, versionDir, ChannelInstaller.DefaultWorkers, ct, seed);
                Log($"[wizard] download: complete; every file matches release {version} ({result.Kept:N0} kept, "
                    + $"{result.Linked:N0} linked{(seed is null ? "" : $" from {seed.Version}")}, "
                    + $"{result.Fetched:N0} downloaded, {result.FetchedBytes / 1e6:N0} MB) in "
                    + $"{result.Elapsed.TotalSeconds:N0} s, {result.Rate}"
                    + (result.PiecesReused > 0 ? $"; {result.PiecesReused:N0} pieces copied from {seed?.Version}" : ""));
                if (PlayerLayout.TryWriteReleaseManifest(root, version, plan.ReleaseBytes) is string manifestError)
                {
                    Log($"[wizard] could not cache release manifest for {version}: {manifestError}");
                }
                return result;
            }, Log);

            bool isRepair = current is not null && current == version;
            (int contentRc, string? overlay, string? source) = await PrepareVersionContentWithResultAsync(
                root, versionDir, version, current, plan, installer, publicKey,
                installedSettings, dat, seed, isRepair, stages, ct, lowPriority: false, onFolderProgress: null);
            if (contentRc != 0)
            {
                return contentRc;
            }

            // Where updates come from (and the DAT folder they rebuild from) is required for the
            // launch-time check, so it is written before the commit: if it cannot be, the install
            // fails and the earlier version stays current.
            await stages.TimeAsync("commit install", async () =>
            {
                string tools = Path.Combine(versionDir, "tools");
                string? unpatchedSource = overlay is null ? source : null;
                if (overlay is not null && installedSettings?.DatFolders is null)
                {
                    try
                    {
                        unpatchedSource = await MapSourceIdentityProcess.ForToolsDirectory(tools)
                            .ComputeWorldSourceAsync(DatBox.Text, null, ct);
                    }
                    catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
                    {
                        Log($"[wizard] keeping the existing DAT folder as the default: {exception.Message}");
                    }
                }
                if (PlayerLayout.RecordChannel(root, baseUri, plan.Pointer.Channel, trustKey, DatBox.Text, unpatchedSource)
                    is string unrecorded)
                {
                    Log($"[wizard] the update settings were not recorded: {unrecorded}");
                }
                // current.json names the version this one replaces; its folder is retired once this commits.
                string? previous = current is not null && current != version ? current : PlayerLayout.PreviousVersion(root);
                string? earlierFrontDoor = PlayerLayout.PlaceFrontDoor(root, versionDir, Log);
                try
                {
                    PlayerLayout.WriteCurrent(root, plan.Pointer.Channel, version, previous);
                    PreparedUpdate.Clear(root);
                }
                catch (Exception)
                {
                    try
                    {
                        PlayerLayout.RestoreFrontDoor(root, earlierFrontDoor);   // the earlier install stays as it was
                    }
                    catch (Exception restoreError) when (restoreError is IOException or UnauthorizedAccessException)
                    {
                        // Report the commit's own failure, not this one.
                        Log($"[wizard] the earlier front door was not put back from {earlierFrontDoor}: {restoreError.Message}");
                    }
                    throw;
                }
                Log($"[wizard] installed {version}; launchers start "
                    + Path.Combine(root, PlayerLayout.FrontDoorName));
            }, Log);
            // The Apps & Features entry names this version's setup as the uninstaller, so it is written
            // before retirement, which keeps only this version.
            stages.Time("register install", () =>
            {
                UninstallEntry entry = UninstallEntry.ForThisUser();
                Log(entry.TryRegister(root, version, plan.Release.SizeBytes) is string unregistered
                    ? $"[wizard] the Apps & Features entry was not written: {unregistered} (the next install retries)"
                    : $"[wizard] Apps & Features lists Mattekar {version} ({UninstallEntry.KeyName(root)})");
                // Reserve the player's Start-menu entries for the standard install roots. A scratch install
                // elsewhere (--root, the release rehearsal) must not repoint a channel's shortcuts.
                if (PlayerLayout.IsLegacyRoot(root) || PlayerLayout.DefaultRootChannel(root) is not null)
                {
                    StartMenuShortcut shortcut = StartMenuShortcut.ForThisUser(plan.Pointer.Channel);
                    Log(shortcut.TryWrite(root) is string unwritten
                        ? $"[wizard] the Start-menu shortcut was not written: {unwritten} (the next install retries)"
                        : $"[wizard] the Start menu starts Mattekar ({shortcut.LinkPath})");
                    StartMenuShortcut setupShortcut = PlayerLayout.IsLegacyRoot(root) ? StartMenuShortcut.ForThisUser() : shortcut;
                    Log(setupShortcut.TryWriteSetup(root) is string setupUnwritten
                        ? $"[wizard] the Setup shortcut was not written: {setupUnwritten} (the next install retries)"
                        : $"[wizard] the Start menu opens Setup ({setupShortcut.SetupLinkPath})");
                    Log(shortcut.TryWriteSupport(root, version) is string supportUnwritten
                        ? $"[wizard] the support shortcut was not written: {supportUnwritten} (the next install retries)"
                        : $"[wizard] the Start menu can save logs for support ({shortcut.SupportLinkPath})");
                    // Keep any existing support shortcut to this root working when its old setup retires.
                    if (PlayerLayout.IsLegacyRoot(root)
                        && StartMenuShortcut.ForThisUser().TryWriteSupport(root, version, onlyIfOwned: true) is string staleSupport)
                    {
                        Log($"[wizard] the legacy support shortcut was not refreshed: {staleSupport}");
                    }
                }
            }, Log);
            // Housekeeping after the commit never fails an install that already happened.
            stages.Time("retire old versions", () =>
            {
                try
                {
                    PlayerLayout.CommitFrontDoor(root);
                    // Only this version stays (#8797). A version still in use -- the setup that handed this
                    // update over runs from the one replaced -- is skipped; the next launch's check retires it.
                    IReadOnlyList<string> retired = PlayerLayout.RetireVersions(root, [version], Log);
                    if (retired.Count > 0)
                    {
                        Log($"[wizard] retired {string.Join(", ", retired)}");
                    }
                }
                catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
                {
                    Log($"[wizard] installed, but tidying up did not finish: {exception.Message} (the next run retries)");
                }
            }, Log);
            return 0;
        }
        finally
        {
            stages.WriteSummary(Log);
        }
    }

    private void CancelRun()
    {
        if (!_running)
        {
            return;
        }
        CodexDialog prompt = _opts.CheckUpdate && _updating is null
            ? StopWorldComponentUpdateDialog() : StopDialog(_updating);
        if (prompt.ShowOver(this) == "yes")
        {
            _cts?.Cancel();
        }
    }

    private void OnDownloadProgress(long done, long total, string label)
    {
        if (_processing) return;
        Bar.Value = total > 0 ? 100.0 * done / total : 0;
        PhaseText.Text = $"Downloading Mattekar: {label} ({done / (1 << 20):N0} of {total / (1 << 20):N0} MB)";
        EtaText.Text = "";
        if (_opts.Auto)
            Log($"[wizard] download: {label} ({done / (1 << 20)}/{total / (1 << 20)} MB)");
    }

    internal void BeginProcessing(string? passLabel, bool includesMap = false, DatSlotRequest? slot = null)
    {
        _processing = true;
        _passLabel = passLabel;
        _includesMap = includesMap;
        // A default slot with an overlay is a migration and may need a fresh export.
        _expectedSeconds = slot is { MakeDefault: false, OverlayDirectory: not null }
            ? OverlayExpectedSeconds : PackRunner.CooklessExpectedSeconds;
        _current = null;
        _doneSeconds = 0;
        _totalSeconds = _expectedSeconds.Values.Sum() + (includesMap ? MapExpectedSeconds : 0);
        SetPassText("Building your content");
        UpdateBar();
        // Steps can be quiet for a while (map validation, activation): keep the bar and the ETA
        // moving on a timer, not only when a log line or marker arrives.
        _tick ??= new System.Windows.Threading.DispatcherTimer(
            TimeSpan.FromSeconds(1), System.Windows.Threading.DispatcherPriority.Background,
            (_, _) => UpdateBar(), Dispatcher);
        _tick.Start();
    }

    private bool ConfirmIncompleteDats(int missing) => Dispatcher.Invoke(
        () => new IncompleteDatsPrompt(missing).ShowOver(this) == "continue");

    internal void OnMarker(PackMark m)
    {
        if (m.Status == "start")
        {
            _current = m;
            _phaseStart = DateTime.UtcNow;
            _processorSteps = m.Total;
            SetProcessorStepText(m, StepLabel(m.Step));
        }
        else
        {
            if (m.Status == "ok")
                _doneSeconds += ExpectedSeconds(m.Step);
            _current = null;
        }
        UpdateBar();
    }

    /// <summary>The run page while a closed game is still exiting: the bar stays where it is, and Cancel
    /// works as in any other step.</summary>
    private void ShowWaitingForGame()
    {
        Log("[wizard] a running Mattekar holds this content; waiting for it to close");
        _tick?.Stop();
        _processing = false;
        _current = null;
        PhaseText.Text = "Waiting for Mattekar to finish closing";
        EtaText.Text = "Setup goes on by itself once it has closed.";
    }

    private void OnItemIconProgress(int processed, int total)
    {
        if (_current is { Step: "export" } step)
        {
            SetProcessorStepText(step, processed < total
                ? $"preparing item icons ({processed:N0} of {total:N0})"
                : StepLabel(step.Step));
        }
    }

    private void SetProcessorStepText(PackMark step, string label) =>
        SetPassText($"Step {step.Phase} of {step.Total + (_includesMap ? 1 : 0)}: {label}");

    /// <summary>The world map is setup's own last step, after the processor's.</summary>
    private void BeginMapStep()
    {
        int step = _processorSteps + 1;
        _current = new PackMark(step, step, MapStep, "start", 0);
        _phaseStart = DateTime.UtcNow;
        SetPassText($"Step {step} of {step}: {StepLabel(MapStep)}");
        UpdateBar();
    }

    private void EndMapStep()
    {
        _doneSeconds += MapExpectedSeconds;
        _current = null;
        SetPassText("Finishing");
        UpdateBar();
    }

    private void SetPassText(string text) => PhaseText.Text = _passLabel is null ? text : $"{_passLabel} - {text}";

    private double ExpectedSeconds(string step) => step == MapStep ? MapExpectedSeconds
        : _expectedSeconds.GetValueOrDefault(step, 30);

    private void UpdateBar()
    {
        if (!_processing) return;
        double inPhase = 0;
        double elapsed = 0;
        double expect = 0;
        if (_current is not null)
        {
            expect = ExpectedSeconds(_current.Step);
            elapsed = (DateTime.UtcNow - _phaseStart).TotalSeconds;
            inPhase = Math.Min(elapsed, expect * 0.95);
        }
        // Each pass can finish before Setup stages its world data or starts the next pass.
        double frac = Math.Min((_doneSeconds + inPhase) / _totalSeconds, 0.99);
        Bar.Value = frac * 100;
        var remain = TimeSpan.FromSeconds(Math.Max(_totalSeconds - _doneSeconds - inPhase, 0));
        EtaText.Text = elapsed > expect
            ? $"Time on this step: {FmtEta(TimeSpan.FromSeconds(elapsed))}"
            : $"Very rough time remaining for this pass: {FmtEta(remain)}";
    }

    private static string FmtEta(TimeSpan t) => t.TotalHours >= 1
        ? $"about {(int)t.TotalHours}h {t.Minutes:D2}m"
        : t.TotalMinutes >= 1 ? $"about {(int)t.TotalMinutes} min" : "under a minute";

    private static string StepLabel(string step) => step switch
    {
        "validate" => "checking your game files",
        "base" => "checking the installed game",
        "export" => "reading the game's models and textures",
        "place" => "installing the content",
        MapStep => "installing the world map",
        _ => step,
    };

    // ---- the run log: <root>\MattekarSetup.log, the durable record users share ----
    private async Task<int> PrepareVersionContentAsync(
        string root, string versionDir, string version, string? current, ReleasePlan plan,
        ChannelInstaller installer, byte[] publicKey, PlayerLayout.UpdateSettings? installedSettings,
        string dat, InstallSeed? seed, bool isRepair, SetupStageTimer stages, CancellationToken ct,
        bool lowPriority, Action<int, int>? onFolderProgress)
    {
        (int rc, _, _) = await PrepareVersionContentWithResultAsync(
            root, versionDir, version, current, plan, installer, publicKey,
            installedSettings, dat, seed, isRepair, stages, ct, lowPriority, onFolderProgress);
        return rc;
    }

    private async Task<(int ExitCode, string? Overlay, string? Source)> PrepareVersionContentWithResultAsync(
        string root, string versionDir, string version, string? current, ReleasePlan plan,
        ChannelInstaller installer, byte[] publicKey, PlayerLayout.UpdateSettings? installedSettings,
        string dat, InstallSeed? seed, bool isRepair, SetupStageTimer stages, CancellationToken ct,
        bool lowPriority, Action<int, int>? onFolderProgress)
    {
        string tools = Path.Combine(versionDir, "tools");
        string processor = PackRunner.ProcessorScript(tools);
        if (!File.Exists(processor))
            throw new InvalidDataException($"release {version} has no {Path.GetRelativePath(versionDir, processor)}");
        if (PlayerLayout.HostPath(versionDir) is null)
            throw new InvalidDataException($"release {version} has no game\\{PlayerLayout.HostName}");
        string cacheDirectory = PlayerLayout.CacheDirectory(root);
        bool keyed = SupportsDatSlots(tools);
        if (!keyed && installedSettings?.DatFolders?.Count > 1)
            throw new SetupRefusalException("This release cannot refresh the installed DAT folders.");
        IReadOnlyList<PlayerDatFolder> folders = installedSettings?.DatFolders ?? [];
        var defaultFolder = PlayerDatFolders.Default(folders);
        PlayerDatFolder[] extraFolders = keyed ? folders.Where(folder => folder.Id != defaultFolder?.Id
            && !DatFolderSlots.SamePath(folder.Path, dat)).ToArray() : [];
        int folderCount = 1 + extraFolders.Length;
        string gameDirectory = Path.Combine(versionDir, "game");
        string? previousGame = seed is null ? null : Path.Combine(seed.VersionDirectory, "game");
        string? previousLocal = previousGame is null || isRepair
            ? null
            : Path.Combine(previousGame, "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        bool noSeekPenalty = ParallelFolderBudget.HasNoSeekPenalty(cacheDirectory);
        FolderParallelBudget budget = lowPriority
            ? BackgroundEnvironment.BackgroundPrepareBudget(
                folderCount, Environment.ProcessorCount, ParallelFolderBudget.AvailableMemoryBytes(), noSeekPenalty)
            : ParallelFolderBudget.Compute(
                folderCount, Environment.ProcessorCount, ParallelFolderBudget.AvailableMemoryBytes(), noSeekPenalty);
        if (keyed && extraFolders.Length > 0 && budget.MaxParallelFolders == 1)
        {
            string reason = !noSeekPenalty
                ? "cache storage incurs a seek penalty or could not be identified"
                : "host CPU/memory budget";
            Log($"[wizard] preparing {folderCount} DAT folders serially ({reason})");
        }
        // Keyed Setup observes the base map from the default DAT slot without a server overlay.
        var mapInputs = MapSourceIdentityCache.CaptureInputs(
            dat, cacheDirectory, includeLastServerOverlay: !keyed);
        Task<(IReadOnlyList<WorldComponentEntry> Catalog, Exception? Error)>? prefetchedCatalog =
            FetchWorldComponentsSafeAsync(installer, plan, publicKey, stages, ct);
        int rc;
        string? overlay;
        string? defaultSlotKey = null;
        string? defaultInputFingerprint = null;
        int defaultMissingLandblocks = 0;
        bool ranExtraFolders = false;
        if (keyed && extraFolders.Length > 0 && budget.MaxParallelFolders > 1
            && DatFolderSlots.LegacyOverlay(cacheDirectory, dat, installedSettings?.DatDirectory) is null)
        {
            FolderPassResult pass = await RunConfiguredDatFoldersParallelAsync(
                tools, cacheDirectory, dat, installedSettings?.DatDirectory, extraFolders,
                previousLocal, isRepair, budget, stages, ct, lowPriority, onFolderProgress);
            rc = pass.ExitCode;
            overlay = null;
            defaultSlotKey = pass.SourceSlotKey;
            defaultInputFingerprint = pass.InputFingerprint;
            defaultMissingLandblocks = pass.MissingLandblocks;
            if (rc != 0)
            {
                _datRefusal = pass.DatError;
                return (rc, null, null);
            }
            ranExtraFolders = true;
        }
        else if (keyed)
        {
            rc = await PrepareDefaultDatSlotAsync(tools, cacheDirectory, dat, installedSettings?.DatDirectory, ct,
                folderCount > 1 ? $"Game data folder 1 of {folderCount}" : null, includesMap: true, stages: stages,
                previousLocal: previousLocal, verifyLocal: isRepair, exportWorkers: budget.ExportWorkersPerFolder,
                lowPriority: lowPriority);
            overlay = null;
            defaultSlotKey = _runner.SourceSlotKey;
            defaultInputFingerprint = _runner.InputFingerprint;
            defaultMissingLandblocks = _runner.MissingLandblocks;
            if (rc == 0)
            {
                onFolderProgress?.Invoke(1, folderCount);
            }
        }
        else
        {
            rc = await stages.TimeAsync("default DAT folder",
                () => RunContentPassAsync(tools, cacheDirectory, dat, ct,
                    lowPriority ? new(true, null, null, false, null, true) : null, includesMap: true), Log);
            overlay = MapSourceIdentityProcess.LastServerOverlay(cacheDirectory);
            defaultInputFingerprint = _runner.InputFingerprint;
            defaultMissingLandblocks = _runner.MissingLandblocks;
            if (rc == 0)
            {
                onFolderProgress?.Invoke(1, folderCount);
            }
        }
        if (rc != 0)
        {
            _datRefusal = _runner.DatError;
            return (rc, null, null);
        }
        string? preparedDefaultSource = isRepair ? null : SourceIdentityFromSlotKey(defaultSlotKey);
        var (source, catalog) = await StageWorldSetAsync(installer, plan, publicKey, tools, overlay,
            gameDirectory, previousGame, stages, ct, preparedDefaultSource, prefetchedCatalog);
        if (!ranExtraFolders)
        {
            for (int index = 0; index < extraFolders.Length; index++)
            {
                PlayerDatFolder folder = extraFolders[index];
                Log($"[wizard] refreshing local content for {folder.Name}");
                int passIndex = index;
                rc = await stages.TimeAsync($"DAT folder {passIndex + 2} ({folder.Name})", () =>
                    RunContentPassAsync(tools, cacheDirectory, folder.Path, ct,
                        new(false, null, previousLocal, isRepair, budget.ExportWorkersPerFolder, lowPriority),
                        $"Game data folder {passIndex + 2} of {folderCount}"), Log);
                if (rc != 0)
                {
                    _datRefusal = _runner.DatError;
                    return (rc, null, null);
                }
                onFolderProgress?.Invoke(passIndex + 2, folderCount);
            }
        }
        if (defaultMissingLandblocks == 0 && seed is not null && seed.MapManifest == plan.Release.MapManifest)
        {
            stages.Time("seed world map", () =>
            {
                int seededMaps = PlayerLayout.SeedMap(seed.VersionDirectory, versionDir);
                Log($"[wizard] map: linked {seededMaps} staged pair(s) from {seed.Version} (same world map)");
            }, Log);
        }
        Dispatcher.Invoke(BeginMapStep);
        if (keyed && extraFolders.Length > 0 && budget.MaxParallelFolders > 1
            && !DatFolderSlots.ExtraInputs(Root, tools, installedSettings?.DatFolders, dat)
                .Any(input => input.Overlay is not null || input.PreparedSourceIdentity == source))
        {
            // Distinct worlds write disjoint WorldSets/<source> and WorldMaps/<source> folders,
            // so default map staging overlaps safely with extra folders' world components.
            Task defaultMapTask = StageMapAsync(
                tools, gameDirectory, previousGame, plan, installer, source, catalog, overlay,
                cacheDirectory, mapInputs, stages, ct,
                defaultMissingLandblocks, defaultInputFingerprint, isRepair);
            Task extraWorldsTask = StageExtraDatWorldsAsync(
                installer, plan.BaseUri, catalog, tools, gameDirectory, previousGame,
                cacheDirectory, previousLocal, isRepair, budget, installedSettings, dat, source, stages, ct,
                lowPriority);
            await Task.WhenAll(defaultMapTask, extraWorldsTask);
        }
        else
        {
            await StageMapAsync(
                tools, gameDirectory, previousGame, plan, installer, source, catalog, overlay,
                cacheDirectory, mapInputs, stages, ct,
                defaultMissingLandblocks, defaultInputFingerprint, isRepair);
            if (keyed)
            {
                await StageExtraDatWorldsAsync(
                    installer, plan.BaseUri, catalog, tools, gameDirectory, previousGame,
                    cacheDirectory, previousLocal, isRepair, budget, installedSettings, dat, source, stages, ct,
                    lowPriority);
            }
        }
        Dispatcher.Invoke(EndMapStep);
        if (keyed)
        {
            await stages.TimeAsync("local world maps",
                () => StageLocalWorldMapsAsync(tools, gameDirectory, cacheDirectory, ct), Log);
        }
        return (0, overlay, source);
    }

    private void OpenRunLog(string root)
    {
        _runLog = SetupRunLog.Open(root);
        if (_opts.RunningElevated)
        {
            _runLog.WriteLine(ElevationWarning.LogLine);   // every run that writes this log (#9053)
        }
    }

    /// <summary>One line to the run log and to the console (--auto) or the window.</summary>
    private void Log(string line)
    {
        _runLog?.WriteLine(line);
        if (_opts.Auto)
        {
            Console.WriteLine(line);
            return;
        }
        if (_opts.BackgroundUpdate)
        {
            return;
        }
        // Keep the tail light: the export phase logs thousands of lines. (LineCount is -1 while the
        // box is hidden behind "Show details", so count here.)
        if (++_logLines > 500)
        {
            LogBox.Clear();
            _logLines = 1;
        }
        LogBox.AppendText(line + "\n");
        if (LogBox.IsVisible) LogBox.ScrollToEnd();
        UpdateBar();   // cheap; keeps the in-phase ETA moving during long phases
    }

    /// <summary>The done page for exit code rc; refusal is why setup could not install here, which
    /// the player can act on (it replaces the generic failure text).</summary>
    internal void FinishRun(int rc, string? refusal = null)
    {
        _canPlay = rc == 0;
        _tick?.Stop();
        _processing = false;
        EtaText.Text = "";
        if (_canPlay)
            Bar.Value = Bar.Maximum;
        Show(DoneStep);
        FrontDoorRow.Visibility = rc == 0 ? Visibility.Visible : Visibility.Collapsed;
        DoneModsLink.Visibility = rc == 0 ? Visibility.Visible : Visibility.Collapsed;
        DoneDatFoldersLink.Visibility = DoneModsLink.Visibility;
        UpdateSettingsLink.Visibility = PlayerLayout.CurrentVersion(Root) is null ? Visibility.Collapsed : Visibility.Visible;
        SaveLogsBtn.Visibility = rc is 0 or -1 ? Visibility.Collapsed : Visibility.Visible;
        SupportLogsLink.Visibility = rc is 0 or -1 ? Visibility.Visible : Visibility.Collapsed;
        if (rc == 0)
        {
            DoneTitle.Text = "Ready to play";
            string channel = PlayerLayout.CurrentChannel(Root) ?? _startingChannel;
            DoneText.Text = $"Mattekar ({PlayerRelease.ChannelTitle(channel)}) is installed. Play now opens "
                          + "a list of servers to play on. A launcher (ThwargLauncher, for example) can still start it; set "
                          + "its game client to this program:";
            FrontDoorBox.Text = Path.Combine(Root, PlayerLayout.FrontDoorName);
            DoneNote.Text = "When Mattekar starts, it can offer a new version or updated world content. "
                           + "Offline, it just starts.";
        }
        else if (rc == -1)
        {
            DoneTitle.Text = "Setup stopped";
            DoneText.Text = "Setup was cancelled. Run it again any time: the work already done is reused, so "
                          + "it picks up where it left off.";
            DoneNote.Text = "";
        }
        else if (_datRefusal is not null)
        {
            DoneTitle.Text = "Setup cannot use your Asheron's Call files";
            DoneText.Text = _datRefusal;
            DoneNote.Text = "If you contact support, send them the saved logs.";
        }
        else if (refusal is not null && _gameRunning)
        {
            DoneTitle.Text = "Mattekar is still running";
            DoneText.Text = refusal;
            DoneNote.Text = "Your installed Mattekar was not changed. If you contact support, send them the saved logs.";
        }
        else if (refusal is not null)
        {
            DoneTitle.Text = "Setup cannot install here";
            DoneText.Text = refusal;
            DoneNote.Text = "Nothing was downloaded. If you contact support, send them the saved logs.";
        }
        else if (_securityBlocked)
        {
            DoneTitle.Text = "Windows Security stopped setup";
            DoneText.Text = $"{WindowsSecurityBlock.Stopped} {WindowsSecurityBlock.HowToAllow} Then run setup "
                          + "again: the work already done is reused.";
            DoneNote.Text = "If you contact support, send them the saved logs.";
        }
        else
        {
            DoneTitle.Text = "Something went wrong";
            DoneText.Text = $"Setup did not finish (code {rc}). Running it again is safe: the work already "
                          + "done is reused.";
            DoneNote.Text = "If you contact support, send them the saved logs.";
        }
    }

    private void OnDetails(object sender, RoutedEventArgs e)
    {
        bool show = LogBox.Visibility != Visibility.Visible;
        LogBox.Visibility = show ? Visibility.Visible : Visibility.Collapsed;
        DetailsBtn.Content = show ? "Hide details" : "Show details";
        if (show)
        {
            LogBox.ScrollToEnd();
        }
    }

    private void OnCopyFrontDoor(object sender, RoutedEventArgs e)
    {
        try
        {
            Clipboard.SetText(FrontDoorBox.Text);
            CopyBtn.Content = "Copied";
        }
        catch (COMException)
        {
            // Another program holds the clipboard; the path can still be selected and copied.
            FrontDoorBox.Focus();
            FrontDoorBox.SelectAll();
        }
    }

    private async void OnSaveLogs(object sender, RoutedEventArgs e)
    {
        SupportLogsLink.IsEnabled = SaveLogsBtn.IsEnabled = false;
        try
        {
            string channel = _step == DatsStep ? SelectedChannel : _channelChoice ?? _startingChannel;
            string root = _installRoot ?? _fixedRoot ?? PlayerLayout.DefaultRootFor(channel);
            await SupportLogs.SaveAndShowAsync(root, PlayerLayout.CurrentChannel(root) ?? channel, this);
        }
        finally
        {
            SupportLogsLink.IsEnabled = SaveLogsBtn.IsEnabled = true;
        }
    }

    private void OnTerms(object sender, RoutedEventArgs e) => CodexDialog.TermsAndLicences().ShowOver(this);

    /// <summary>The python that runs a version's processor: its embeddable CPython (player
    /// machines have no Python), else the "py" launcher.</summary>
    private static string ResolvePython(string toolsDir)
    {
        var root = Path.GetDirectoryName(Path.GetFullPath(toolsDir))!;
        var embedded = Path.Combine(root, "python", "python.exe");
        return File.Exists(embedded) ? embedded : "py";
    }
}
