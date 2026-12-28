using System.IO;
using System.Net.Http;

namespace ACSetupWizard;

public partial class MainWindow
{
    private async Task RunWorldComponentUpdateAsync(string root, WorldComponentOffer offer, Action<string> note)
    {
        string version = PlayerLayout.VersionDirectory(root, offer.Version);
        string tools = Path.Combine(version, "tools");
        string game = Path.Combine(version, "game");
        if (!await WantsWorldComponentUpdateAsync(offer, game, note))
        {
            note("playing with the installed world content");
            return;
        }

        using CancellationTokenSource cancellation = new(MapStageTimeout);
        _cts = cancellation;
        _running = true;
        if (!Headless)
        {
            ShowWorldComponentUpdate();
            base.Show();
        }

        try
        {
            CancellationToken ct = cancellation.Token;
            using HttpClient http = ChannelInstaller.CreateHttpClient();
            ChannelInstaller installer = new(http);
            installer.Progress += progress => Dispatcher.InvokeAsync(() => OnDownloadProgress(progress));
            installer.Note += line => Dispatcher.InvokeAsync(() => note(line));

            string cacheDirectory = PlayerLayout.CacheDirectory(root);
            foreach (WorldComponentCandidate candidate in offer.Candidates)
            {
                await StageCatalogWorldAsync(installer, offer.BaseUri, tools, game, null, cacheDirectory,
                    isRepair: false, candidate.Input, candidate.Entries, candidate.SourceIdentity, note, ct);
            }
            // Only once every new set is active: until then an old one may still be needed.
            if (offer.SourcesInUse is IReadOnlySet<string> sources && offer.Candidates.SelectMany(candidate => candidate.Entries)
                    .Where(entry => entry.Kind == "world-set")
                    .All(entry => ChannelInstaller.ReadActiveWorldComponentDigest(game, entry) == entry.ManifestSha256))
            {
                ChannelInstaller.RemoveUnusedWorldSets(game, sources, note);
            }
        }
        catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
        {
            note("world update stopped; starting the game");
        }
        finally
        {
            _running = false;
            _cts = null;
        }
    }

    internal void ShowWorldComponentUpdate()
    {
        Title = "Updating world content";
        RunHeading.Text = "Updating world content";
        RunIntro.Text = "Mattekar is downloading updated world content. The game starts when it finishes.";
        Show(RunStep);
    }

    private async Task<bool> WantsWorldComponentUpdateAsync(WorldComponentOffer offer, string game, Action<string> note)
    {
        if (Headless)
        {
            return PresetUpdateAnswer() == UpdateAnswer.Update;
        }
        IReadOnlyDictionary<string, long> sizes;
        using (CancellationTokenSource budget = new(WorldComponentSummary.SizeBudget))
        using (HttpClient http = ChannelInstaller.CreateHttpClient())
        {
            sizes = await WorldComponentSummary.DownloadSizesAsync(new ChannelInstaller(http), offer, game, budget.Token);
        }
        IReadOnlyList<WorldComponentLine> lines = WorldComponentSummary.Lines(offer, sizes);
        string message = WorldComponentSummary.Describe(lines);
        note($"world update prompt: {WorldComponentSummary.LogText(message)}");
        CodexDialog prompt = WorldComponentUpdatePrompt(message);
        prompt.ShowDialog();
        return prompt.Choice == "yes";
    }

    internal static CodexDialog WorldComponentUpdatePrompt(string message)
    {
        CodexDialog prompt = CodexDialog.Question("Mattekar update", "A world update is available",
            message, "Update and play", "Play now");
        prompt.Topmost = true;
        return prompt;
    }

    private static CodexDialog StopWorldComponentUpdateDialog() => CodexDialog.Question(
        "Mattekar update", "Stop the world update?", "Mattekar will start with your installed world content.",
        "Stop and play", "Keep updating");
}
