using System.IO;
using System.Windows;
using ACSetupWizard;

internal static partial class Program
{
    private const string ModsTestVersion = "2026.10.06.1";

    /// <summary>An installed root: current.json, update.json, the given mod folders and, when
    /// given, the last launch's host log.</summary>
    private static void ModsRoot(string root, string[] mods, params string[] hostLog)
    {
        PlayerLayout.WriteCurrent(root, "stable", ModsTestVersion);
        PlayerLayout.WriteUpdateSettings(root, new PlayerLayout.UpdateSettings(
            "https://download.example.test/player/", "stable", true, null, null));
        foreach (string mod in mods)
        {
            Directory.CreateDirectory(Path.Combine(PlayerMods.Folder(root), mod, "Content"));
        }
        if (hostLog.Length > 0)
        {
            string game = Path.Combine(root, "versions", ModsTestVersion, "game");
            Directory.CreateDirectory(game);
            File.WriteAllLines(Path.Combine(game, "MattekarHost.log"), hostLog);
        }
    }

    // The Mods page (ADR 0050): each installed mod with what the last launch did with it, and
    // the toggle the host reads from update.json.
    private static Task ModsPageShowsTheLastLaunchAndSavesTheToggle() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        ModsRoot(root.Path, ["NewMod", "AcSampleUiMod", "AcBridge"],
            "[host] read C:\\Users\\p\\AppData\\Local\\Mattekar\\MattekarHost.cfg",
            "[host] mods: skipped AcBridge: it takes the name of a plugin this build ships",
            "[host] mods: loading AcSampleUiMod",
            "[host] UE client pid 4242");
        MainWindow window = new(new StartOptions { Root = root.Path });
        Equal(Visibility.Visible, window.WelcomeModsLink.Visibility, "an install links its mods");
        window.ShowMods();
        PlayerMods.Mod[] mods = ((IEnumerable<PlayerMods.Mod>)window.ModList.ItemsSource).ToArray();
        Equal("AcBridge,AcSampleUiMod,NewMod", string.Join(",", mods.Select(mod => mod.Name)), "mods by name");
        Equal("Not loaded the last time Mattekar started: it takes the name of a plugin this build ships.",
              mods[0].Status, "a skipped mod says why");
        Equal("Loaded the last time Mattekar started.", mods[1].Status, "a loaded mod");
        Equal("Not used yet: Mattekar loads it the next time it starts.", mods[2].Status, "a new mod");
        Equal(Visibility.Collapsed, window.NoModsText.Visibility, "mods, so no empty note");
        True(window.LoadModsBox.IsChecked == true && window.LoadModsBox.IsEnabled, "mods load by default");

        window.LoadModsBox.IsChecked = false;
        False(PlayerLayout.ReadUpdateSettings(root.Path)!.Mods, "unticking saves mods off");
        Contains("\"mods\": false", File.ReadAllText(Path.Combine(root.Path, "update.json")), "update.json says so");
        window.LoadModsBox.IsChecked = true;
        True(PlayerLayout.ReadUpdateSettings(root.Path)!.Mods, "ticking saves mods on");

        window.BackBtn.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
        Equal(Visibility.Visible, window.StepWelcome.Visibility, "Back returns to where the page was opened");
    });

    // Mods turned off: every mod says the last launch loaded none, and why.
    private static Task ModsPageSaysWhenModsWereOff() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        ModsRoot(root.Path, ["AcSampleUiMod"],
            "[host] mods: turned off in setup; none loaded from C:\\Mattekar\\Mods");
        PlayerLayout.WriteUpdateSettings(root.Path, PlayerLayout.ReadUpdateSettings(root.Path)! with { Mods = false });
        MainWindow window = new(new StartOptions { Root = root.Path });
        window.ShowMods();
        Equal("Not loaded the last time Mattekar started: turned off in setup.",
              ((IEnumerable<PlayerMods.Mod>)window.ModList.ItemsSource).Single().Status, "mods were off");
        False(window.LoadModsBox.IsChecked == true, "the toggle shows the saved choice");
        // A mod's own name is never read as the host's "none loaded" note.
        string[] lastLaunch = ["loading Overlay; none of these", "skipped Odd; none: it disables itself"];
        Equal("Not used yet: Mattekar loads it the next time it starts.",
              PlayerMods.Status("NewMod", lastLaunch), "a name with \"; none\" in it is not a no-load note");
        Equal("Loaded the last time Mattekar started.", PlayerMods.Status("Overlay; none of these", lastLaunch),
              "and that mod still reads as loaded");
        // An update records the channel again and keeps the player's choice.
        PlayerLayout.RecordChannel(root.Path, new Uri("https://download.example.test/player/"), "stable", null);
        False(PlayerLayout.ReadUpdateSettings(root.Path)!.Mods, "an update keeps mods off");
    });

    // Before any install: no link from Welcome, and the page (from tooling) has nothing to save.
    private static Task ModsPageBeforeAnInstall() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        MainWindow window = new(new StartOptions { Root = root.Path });
        Equal(Visibility.Collapsed, window.WelcomeModsLink.Visibility, "no install, no mods link");
        window.ShowMods();
        Equal(Visibility.Visible, window.NoModsText.Visibility, "no mods installed");
        False(window.LoadModsBox.IsEnabled, "nothing to save the toggle in");
        window.FinishRun(0);
        Equal(Visibility.Visible, window.DoneModsLink.Visibility, "the done page links the mods");
    });
}
