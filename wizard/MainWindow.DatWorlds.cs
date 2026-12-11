using System.Diagnostics;
using System.IO;
using System.Net.Http;

namespace ACSetupWizard;

public partial class MainWindow
{
    private async Task StageLocalWorldMapsAsync(string tools, string game, string cache, CancellationToken ct)
    {
        string script = Path.Combine(tools, "map", "local_world_maps.py");
        if (!File.Exists(script))
        {
            return;
        }
        try
        {
            ProcessStartInfo start = new() { FileName = ResolvePython(tools), WorkingDirectory = game };
            start.ArgumentList.Add(script);
            start.ArgumentList.Add("--game");
            start.ArgumentList.Add(game);
            start.ArgumentList.Add("--cache");
            start.ArgumentList.Add(cache);
            BoundedProcessResult result = await BoundedProcessRunner.RunAsync(
                start, 64 * 1024, 64 * 1024, TimeSpan.FromMinutes(5), "local world map generation", ct);
            foreach (string line in result.StandardOutput.Split('\n', StringSplitOptions.TrimEntries | StringSplitOptions.RemoveEmptyEntries))
            {
                Dispatcher.Invoke(() => Log(line));
            }
            if (result.ExitCode != 0)
            {
                Dispatcher.Invoke(() => Log($"[local map] warning: exit {result.ExitCode}. {result.StandardError.Trim()}"));
            }
        }
        catch (Exception error) when (error is not OperationCanceledException)
        {
            Dispatcher.Invoke(() => Log($"[local map] warning: {error.Message}"));
        }
    }

    private async Task StageExtraDatWorldsAsync(ChannelInstaller installer, Uri baseUri,
        IReadOnlyList<WorldComponentEntry> catalog, string tools, string game, string? previousGame,
        PlayerLayout.UpdateSettings? settings, string dat, CancellationToken ct)
    {
        var configured = settings?.DatFolders ?? [];
        PlayerDatFolder? previousDefault = PlayerDatFolders.Default(configured);
        string defaultId = previousDefault?.Id ?? PlayerDatFolders.LegacyId;
        PlayerDatFolder[] folders = [new(defaultId, previousDefault?.Name ?? "Game data", dat),
            .. configured.Where(folder => folder.Id != defaultId)];
        DatWorldInput[] inputs = DatFolderSlots.WorldInputs(Root, tools, folders, defaultId).Distinct().ToArray();
        int overlayCount = inputs.Count(input => input.Overlay is not null);
        int overlayNumber = 0;
        foreach (DatWorldInput input in inputs)
        {
            if (input.Overlay is null && DatFolderSlots.SamePath(input.DatDirectory, dat))
            {
                continue;
            }
            if (input.Overlay is string overlay)
            {
                string cache = PlayerLayout.CacheDirectory(Root);
                int result = await RunContentPassAsync(tools, cache, input.DatDirectory, ct, new(false, overlay),
                    $"Server overlay {++overlayNumber} of {overlayCount}");
                ct.ThrowIfCancellationRequested();
                if (result != 0)
                {
                    Log($"[wizard] could not refresh patched Local content in {input.Overlay}; the base slot is ready");
                }
            }
            await StageCatalogWorldAsync(installer, baseUri, tools, game, previousGame, input, catalog, null, Log, ct);
        }
    }

    private async Task StageNewDatWorldAsync(string tools, string dat, PlayerLayout.UpdateSettings settings,
        CancellationToken ct)
    {
        try
        {
            Uri baseUri = new(settings.BaseUrl, UriKind.Absolute);
            byte[]? recordedKey = settings.TrustKey is null ? null : Convert.FromBase64String(settings.TrustKey);
            byte[] key = ChannelInstaller.TrustedKey(baseUri, recordedKey);
            using HttpClient http = ChannelInstaller.CreateHttpClient();
            ChannelInstaller installer = new(http);
            var catalog = await installer.FetchWorldComponentsAsync(baseUri, settings.Channel, key, ct);
            string game = Path.Combine(Path.GetDirectoryName(tools)!, "game");
            await StageCatalogWorldAsync(installer, baseUri, tools, game, null, new(dat, null), catalog, null, Log, ct);
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception)
            || exception is HttpRequestException or FormatException)
        {
            Log($"[wizard] world components unavailable for {dat}. {exception.Message}");
        }
    }

    private static async Task StageCatalogWorldAsync(ChannelInstaller installer, Uri baseUri, string tools,
        string game, string? previousGame, DatWorldInput input, IReadOnlyList<WorldComponentEntry> catalog,
        string? offeredSource, Action<string> note, CancellationToken ct)
    {
        if (catalog.Count == 0 && previousGame is null)
        {
            return;
        }
        try
        {
            MapSourceIdentityProcess observation = MapSourceIdentityProcess.ForToolsDirectory(tools);
            string source = await observation.ComputeWorldSourceAsync(input.DatDirectory, input.Overlay, ct);
            if (offeredSource is not null && source != offeredSource)
            {
                note($"DAT iterations for {input.DatDirectory} changed after the update check.");
                return;
            }
            await StageCatalogComponentsAsync(installer, baseUri, tools, game, previousGame,
                input, observation, source, catalog, note, ct);
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
        {
            note($"World components unavailable for {input.DatDirectory}. {exception.Message}");
        }
    }

    private static async Task StageCatalogComponentsAsync(ChannelInstaller installer, Uri baseUri, string tools,
        string game, string? previousGame, DatWorldInput input, MapSourceIdentityProcess observation,
        string source, IReadOnlyList<WorldComponentEntry> catalog, Action<string> note, CancellationToken ct)
    {
        WorldComponentEntry? worldSet = catalog.SingleOrDefault(entry =>
            entry.Kind == "world-set" && entry.SourceIdentity == source);
        bool worldSetReady = false;
        try
        {
            if (worldSet is not null)
            {
                await installer.StageWorldSetAsync(baseUri, worldSet, game, previousGame, ct);
                worldSetReady = true;
                note($"World set ready for DAT iterations {source}.");
            }
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
        {
            note($"World set unavailable for DAT iterations {source}. {exception.Message}");
        }
        if (!worldSetReady && previousGame is not null)
        {
            try
            {
                await installer.RetainWorldSetAsync(baseUri, source, game, previousGame, ct);
            }
            catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
            {
                note($"Could not retain the world set for DAT iterations {source}. {exception.Message}");
            }
        }

        WorldComponentEntry? map = catalog.SingleOrDefault(entry =>
            entry.Kind == "world-map" && entry.SourceIdentity == source);
        if (map is null && previousGame is null)
        {
            return;
        }
        MapPackProcessValidator validator = new(ResolvePython(tools), Path.Combine(tools, "map", "map_pack.py"));
        Task<(string Terrain, string Control)> ObserveTerrain() =>
            observation.ComputeMapTerrainAsync(input.DatDirectory, input.Overlay, ct);
        try
        {
            if (map is not null)
            {
                await installer.StageWorldMapAsync(baseUri, map, game, previousGame, await ObserveTerrain(), validator, ct);
                note($"Map pack ready for DAT iterations {source}.");
                return;
            }
        }
        catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
        {
            note($"Map pack unavailable for DAT iterations {source}. {exception.Message}");
        }
        if (previousGame is not null)
        {
            try
            {
                await installer.RetainWorldMapAsync(baseUri, game, previousGame, source, ObserveTerrain, validator, ct);
            }
            catch (Exception exception) when (ChannelInstaller.IsWorldComponentFailure(exception))
            {
                note($"Could not retain the map pack for DAT iterations {source}. {exception.Message}");
            }
        }
    }
}
