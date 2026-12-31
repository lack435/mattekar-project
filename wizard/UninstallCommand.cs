using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;

namespace ACSetupWizard;

/// <summary>
/// setup --uninstall (ADR 0047), what Apps &amp; Features runs: asks, refuses while Mattekar runs,
/// removes the install and its entry, and says what happened. --quiet asks nothing and keeps the
/// player's settings unless --remove-settings is given. Exit codes: 0 removed, 1 removed except
/// for files that could not be, 2 refused (Mattekar is running, or nothing is installed there),
/// 3 the player cancelled.
/// </summary>
public static class UninstallCommand
{
    public const int Removed = 0, PartlyRemoved = 1, Refused = 2, Cancelled = 3;

    /// <summary>In %TEMP%: the install root, where setup usually logs, is what is being removed.</summary>
    private static string LogPath(string root) =>
        Path.Combine(Path.GetTempPath(), $"{UninstallEntry.KeyName(root)}Uninstall.log");

    public static async void Run(StartOptions options)
    {
        int rc;
        string root = PlayerLayout.RootForInstalledCommand(options.Root);
        StreamWriter? log = null;
        void Log(string line)
        {
            try
            {
                log?.WriteLine($"{DateTime.Now:yyyy-MM-dd HH:mm:ss} {line}");
            }
            catch (IOException)
            {
            }
        }
        try
        {
            try
            {
                root = Uninstaller.FullRoot(root);
                log = new StreamWriter(LogPath(root), append: false) { AutoFlush = true };
            }
            catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
            {
            }
            rc = await RunAsync(options, root, Log);
        }
        catch (Exception exception)
        {
            // async void: an escaped exception would tear the process down as a raw crash.
            Log($"uninstall failed: {exception}");
            if (!options.Quiet)
            {
                CodexDialog.Message("Uninstall Mattekar", "Mattekar was not removed",
                                    $"{exception.Message} The details are in the uninstall log in %TEMP%.").ShowDialog();
            }
            rc = PartlyRemoved;
        }
        Log($"exit {rc}");
        log?.Dispose();
        Application.Current.Shutdown(rc);
    }

    private static async Task<int> RunAsync(StartOptions options, string root, Action<string> log)
    {
        // Stop any background update for this install before checking locks.
        BackgroundEnvironment.SignalHardStop(root);
        // Nothing of this process may hold the install open, its working directory included.
        Environment.CurrentDirectory = Path.GetTempPath();
        UninstallEntry entry = UninstallEntry.ForThisUser();
        log($"uninstalling Mattekar from {root} ({(options.Quiet ? "quiet" : "interactive")})");
        if (!Uninstaller.IsInstall(root))
        {
            // Nothing to remove; an entry left for this root names nothing, so it goes.
            entry.Remove(root);
            log("nothing is installed there");
            if (!options.Quiet)
            {
                CodexDialog.Message("Uninstall Mattekar", "Mattekar is not installed",
                                    $"There is no Mattekar install in {root}, so there is nothing to remove.").ShowDialog();
            }
            return Removed;
        }
        if (Uninstaller.WhyNot(root) is string early)
        {
            return Refuse(early, options, log);
        }
        bool removeSettings = options.RemoveSettings;
        if (!options.Quiet)
        {
            UninstallPrompt prompt = new(root, Uninstaller.HasSettings(root) || LoginCredentials.MayHaveAny(root));
            prompt.ShowDialog();
            if (prompt.Choice != "remove")
            {
                log("cancelled");
                return Cancelled;
            }
            removeSettings = prompt.RemoveSettings;
        }
        log(removeSettings ? "removing the player's settings too" : "keeping the player's settings");

        UninstallProgress? progress = options.Quiet ? null : new UninstallProgress();
        progress?.Show();
        UninstallResult result;
        try
        {
            result = await Task.Run(() => Uninstaller.Remove(root, removeSettings, entry, StartMenuShortcut.ForThisUser(),
                                                            AppContext.BaseDirectory, log));
        }
        finally
        {
            progress?.Finish();
        }
        if (result.Refusal is not null)
        {
            return Refuse(result.Refusal, options, log);
        }
        return Finish(result, root, left =>
        {
            if (!options.Quiet)
            {
                ResultDialog(root, left, result.Foreign, result.SettingsKept, result.PasswordsKept).ShowDialog();
            }
        }, start => Process.Start(start)?.Dispose(), log);
    }

