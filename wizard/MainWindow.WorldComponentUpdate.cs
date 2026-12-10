using System.IO;
using System.Net.Http;

namespace ACSetupWizard;

public partial class MainWindow
{
    private async Task RunWorldComponentUpdateAsync(string root, WorldComponentOffer offer, Action<string> note)
    {
        if (!WantsWorldComponentUpdate())
        {
            note("playing with the installed world content");
            return;
        }

        string version = PlayerLayout.VersionDirectory(root, offer.Version);
        string tools = Path.Combine(version, "tools");
        string game = Path.Combine(version, "game");
        using CancellationTokenSource cancellation = new(MapStageTimeout);
        _cts = cancellation;
        _running = true;
        if (!Headless)
        {
            Title = "Updating world content";
            RunHeading.Text = "Updating world content";
            RunIntro.Text = "Mattekar is downloading updated world content. The game starts when it finishes.";
            Show(RunStep);
            base.Show();
        }

        try
        {
            CancellationToken ct = cancellation.Token;
            using HttpClient http = ChannelInstaller.CreateHttpClient();
            ChannelInstaller installer = new(http);
            installer.Progress += (done, total, label) =>
                Dispatcher.InvokeAsync(() => OnDownloadProgress(done, total, label));
            installer.Note += line => Dispatcher.InvokeAsync(() => note(line));

            foreach (WorldComponentCandidate candidate in offer.Candidates)
            {
                await StageCatalogWorldAsync(installer, offer.BaseUri, tools, game, null, candidate.Input,
                    candidate.Entries, candidate.SourceIdentity, note, ct);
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

    private bool WantsWorldComponentUpdate()
    {
        if (Headless)
        {
            return PresetUpdateAnswer() == UpdateAnswer.Update;
        }
        CodexDialog prompt = WorldComponentUpdatePrompt();
        prompt.ShowDialog();
        return prompt.Choice == "yes";
    }

    internal static CodexDialog WorldComponentUpdatePrompt()
    {
        CodexDialog prompt = CodexDialog.Question("Mattekar update", "A world update is available",
            "Mattekar found updated content for your world.", "Update and play", "Play now");
        prompt.Topmost = true;
        return prompt;
    }

    private static CodexDialog StopWorldComponentUpdateDialog() => CodexDialog.Question(
        "Mattekar update", "Stop the world update?", "Mattekar will start with your installed world content.",
        "Stop and play", "Keep updating");
}
