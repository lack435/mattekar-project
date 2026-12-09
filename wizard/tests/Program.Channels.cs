using System.Windows;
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
        Equal("https://cdn.example.test/player/channels/stable.json",
              ChannelInstaller.ResolveChannelUrl(null, packaged, root.Path, "stable"), "choosing stable leaves beta");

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

        // A test setup over a beta install: starts on beta, but Test is offered so a tester can move it.
        using TestDirectory onBeta = new();
        PlayerLayout.RecordChannel(onBeta.Path, new Uri("https://cdn.example.test/player/"), "beta", null);
        Equal("beta", ChannelInstaller.StartingChannel(onBeta.Path, testSetup), "a beta install starts on beta");
        True(ChannelInstaller.OffersTestChannel(onBeta.Path, testSetup), "a test setup offers test over beta");
        False(ChannelInstaller.OffersTestChannel(onBeta.Path, packaged), "a stable setup over beta never shows test");
        return Task.CompletedTask;
    }

    // Leaving beta: the chosen channel's older release is offered as a switch, declining it is
    // remembered for that version, and a newer release on that channel is offered again.
    private static async Task LeavingBetaOffersASwitch()
    {
        SyntheticRelease stable = new(new Dictionary<string, byte[]> { ["setup/Mattekar.exe"] = [1] }, "2026.09.27.3");
        using TestDirectory root = new();
        using HttpClient http = new(new FixtureHandler(stable.Hosted, "/player/"));
        Uri loopback = new("http://127.0.0.1/player/");
        async Task<UpdateCheckResult> Check() =>
            await UpdateCheck.CheckAsync(root.Path, http, UpdateCheck.Budget, CancellationToken.None);

        // Installed 2026.09.27.5 from beta; the player chose stable, which is at .3.
        PlayerLayout.WriteCurrent(root.Path, "beta", "2026.09.27.5");
        PlayerLayout.RecordChannel(root.Path, loopback, "stable", stable.PublicKey);
        UpdateCheckResult offered = await Check();
        Equal(OfferKind.Switch, offered.Offer?.Kind, "an older release on another channel is a switch");
        Equal("beta", offered.Offer?.CurrentChannel, "from the channel the build came from");

        // Declined (kept): not asked again for that version.
        PlayerLayout.WriteUpdateSettings(root.Path, PlayerLayout.ReadUpdateSettings(root.Path)! with
                                         { SkippedVersion = "2026.09.27.3" });
        UpdateCheckResult kept = await Check();
        Equal(null, kept.Offer, "a declined switch is not offered again");
        Contains("declined", kept.Reason, "reason");

        // The same channel is never offered an older release.
        PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.27.5");
        PlayerLayout.WriteUpdateSettings(root.Path, PlayerLayout.ReadUpdateSettings(root.Path)! with { SkippedVersion = null });
        Equal(null, (await Check()).Offer, "older on the same channel is never offered");

        // Stable moving ahead of the installed build is a plain update again.
        PlayerLayout.WriteCurrent(root.Path, "beta", "2026.09.27.2");
        Equal(OfferKind.Update, (await Check()).Offer?.Kind, "newer is an update, whatever the channel");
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
            False(window.ChannelCaption.Text.Contains("stable build"), "the caption no longer promises stable");

            // Nothing published anywhere (a wrong host): the page stays, and the install says why.
            MainWindow empty = new(new StartOptions { Root = fresh.Path });
            empty.Show(1);
            empty.HideUnpublishedChannels(new HashSet<string> { "stable", "beta" });
            Equal(Visibility.Visible, empty.StableChannel.Visibility, "every channel stays");
        });
    }
}
