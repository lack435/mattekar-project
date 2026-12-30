using System.IO;
using System.Windows;

namespace ACSetupWizard;

// The page a run ends on.
public partial class MainWindow
{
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
            DoneTitle.Text = _isOutOfMemory ? "Your PC ran out of memory" : "Setup cannot use your Asheron's Call files";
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
        ShowFolderOutcome(rc);
    }
}
