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
        string? overlay = MapSourceIdentityProcess.LastServerOverlay(PlayerLayout.CacheDirectory(root));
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
            MapSourceIdentityProcess source = MapSourceIdentityProcess.ForToolsDirectory(tools);
            if (await source.ComputeWorldSourceAsync(offer.DatDirectory, overlay, ct) != offer.SourceIdentity)
            {
                note("DAT iterations changed since the world update was offered");
                return;
            }
            using HttpClient http = ChannelInstaller.CreateHttpClient();
            ChannelInstaller installer = new(http);
            installer.Progress += (done, total, label) =>
                Dispatcher.InvokeAsync(() => OnDownloadProgress(done, total, label));
            installer.Note += line => Dispatcher.InvokeAsync(() => note(line));

            foreach (WorldComponentEntry entry in offer.Entries)
            {
                try
                {
                    if (entry.Kind == "world-set")
                    {
                        await installer.StageWorldSetAsync(offer.BaseUri, entry, game, null, ct);
                    }
                    else
                    {
                        var terrain = await source.ComputeMapTerrainAsync(offer.DatDirectory, overlay, ct);
                        MapPackProcessValidator validator = new(ResolvePython(tools), Path.Combine(tools, "map", "map_pack.py"));
                        await installer.StageWorldMapAsync(offer.BaseUri, entry, game, null, terrain, validator, ct);
                    }
                    note($"{entry.Kind} activated for DAT iterations {offer.SourceIdentity}");
                }
                catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
                {
                    note($"{entry.Kind} update unavailable: {exception.Message}");
                }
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
