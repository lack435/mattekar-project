using System.Windows;

namespace ACSetupWizard;

/// <summary>
/// Entry point. Parses CLI overrides before showing the window:
///   --dat &lt;dir&gt;        pre-fill the AC install / DAT folder
///   --root &lt;dir&gt;       install root override (default: %LocalAppData%\Mattekar-&lt;channel&gt;)
///   --channel &lt;url|stable|beta|test&gt;  channel to install from: a URL, or a channel on the usual
///                      host (default: the existing install's channel for its own setup or
///                      --root; otherwise the one built into the downloaded setup)
///   --trust-key &lt;file&gt; release public key (DER or base64); accepted only for a loopback
///                      channel -- the release rehearsal's throwaway key
///   --map-manifest &lt;path|url&gt;  world-map delivery manifest (default: the release's)
///   --map-catalog &lt;path|url&gt;   supported-source manifest catalog
///   --map-import &lt;dir&gt;         offline volume folder for that manifest
///   --auto             headless: install and exit with its code (0 ok / 1 step failed /
///                      2 bad or untrusted input, or refused before download: install root too
///                      long, not enough disk space). Used for e2e testing and
///                      scripted installs.
///   --accept-terms     agree to the player terms (TERMS.md); --auto requires it, as the window
///                      requires its checkbox
///   --check-update     the launch-time check the Mattekar.exe front door runs: offer a newer
///                      release on the player's channel and install it if accepted; exits 10 when
///                      current.json changed to a newer release, else 0 (play what is installed).
///                      The root defaults to the one this setup copy lives in.
///   --check-for-updates  the lobby's Check for updates (#8201): --check-update as the player asked for it.
///                      It forgets a skipped version and runs even with checks off, so the latest release is
///                      offered, and says so when there is nothing newer or the channel cannot be reached.
///                      Same exit codes.
///   --apply-update &lt;version&gt;  what --check-update runs once the player accepts: the offered
///                      release's own setup, staged under &lt;root&gt;\updater\ (#3771), applies the
///                      update to that version if the channel still offers it, without asking;
///                      same exit codes. Frozen: every setup ever shipped starts it this way, with
///                      --root (and --auto when headless).
///   --uninstall       remove the install (what Apps &amp; Features runs): asks first, refuses while
///                      Mattekar runs, keeps Saved\ and MattekarHost.cfg unless the player says otherwise.
///                      The root defaults to the installed copy's root or the packaged channel's
///                      root. Exits 0 removed, 1 some
///                      files could not be removed, 2 refused, 3 cancelled.
///   --quiet            with --uninstall: ask nothing, keep the player's settings
///   --remove-settings  with --uninstall --quiet: remove Saved\ and MattekarHost.cfg too
///   --move-to &lt;dir&gt;    with --auto: move the install to this folder (#10392), as the Move page does. The old copy
///                      stays until the moved one has been played.
///   --finish-move      what the front door runs once a moved install's game has closed normally: remove the copy it
///                      was moved from. No window. Exits 0 when nothing is left to do, else 1 (tried again next time).
///   --save-logs        save a support zip for this install, then show it in Explorer
///   --game-data-folders  open the installed Setup to Game data folders (run by the front door)
///   --prepare-dat-folder &lt;dir&gt;  the lobby's Prepare now (#8020): open Game data folders and prepare that
///                      saved folder at once; exits 0 once it is prepared, 1 when the player closes Setup
///                      without it prepared (a failure or cancel), 2 when no saved folder has that path.
/// </summary>
public partial class App : Application
{
    protected override async void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);

        if (e.Args.Length == 1 && e.Args[0] == SystemCheck.ProbeOption)
        {
            // The graphics check's child (SystemCheck.RunAsync): a driver that fails here fails only this process.
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            int probe;
            try
            {
                probe = SystemCheck.RunProbe(Console.Out);
            }
            catch (Exception exception)
            {
                Console.Error.WriteLine(exception.Message);
                probe = 3;
            }
            Shutdown(probe);
            return;
        }

        var opts = new StartOptions();
        bool saveLogs = false;
        bool finishMove = false;
        string? refreshDatStamps = null;
        for (int i = 0; i < e.Args.Length; i++)
        {
            switch (e.Args[i])
            {
                case "--dat" when i + 1 < e.Args.Length: opts.DatDir = e.Args[++i]; break;
                case "--root" when i + 1 < e.Args.Length: opts.Root = e.Args[++i]; break;
                case "--channel" when i + 1 < e.Args.Length: opts.ChannelUrl = e.Args[++i]; break;
                case "--trust-key" when i + 1 < e.Args.Length: opts.TrustKeyPath = e.Args[++i]; break;
                case "--map-manifest" when i + 1 < e.Args.Length: opts.MapManifestPathOrUrl = e.Args[++i]; break;
                case "--map-catalog" when i + 1 < e.Args.Length: opts.MapCatalogPathOrUrl = e.Args[++i]; break;
                case "--map-import" when i + 1 < e.Args.Length: opts.MapImportDir = e.Args[++i]; break;
                case "--auto": opts.Auto = true; break;
                case "--accept-terms": opts.AcceptTerms = true; break;
                case "--check-update": opts.CheckUpdate = true; break;
                case "--check-for-updates": opts.CheckUpdate = true; opts.CheckRequested = true; break;
                case UpdateHandoff.ApplyUpdateOption when i + 1 < e.Args.Length: opts.ApplyUpdate = e.Args[++i]; break;
                case "--background-update": opts.BackgroundUpdate = true; break;
                case UpdateHandoff.BackgroundApplyOption when i + 1 < e.Args.Length:
                    opts.BackgroundUpdate = true;
                    opts.BackgroundApply = e.Args[++i];
                    break;
                case "--watch-pid" when i + 1 < e.Args.Length
                    && int.TryParse(e.Args[++i], System.Globalization.CultureInfo.InvariantCulture, out int watchPid):
                    opts.WatchPid = watchPid;
                    break;
                case "--settle-ms" when i + 1 < e.Args.Length
                    && int.TryParse(e.Args[++i], System.Globalization.CultureInfo.InvariantCulture, out int settleMs):
                    opts.BackgroundSettleMs = settleMs;
                    break;
                case "--rate-bps" when i + 1 < e.Args.Length
                    && long.TryParse(e.Args[++i], System.Globalization.CultureInfo.InvariantCulture, out long rateBps):
                    opts.BackgroundRateBytesPerSecond = rateBps;
                    break;
                case "--uninstall": opts.Uninstall = true; break;
                case "--move-to" when i + 1 < e.Args.Length: opts.MoveTo = e.Args[++i]; break;
                case InstallMove.FinishOption: finishMove = true; break;
                case "--quiet": opts.Quiet = true; break;
                case "--remove-settings": opts.RemoveSettings = true; break;
                case "--game-data-folders": opts.GameDataFolders = true; break;
                case "--prepare-dat-folder" when i + 1 < e.Args.Length: opts.PrepareDatFolder = e.Args[++i]; break;
                case "--prepare-folders": opts.BackgroundUpdate = opts.PrepareFolders = true; break;
                case "--refresh-dat-stamps" when i + 1 < e.Args.Length: refreshDatStamps = e.Args[++i]; break;
                case SupportLogs.Command: saveLogs = true; break;
            }
        }

        if (refreshDatStamps is not null)
        {
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            Shutdown(await PackRunner.RefreshDatStampsAsync(AppContext.BaseDirectory, refreshDatStamps) ? 0 : 1);
            return;
        }
        if (saveLogs)
        {
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            string root = PlayerLayout.RootForInstalledCommand(opts.Root);
            bool saved = await SupportLogs.SaveAndShowAsync(root, null, null);
            Shutdown(saved ? 0 : 1);
            return;
        }
        if (finishMove)
        {
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            Shutdown(InstallMove.RunFinish(PlayerLayout.RootForInstalledCommand(opts.Root)));
            return;
        }
        if (opts.Uninstall)
        {
            // Dialogs only (none with --quiet); the command decides when to exit.
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            UninstallCommand.Run(opts);
            return;
        }
        switch (ElevationWarning.For(opts, ElevationWarning.IsElevated()))
        {
            case ElevationWarning.Response.LogOnly:
                opts.RunningElevated = true;   // the run's own log says so (#9053)
                break;
            case ElevationWarning.Response.Ask:
                opts.RunningElevated = true;
                ShutdownMode previous = ShutdownMode;
                ShutdownMode = ShutdownMode.OnExplicitShutdown;   // closing the question must not end Setup
                if (!ElevationWarning.AskToContinue())
                {
                    Shutdown(0);
                    return;
                }
                ShutdownMode = previous;
                break;
        }
        var win = new MainWindow(opts);
        if (opts.BackgroundUpdate)
        {
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            if (opts.PrepareFolders)
            {
                win.RunPrepareFolders();
            }
            else
            {
                win.RunBackgroundUpdate();
            }
        }
        else if (opts.CheckUpdate || opts.ApplyUpdate is not null)
        {
            // No window unless an update is accepted; the check decides when to exit.
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            win.RunCheckUpdate();
        }
        else if (opts.Auto)
        {
            // Headless: never show the window; MainWindow drives the run and calls
            // Shutdown(exitCode) when the pipeline finishes. The default ShutdownMode
            // (OnLastWindowClose) would exit IMMEDIATELY here -- no window ever opens
            // and OnStartup returns before the async run completes, orphaning the
            // spawned processor -- so shutdown must be explicit-only in this mode.
            ShutdownMode = ShutdownMode.OnExplicitShutdown;
            win.RunAuto();
        }
        else
        {
            if (opts.PrepareDatFolder is not null)
            {
                // The lobby waits on the exit code, so the window decides it when it closes.
                ShutdownMode = ShutdownMode.OnExplicitShutdown;
            }
            win.Show();
        }
    }
}

