using System.IO;
using System.Windows;

namespace ACSetupWizard;

// Setup's Updates settings page (#9913): controls update.json's "background_updates" toggle.
public partial class MainWindow
{
    private int _updatesReturn = WelcomeStep;
    private bool _showingUpdates;

    private void OnUpdates(object sender, RoutedEventArgs e)
    {
        if (_step != UpdatesStep)
        {
            _updatesReturn = _step;
        }
        ShowUpdates();
    }

    /// <summary>Open the Updates settings page, populated from this install's <c>update.json</c>.</summary>
    internal void ShowUpdates()
    {
        PlayerLayout.UpdateSettings? settings = PlayerLayout.ReadUpdateSettings(Root);
        _showingUpdates = true;
        BackgroundUpdatesBox.IsChecked = settings?.BackgroundUpdates
            ?? PlayerLayout.DefaultBackgroundUpdates(PlayerLayout.RecordedChannel(Root) ?? "stable");
        _showingUpdates = false;
        BackgroundUpdatesBox.IsEnabled = settings is not null;
        BackgroundUpdatesSpaceNote.Text = BackgroundUpdatesDiskNote(settings);
        ShowUpdatesPlace();
        Show(UpdatesStep);
    }

    internal static string BackgroundUpdatesDiskNote(PlayerLayout.UpdateSettings? settings) =>
        "Keeps the next version beside the current one until your next start (usually 5 to 10 GB).";

    /// <summary>Persist <c>update.json</c>'s <c>background_updates</c> toggle; turning it off stops
    /// any running background download or prepare immediately and clears any staged receipt.</summary>
    internal void OnBackgroundUpdatesChanged(object sender, RoutedEventArgs e)
    {
        if (_showingUpdates || PlayerLayout.ReadUpdateSettings(Root) is not PlayerLayout.UpdateSettings settings)
        {
            return;
        }
        bool enabled = BackgroundUpdatesBox.IsChecked == true;
        try
        {
            PlayerLayout.WriteUpdateSettings(Root, settings with { BackgroundUpdatesSetting = enabled });
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            _showingUpdates = true;
            BackgroundUpdatesBox.IsChecked = settings.BackgroundUpdates;
            _showingUpdates = false;
            CodexDialog.Message("Mattekar Setup", "Setup could not save the update setting",
                                $"{Path.Combine(Root, PlayerLayout.UpdateFileName)}: {exception.Message}").ShowOver(this);
            return;
        }
        if (!enabled)
        {
            BackgroundEnvironment.SignalHardStop(Root);
            PreparedUpdate.Clear(Root);
        }
    }
}
