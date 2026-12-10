using System.Net;
using ACSetupWizard;

internal static partial class Program
{
    // The launch-time check: an offer only for a newer, trusted, unskipped release; every other
    // outcome (and every failure) plays the installed version.
    private static async Task LaunchTimeCheckDecides()
    {
        SyntheticRelease release = new(new Dictionary<string, byte[]> { ["setup/Mattekar.exe"] = [1, 2] },
                                       "2026.09.27.5");
        const string baseUrl = "http://127.0.0.1/player/";
        using TestDirectory root = new();
        using HttpClient http = new(new FixtureHandler(release.Hosted, "/player/"));

        async Task<UpdateCheckResult> Check(HttpClient? client = null, TimeSpan? budget = null) =>
            await UpdateCheck.CheckAsync(root.Path, client ?? http, budget ?? UpdateCheck.Budget,
                                         CancellationToken.None);

        Contains("no update settings", (await Check()).Reason, "no update.json");
        PlayerLayout.RecordChannel(root.Path, new Uri(baseUrl), "stable", release.PublicKey);
        Contains("no installed version", (await Check()).Reason, "no current.json");

        PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.27.4");
        UpdateCheckResult offered = await Check();
        Equal("2026.09.27.5", offered.Offer?.Pointer.Version, "a newer release is offered");
        Equal("2026.09.27.4", offered.Offer?.Current, "against the installed version");

        PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.27.5");
        Contains("up to date", (await Check()).Reason, "same version");
        PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.27.9");
        Equal(null, (await Check()).Offer, "never offers an older release");

        PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.27.4");
        PlayerLayout.UpdateSettings settings = PlayerLayout.ReadUpdateSettings(root.Path)!;
        PlayerLayout.WriteUpdateSettings(root.Path, settings with { SkippedVersion = "2026.09.27.5" });
        Contains("skipped", (await Check()).Reason, "a skipped version");
        PlayerLayout.WriteUpdateSettings(root.Path, settings with { Checks = false });
        Contains("checks are off", (await Check()).Reason, "checks off");
        PlayerLayout.WriteUpdateSettings(root.Path, settings);

        // Offline, slow, and untrusted servers all play the installed version.
        using (HttpClient offline = new(new FailingHandler()))
        {
            UpdateCheckResult result = await Check(offline);
            Equal(null, result.Offer, "offline");
            Contains("cannot check", result.Reason, "offline reason");
        }
        using (HttpClient slow = new(new SlowHandler()))
        {
            var watch = System.Diagnostics.Stopwatch.StartNew();
            UpdateCheckResult result = await Check(slow, TimeSpan.FromMilliseconds(300));
            Contains("did not answer", result.Reason, "slow server");
            True(watch.Elapsed < TimeSpan.FromSeconds(5), "the budget bounds the wait");
        }
        SyntheticRelease impostor = new(new Dictionary<string, byte[]> { ["setup/Mattekar.exe"] = [1] },
                                        "2026.09.27.6");
        using (HttpClient forged = new(new FixtureHandler(impostor.Hosted, "/player/")))
        {
            UpdateCheckResult result = await Check(forged);
            Equal(null, result.Offer, "a pointer signed with another key");
            Contains("different key", result.Reason, "untrusted reason");
        }
        // A recorded key is honored only for a loopback channel.
        PlayerLayout.WriteUpdateSettings(root.Path, settings with { BaseUrl = "https://cdn.example.test/player/" });
        Equal(null, (await Check()).Offer, "no override key for a hosted channel");
    }

    private static Task VersionSetupFindsItsRoot()
    {
        Equal(@"C:\Users\p\AppData\Local\Mattekar",
              PlayerLayout.RootOfVersionSetup(@"C:\Users\p\AppData\Local\Mattekar\versions\2026.09.27.4\setup\"),
              "a version's own setup");
        Equal(null, PlayerLayout.RootOfVersionSetup(@"C:\Downloads\MattekarSetup\"), "a downloaded setup");
        Equal(null, PlayerLayout.RootOfVersionSetup(@"C:\M\versions\latest\setup"), "not a version folder");
        return Task.CompletedTask;
    }

    private static async Task LaunchTimeCheckWaitsForSlowPointer()
    {
        SyntheticRelease release = new(new Dictionary<string, byte[]> { ["setup/Mattekar.exe"] = [1, 2] },
                                       "2026.09.27.5");
        byte[] pointer = release.Hosted["channels/stable.json"];
        await using ScriptedHttpServer server = new(
        [
            async (request, stream) =>
            {
                Equal("/channels/stable.json", request.Target, "the launcher's channel pointer");
                await Task.Delay(TimeSpan.FromSeconds(4));
                await WriteHeadersAsync(stream, "200 OK", pointer.Length, "\"pointer\"");
                await stream.WriteAsync(pointer);
            },
        ]);
        using TestDirectory root = new();
        PlayerLayout.RecordChannel(root.Path, new Uri(server.BaseUrl), "stable", release.PublicKey);
        PlayerLayout.WriteCurrent(root.Path, "stable", "2026.09.27.4");
        using HttpClient http = ChannelInstaller.CreateHttpClient();
        using HttpClient stalled = new(new UnresponsiveHandler());
        Task<UpdateCheckResult> answered = UpdateCheck.CheckAsync(root.Path, http, UpdateCheck.Budget,
            CancellationToken.None);
        Task<UpdateCheckResult> unanswered = UpdateCheck.CheckAsync(root.Path, stalled, UpdateCheck.Budget,
            CancellationToken.None);
        UpdateCheckResult[] checks = await Task.WhenAll(answered, unanswered).WaitAsync(TimeSpan.FromSeconds(8));

        Equal(release.Version, checks[0].Offer?.Pointer.Version, "offer the release after a four-second response");
        Contains("first attempt", checks[0].Reason, "log which attempt answered");
        Equal(null, checks[1].Offer, "a stalled server lets the player launch the installed version");
        Contains("did not answer", checks[1].Reason, "the launch budget ends the stalled check");
    }

    private sealed class FailingHandler : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct) =>
            Task.FromException<HttpResponseMessage>(new HttpRequestException("No such host is known."));
    }

    private sealed class SlowHandler : HttpMessageHandler
    {
        protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct)
        {
            await Task.Delay(TimeSpan.FromSeconds(30), ct);
            return new HttpResponseMessage(HttpStatusCode.OK) { RequestMessage = request };
        }
    }

    private sealed class UnresponsiveHandler : HttpMessageHandler
    {
        private readonly TaskCompletionSource<HttpResponseMessage> _response =
            new(TaskCreationOptions.RunContinuationsAsynchronously);

        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken ct) =>
            _response.Task;

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                _response.TrySetCanceled();
            }
            base.Dispose(disposing);
        }
    }
}