public sealed class StartOptions
{
    public string? DatDir;
    public string? Root;                // --root: the ADR 0047 install root
    public string? ChannelUrl;          // --channel: <base>/channels/<channel>.json
    public string? TrustKeyPath;        // --trust-key: loopback-only release public key
    public string? MapManifestPathOrUrl; // --map-manifest: world-map transport manifest
    public string? MapCatalogPathOrUrl;  // --map-catalog: supported-source manifest catalog
    public string? MapImportDir;         // --map-import: fixed-name offline volume directory
    public string? MoveTo;              // --move-to: with --auto, move the install to this folder
    public bool Auto;
    public bool AcceptTerms;            // --accept-terms: the player terms, agreed for a headless install
    public bool CheckUpdate;
    public bool CheckRequested;         // --check-for-updates: the player asked (the lobby's Check for updates)
    public string? ApplyUpdate;         // --apply-update: the version a handed-over update applies
    public bool BackgroundUpdate;       // --background-update / --background-apply: quiet download + post-quit prepare
    public string? BackgroundApply;     // --background-apply: the version a handed-over background run prepares
    public bool PrepareFolders;         // --prepare-folders: prepare the waiting game data folders without a window
    public int? WatchPid;               // --watch-pid: host PID to wait on before preparing
    public int? BackgroundSettleMs;     // --settle-ms: override the 30s startup settle delay (testing)
    public long? BackgroundRateBytesPerSecond; // --rate-bps: override the 1 MB/s default cap (testing)
    public bool Uninstall;              // --uninstall: remove the install (Apps & Features runs it)
    public bool RunningElevated;        // run as administrator: the run log warns (#9053)
    public bool Quiet;                  // --quiet: an uninstall that asks nothing
    public bool RemoveSettings;         // --remove-settings: a quiet uninstall also removes Saved\ and the cfg
    public bool GameDataFolders;         // --game-data-folders: open the installed maintenance page
    public string? PrepareDatFolder;     // --prepare-dat-folder: the lobby's Prepare now for this saved folder
}
