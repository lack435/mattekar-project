using System.Windows;
using System.IO;
using ACSetupWizard;

internal static partial class Program
{
    // Which channel setup installs from: an explicit URL, else the player's choice or the
    // channel they are on, on the release host the packaged channel (or update.json) names.
    private static Task ChannelChoiceResolves()
    {
        using TestDirectory root = new();
        const string packaged = "https://cdn.example.test/player/channels/stable.json";

        Equal("https://other.example.test/x/channels/stable.json",
              ChannelInstaller.ResolveChannelUrl("https://other.example.test/x/channels/stable.json", packaged, root.Path, "beta"),
              "an explicit URL wins");
        Equal("https://cdn.example.test/player/channels/stable.json",
              ChannelInstaller.ResolveChannelUrl(null, packaged, root.Path), "a first install follows the packaged channel");
        Equal("https://cdn.example.test/player/channels/beta.json",
              ChannelInstaller.ResolveChannelUrl("beta", packaged, root.Path), "--channel beta on the packaged host");
        Equal("https://cdn.example.test/player/channels/beta.json",
              ChannelInstaller.ResolveChannelUrl(null, packaged, root.Path, "beta"), "the Custom page's choice");

        // A player on beta stays on beta when they rerun setup without choosing.
        PlayerLayout.RecordChannel(root.Path, new Uri("https://cdn.example.test/player/"), "beta", null);
        Equal("https://cdn.example.test/player/channels/beta.json",
              ChannelInstaller.ResolveChannelUrl(null, packaged, root.Path), "update.json's channel");

        // A version's own setup copy has no channel built in: update.json names the host.
        Equal("https://cdn.example.test/player/channels/beta.json",
              ChannelInstaller.ResolveChannelUrl(null, null, root.Path), "update.json's host");
        using TestDirectory empty = new();
        Throws<InvalidDataException>(() => ChannelInstaller.ResolveChannelUrl(null, null, empty.Path));

        // The unlisted test channel (#7479): a test setup installs from test, its Custom page starts
        // on test, and a test install keeps following test when setup runs again.
        const string testSetup = "https://cdn.example.test/player/channels/test.json";
        using TestDirectory fresh = new();
        Equal("stable", ChannelInstaller.StartingChannel(fresh.Path, packaged), "a stable setup starts on stable");
        Equal("test", ChannelInstaller.StartingChannel(fresh.Path, testSetup), "a test setup starts on test");
        Equal(testSetup, ChannelInstaller.ResolveChannelUrl(null, testSetup, fresh.Path), "a first install from a test setup");
        PlayerLayout.RecordChannel(fresh.Path, new Uri("https://cdn.example.test/player/"), "test", null);
        Equal("test", PlayerLayout.ReadUpdateSettings(fresh.Path)?.Channel, "update.json keeps test");
        Equal("test", ChannelInstaller.StartingChannel(fresh.Path, packaged), "a test install starts on test");
        Equal(testSetup, ChannelInstaller.ResolveChannelUrl(null, null, fresh.Path), "a test install updates from test");
        True(ChannelInstaller.OffersTestChannel(fresh.Path, packaged), "a test install is offered test");

        // An explicit beta root keeps its channel even with another setup executable.
        using TestDirectory onBeta = new();
        PlayerLayout.RecordChannel(onBeta.Path, new Uri("https://cdn.example.test/player/"), "beta", null);
        Equal("beta", ChannelInstaller.StartingChannel(onBeta.Path, testSetup), "a beta install starts on beta");
        True(ChannelInstaller.OffersTestChannel(onBeta.Path, testSetup), "a test setup offers test over beta");
        False(ChannelInstaller.OffersTestChannel(onBeta.Path, packaged), "a stable setup over beta never shows test");
        return Task.CompletedTask;
    }

    private static Task ChannelsOwnTheirRoots()
    {
        using TestDirectory scratch = new();
        string legacy = Path.Combine(scratch.Path, "Mattekar");
        string test = PlayerLayout.DefaultRootFor("test", legacy);
        string stable = PlayerLayout.DefaultRootFor("stable", legacy);
        string beta = PlayerLayout.DefaultRootFor("beta", legacy);
        Equal(3, new[] { test, stable, beta }.Distinct().Count(), "fresh channels have separate roots");

        Directory.CreateDirectory(legacy);
        PlayerLayout.WriteCurrent(legacy, "beta", "2026.09.27.5");
        PlayerLayout.RecordChannel(legacy, new Uri("http://127.0.0.1/player/"), "stable", null);
        Equal(legacy, PlayerLayout.DefaultRootFor("beta", legacy), "reuse the legacy root with its settings");
        Equal(stable, PlayerLayout.DefaultRootFor("stable", legacy), "a pending legacy switch leaves stable separate");
        Equal(test, PlayerLayout.DefaultRootFor("test", legacy), "test has its own root beside legacy beta");
        Throws<SetupRefusalException>(() => PlayerLayout.RequireChannel(legacy, "test"));
        PlayerLayout.RequireChannel(legacy, "beta");
        return Task.CompletedTask;
    }

