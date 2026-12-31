using ACSetupWizard;

internal static partial class Program
{
    // #9053: Setup run as administrator asks in the window, only logs when nobody is watching, and
    // stays quiet when not elevated.
    private static Task ElevationWarningFollowsTheRun()
    {
        Equal(ElevationWarning.Response.None, ElevationWarning.For(new StartOptions(), elevated: false),
              "not elevated: nothing");
        Equal(ElevationWarning.Response.Ask, ElevationWarning.For(new StartOptions(), elevated: true),
              "the window asks");
        Equal(ElevationWarning.Response.Ask,
              ElevationWarning.For(new StartOptions(), elevated: true),
              "the game data folders window asks");
        Equal(ElevationWarning.Response.LogOnly,
              ElevationWarning.For(new StartOptions { Auto = true }, elevated: true), "--auto only logs");
        Equal(ElevationWarning.Response.LogOnly,
              ElevationWarning.For(new StartOptions { CheckUpdate = true }, elevated: true),
              "--check-update only logs");
        Equal(ElevationWarning.Response.LogOnly,
              ElevationWarning.For(new StartOptions { ApplyUpdate = "2026.12.21.1" }, elevated: true),
              "--apply-update only logs");
        Equal(ElevationWarning.Response.LogOnly,
              ElevationWarning.For(new StartOptions { PrepareDatFolder = @"C:\AC" }, elevated: true),
              "the lobby's Prepare now only logs");
        Equal(ElevationWarning.Response.None,
              ElevationWarning.For(new StartOptions { Uninstall = true }, elevated: true), "uninstall is left alone");
        return Task.CompletedTask;
    }
}