    /// <summary>Says what is left, then has this Setup's own folder removed. In that order: the removal gives up after
    /// a minute, and the player may leave the last window open for longer (#10414).</summary>
    internal static int Finish(UninstallResult result, string root, Action<IReadOnlyList<string>> show,
                               Action<ProcessStartInfo> start, Action<string> log)
    {
        List<string> left = new(result.Left);
        ProcessStartInfo? removal = result.Pending is null ? null : Uninstaller.RemovalAfterExit(result.Pending, root);
        if (result.Pending is not null && removal is null)
        {
            log($"could not schedule the removal of {result.Pending}");
            left.Add(result.Pending);
        }
        show(left);
        if (removal is not null)
        {
            try
            {
                start(removal);
                log($"{result.Pending} is removed once setup exits");
            }
            catch (Win32Exception exception)
            {
                log($"could not start the removal of {result.Pending}: {exception.Message}");
                left.Add(result.Pending!);
                show(left);
            }
        }
        return left.Count == 0 ? Removed : PartlyRemoved;
    }

    private static int Refuse(string why, StartOptions options, Action<string> log)
    {
        log($"refused: {why}");
        if (!options.Quiet)
        {
            CodexDialog.Message("Uninstall Mattekar", "Mattekar was not removed", why).ShowDialog();
        }
        return Refused;
    }

    /// <summary>What the uninstall did, for the player.</summary>
    internal static CodexDialog ResultDialog(string root, IReadOnlyList<string> left, IReadOnlyList<string> foreign,
                                             bool settingsKept, bool passwordsKept)
    {
        string kept = settingsKept
            ? $" Your settings, logs and screenshots are still in {root}, for a later install; delete that folder to "
              + "remove them too."
            : "";
        if (passwordsKept)
        {
            kept += " Windows keeps any passwords you saved in Mattekar; you can remove them in Credential Manager, "
                    + "under Mattekar/Login.";
        }
        string others = foreign.Count == 0 ? ""
            : $" What is not Mattekar's was left in {root}: {Describe(foreign.Select(Path.GetFileName).OfType<string>().ToList())}.";
        if (left.Count == 0)
        {
            return CodexDialog.Message("Uninstall Mattekar", "Mattekar was removed",
                                       "Mattekar is no longer installed. Your Asheron's Call install was not touched."
                                       + kept + others);
        }
        return CodexDialog.Message("Uninstall Mattekar", "Some files are still there",
                                   $"Mattekar was removed, but these could not be: {Describe(left)}. Something may "
                                   + "still have them open; restart Windows and delete them by hand. The details are in "
                                   + $"{LogPath(root)}." + kept + others);
    }

    private static string Describe(IReadOnlyList<string> paths) =>
        string.Join(", ", paths.Take(3)) + (paths.Count > 3 ? $" and {paths.Count - 3:N0} more" : "");
}

/// <summary>Asks before removing anything; the player's settings stay unless they tick the box.</summary>
public sealed class UninstallPrompt : CodexDialog
{
    private readonly CheckBox _removeSettings = new() { Content = "Also remove all of these" };

    public UninstallPrompt(string root, bool hasSettings)
        : base("Uninstall Mattekar", "Remove Mattekar?",
               $"This removes Mattekar from {root}: every installed version, the content it built from your game "
               + "files, and the world map. Your Asheron's Call install and its files are not touched."
               + (hasSettings ? " Your settings, saved passwords, logs and screenshots are kept for a later "
                                + "install unless you tick the box." : ""))
    {
        if (hasSettings)
        {
            AddContent(_removeSettings);
        }
        AddButton("Remove", "remove", primary: true);
        AddButton("Cancel", "cancel", isDefault: true, isCancel: true);
    }

    public bool RemoveSettings => _removeSettings.IsChecked == true;
}

/// <summary>Shown while the files go (a big install takes a minute); it cannot be closed meanwhile.</summary>
public sealed class UninstallProgress : CodexDialog
{
    private bool _finished;

    public UninstallProgress()
        : base("Uninstall Mattekar", "Removing Mattekar", "This can take a minute.")
    {
        AddContent(new ProgressBar { IsIndeterminate = true, Height = 8 });
    }

    public void Finish()
    {
        _finished = true;
        Close();
    }

    protected override void OnClosing(CancelEventArgs e)
    {
        e.Cancel = !_finished;
        base.OnClosing(e);
    }
}