    private static async Task LegacyUpdateFollowsInstalledChannel()
    {
        SyntheticRelease beta = new(new Dictionary<string, byte[]> { ["setup/Mattekar.exe"] = [1] },
                                    "2026.09.27.7", channel: "beta");
        using TestDirectory root = new();
        using HttpClient http = new(new FixtureHandler(beta.Hosted, "/player/"));
        PlayerLayout.WriteCurrent(root.Path, "beta", "2026.09.27.5");
        PlayerLayout.WriteUpdateSettings(root.Path, new PlayerLayout.UpdateSettings(
            "http://127.0.0.1/player/", "stable", true, "2026.09.27.7", Convert.ToBase64String(beta.PublicKey)));

        UpdateCheckResult offered = await UpdateCheck.CheckAsync(root.Path, http, UpdateCheck.Budget, CancellationToken.None);
        Equal("beta", offered.Offer?.Pointer.Channel, "a stale stable preference cannot switch a beta install");
        Equal("2026.09.27.7", offered.Offer?.Pointer.Version, "a skip from another channel does not apply");
        Equal("stable", PlayerLayout.ReadUpdateSettings(root.Path)?.Channel, "checking does not write to disk");

        PlayerLayout.WriteCurrent(root.Path, "beta", "2026.09.27.8");
        Equal(null, (await UpdateCheck.CheckAsync(root.Path, http, UpdateCheck.Budget, CancellationToken.None)).Offer,
              "an older build is never offered");
    }

    // A host with only beta published (#7494): the Custom page does not offer Stable, choosing it
    // anyway is a plain refusal before anything downloads, and a stable install keeps playing.
    private static async Task UnpublishedChannelIsNotOffered()
    {
        SyntheticRelease beta = new(new Dictionary<string, byte[]> { ["setup/Mattekar.exe"] = [1] }, "2026.09.27.3",
                                    channel: "beta");
        FixtureHandler host = new(beta.Hosted, "/player/");
        using HttpClient http = new(host);
        Uri loopback = new("http://127.0.0.1/player/");
        ChannelInstaller installer = new(http);

        IReadOnlySet<string> unpublished = await installer.UnpublishedChannelsAsync(
            loopback, ["stable", "beta", PlayerRelease.TestChannel], CancellationToken.None);
        True(unpublished.SetEquals(["stable", PlayerRelease.TestChannel]),
             $"only beta is published, got {string.Join(", ", unpublished)}");
        using (HttpClient offline = new(new FailingHandler()))
        {
            Equal(0, (await new ChannelInstaller(offline).UnpublishedChannelsAsync(
                loopback, ["stable", "beta"], CancellationToken.None)).Count, "an unreachable host hides nothing");
        }

        // --channel stable: the refusal page's message and exit code, and no object fetched.
        ChannelNotPublishedException refused = await ThrowsAsync<ChannelNotPublishedException>(() =>
            installer.FetchAsync(ChannelInstaller.ChannelUrl(loopback, "stable"), beta.PublicKey, CancellationToken.None));
        Equal("Nothing is published on the stable channel yet; choose another channel.", refused.Message, "the refusal");
        Equal(2, MapStageFailurePolicy.ExitCode(refused, callerCancellationRequested: false), "the refusal exit code");
        Equal(0, host.ObjectRequests, "nothing is downloaded");

        // The launch-time check on a stable install says so and plays the installed version.
        using TestDirectory root = new();
        PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.27.1");
        PlayerLayout.RecordChannel(root.Path, loopback, "stable", beta.PublicKey);
        UpdateCheckResult check = await UpdateCheck.CheckAsync(root.Path, http, UpdateCheck.Budget, CancellationToken.None);
        Equal(null, check.Offer, "no offer");
        Contains("nothing is published on the stable channel", check.Reason, "the check's log line");

        await OnUiThread(() =>
        {
            using TestDirectory fresh = new();
            MainWindow window = new(new StartOptions { Root = fresh.Path });
            window.Show(1);
            True(window.StableChannel.IsChecked == true, "a stable setup starts on Stable");
            window.HideUnpublishedChannels(unpublished);
            Equal(Visibility.Collapsed, window.StableChannel.Visibility, "Stable is not offered");
            Equal(true, window.BetaChannel.IsChecked, "the choice moves to Beta");

            // Nothing published anywhere (a wrong host): the page stays, and the install says why.
            MainWindow empty = new(new StartOptions { Root = fresh.Path });
            empty.Show(1);
            empty.HideUnpublishedChannels(new HashSet<string> { "stable", "beta" });
            Equal(Visibility.Visible, empty.StableChannel.Visibility, "every channel stays");
        });
    }
}
