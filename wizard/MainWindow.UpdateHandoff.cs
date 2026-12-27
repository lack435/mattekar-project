using System.Diagnostics;
using System.IO;
using System.Net.Http;

namespace ACSetupWizard;

// The launch-time update's hand-off to the offered release's setup, and the dialogs that say an
// update did not happen.
public partial class MainWindow
{
    /// <summary>Stage the offered release's setup\ (UpdateHandoff) and let it apply the update; this
    /// setup's own code then never reads the new release's format. The staged setup takes the
    /// install lock and reports its own failures; only a hand-off that never ran is reported here.</summary>
    private async Task<int> HandOffAsync(string root, UpdateOffer offer, FileStream held, Action<string> note)
    {
        string version = offer.Pointer.Version;
        _updating = offer;
        if (!Headless)
        {
            ShowUpdating(version);
            base.Show();
        }
        _running = true;
        _cts = new CancellationTokenSource();
        string entry;
        try
        {
            using HttpClient http = ChannelInstaller.CreateHttpClient();
            ChannelInstaller installer = new(http);
            installer.Progress += (done, total, label) =>
                Dispatcher.InvokeAsync(() => OnDownloadProgress(done, total, label));
            installer.Note += line => Dispatcher.InvokeAsync(() => note(line));
            Stopwatch stageWatch = Stopwatch.StartNew();
            (entry, DownloadSummary summary) = await UpdateHandoff.StageAsync(
                installer, offer.BaseUri, offer.Pointer, root, ChannelInstaller.LoadSeed(root, offer.Current), _cts.Token);
            note($"staged {version}'s setup: {summary.Kept:N0} kept, {summary.Linked:N0} linked from "
                 + $"{offer.Current}, {summary.Fetched:N0} downloaded ({summary.FetchedBytes / 1e6:N1} MB) "
                 + $"in {stageWatch.Elapsed.TotalSeconds.ToString("F1", System.Globalization.CultureInfo.InvariantCulture)}s");
        }
        catch (NewerSetupNeededException exception)
        {
            note($"cannot update to {version}: {exception.Message}");
            if (!Headless)
            {
                NewerSetupNeededDialog(offer.Current, exception.Message).ShowOver(this);
            }
            return UpdateCheck.PlayCurrentExitCode;
        }
        catch (Exception exception)
        {
            note($"cannot stage {version}'s setup: {exception.Message}");
            await ReportUpdateNotAppliedAsync(offer, _cts.IsCancellationRequested ? "it was cancelled."
                                                     : $"its setup could not be downloaded ({exception.Message}).",
                                              securityBlocked: !_cts.IsCancellationRequested
                                                               && WindowsSecurityBlock.Caused(exception));
            return UpdateCheck.PlayCurrentExitCode;
        }
        finally
        {
            _running = false;
        }

        note($"handing the update to {entry}");
        held.Dispose();
        CloseCheckLog();
        Hide();
        int code;
        string? failure = null;
        bool securityBlocked = false;
        Stopwatch handoffWatch = Stopwatch.StartNew();
        try
        {
            using Process process = Process.Start(UpdateHandoff.StartInfo(entry, root, version, _opts.Auto))
                                    ?? throw new InvalidOperationException("it did not start");
            await process.WaitForExitAsync();
            code = process.ExitCode;
        }
        catch (Exception exception) when (exception is System.ComponentModel.Win32Exception
                                                   or InvalidOperationException or IOException)
        {
            code = -1;
            failure = exception.Message;
            securityBlocked = WindowsSecurityBlock.Caused(exception);
        }
        OpenCheckLog(root, append: true);
        string? now = PlayerLayout.CurrentVersion(root);
        note($"{version}'s setup exited {code}{(failure is null ? "" : $" ({failure})")} in "
             + $"{handoffWatch.Elapsed.TotalSeconds.ToString("F1", System.Globalization.CultureInfo.InvariantCulture)}s; current is {now}");
        // Under the lock: another launch's hand-off may be staging or running by now.
        using (FileStream? relocked = PlayerLayout.TryLock(root))
        {
            if (relocked is not null)
            {
                UpdateHandoff.RemoveStaged(root);
            }
        }
        if (now is not null && now != offer.Current)
        {
            return UpdateCheck.UpdatedExitCode;
        }
        if (code is not (UpdateCheck.PlayCurrentExitCode or UpdateCheck.UpdatedExitCode))
        {
            await ReportUpdateNotAppliedAsync(offer, failure is null ? $"its setup stopped (code {code})."
                                                                     : $"its setup did not start ({failure}).",
                                              securityBlocked);
        }
        return UpdateCheck.PlayCurrentExitCode;
    }

    /// <summary>Tell the player the update did not happen. securityBlocked (Windows Security stopped a
    /// file) shows the calm dialog in place of why, whose raw OS text the log already has.</summary>
    private async Task ReportUpdateNotAppliedAsync(UpdateOffer offer, string why, bool securityBlocked = false)
    {
        if (!Headless)
        {
            CodexDialog dialog = securityBlocked
                ? UpdateBlockedBySecurityDialog(offer.Pointer.Version, offer.Current)
                : UpdateNotFinishedDialog(offer.Pointer.Version, offer.Current, why);
            if (dialog.ShowOver(this) == "yes")
            {
                await SupportLogs.SaveAndShowAsync(Root, offer.Pointer.Channel, this);
            }
        }
    }

    internal static CodexDialog UpdateNotFinishedDialog(string version, string current, string why) =>
        CodexDialog.Question("Mattekar update", "The update did not finish",
                            $"Mattekar could not update to {version}: {why} Mattekar {current} starts now, and "
                            + "the update is offered again next time.",
                            SupportLogs.ActionText, "Close");

    internal static CodexDialog UpdateBlockedBySecurityDialog(string version, string current) =>
        CodexDialog.Question("Mattekar update", "Windows Security stopped the update",
                            UpdateBlockedBySecurityDialogText(version, current), SupportLogs.ActionText, "Close");

    internal static string UpdateBlockedBySecurityDialogText(string version, string current) =>
        $"Windows Security stopped the update file for Mattekar {version} from being saved or started. "
        + $"Mattekar {current} starts now, and the update is tried again next time.\n\n"
        + $"{WindowsSecurityBlock.HowToAllow} Then start Mattekar again.";
}
