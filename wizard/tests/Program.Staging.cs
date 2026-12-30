using System.Collections.Concurrent;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using ACSetupWizard;

internal static partial class Program
{
    private static async Task MapSourceCacheReusesVerifiedInputsAsync()
    {
        using TestDirectory dat = new();
        using TestDirectory cache = new();
        // This is how DatPipe derives the retail source identity from its canonical basis.
        const string basis = "{\"fixture\":true}";
        using JsonDocument document = JsonDocument.Parse(basis);
        MapSourceObservation observation = new()
        {
            Schema = MapSourceIdentityProcess.ObservationSchema,
            SourceIdentitySha256 = Sha256(Encoding.ASCII.GetBytes(basis + "\n")),
            Basis = document.RootElement.Clone(),
            World = document.RootElement.Clone(),
        };
        FixtureMapSource source = new(observation);
        string datFile = Path.Combine(dat.Path, "client_cell_1.dat");
        await File.WriteAllTextAsync(datFile, "dat");
        string datKey = Sha256("dat"u8.ToArray());
        string toolKey = Sha256("datpipe"u8.ToArray());
        string fingerprint = datKey + ":" + toolKey;
        string cacheFile = Path.Combine(cache.Path, MapSourceIdentityCache.CacheFileName);

        Task<MapSourceObservation> Observe(string key, MapSourceIdentityCache.InputSnapshot? before) =>
            new MapSourceIdentityCache(source, cache.Path, key, before, _ => { })
                .ComputeAsync(dat.Path, CancellationToken.None);
        MapSourceIdentityCache.InputSnapshot? Snapshot(bool includeLastServerOverlay = true) =>
            MapSourceIdentityCache.CaptureInputs(dat.Path, cache.Path, includeLastServerOverlay);

        await Observe(fingerprint, Snapshot());
        MapSourceObservation reused = await Observe(fingerprint, Snapshot());
        Equal(1, source.Calls, "identical inputs reuse the observation across Setup instances");
        Equal(observation.SourceIdentitySha256, reused.SourceIdentitySha256, "cached observation identity");

        await File.WriteAllTextAsync(cacheFile, "{");
        await Observe(fingerprint, Snapshot());
        Equal(2, source.Calls, "a corrupt cache falls back to a full observation");
        await Observe(datKey + ":" + Sha256("new executable"u8.ToArray()), Snapshot());
        Equal(3, source.Calls, "changed DatPipe bytes require a new observation");

        MapSourceIdentityCache.InputSnapshot? before = Snapshot();
        await File.AppendAllTextAsync(datFile, " updated during setup");
        string newFingerprint = Sha256("different DAT or overlay"u8.ToArray()) + ":" + toolKey;
        await Observe(newFingerprint, before);
        await Observe(newFingerprint, Snapshot());
        Equal(5, source.Calls, "a change during setup must not bless the stale fingerprint");
        await Observe(newFingerprint, Snapshot());
        Equal(5, source.Calls, "a stable observation after the change warms the cache");

        string overlayRoot = Path.Combine(cache.Path, "dat-overlay");
        string marker = Path.Combine(overlayRoot, "last-server");
        string overlay = Directory.CreateDirectory(Path.Combine(overlayRoot, "legacy_9000")).FullName;
        string patch = Path.Combine(overlay, "client_cell_1.ovl");
        await File.WriteAllTextAsync(marker, "legacy_9000");
        await File.WriteAllTextAsync(patch, "server patch");

        string baseFingerprint = datKey + ":" + Sha256("base tool"u8.ToArray());
        var baseBefore = Snapshot(includeLastServerOverlay: false);
        await File.AppendAllTextAsync(patch, " changed during base export");
        await Observe(baseFingerprint, baseBefore);
        await Observe(baseFingerprint, Snapshot(includeLastServerOverlay: false));
        Equal(6, source.Calls, "the base map warms and reuses its cache with a changing legacy overlay");

        var overlayBefore = Snapshot();
        await File.AppendAllTextAsync(patch, " changed during legacy export");
        await Observe(baseFingerprint, overlayBefore);
        Equal(7, source.Calls, "the legacy map still rejects reuse when its overlay changes");

        const string nonAsciiKey = "caf\u00e9_9000";
        Directory.CreateDirectory(Path.Combine(overlayRoot, nonAsciiKey));
        await File.WriteAllTextAsync(marker, nonAsciiKey);
        True(MapSourceIdentityProcess.LastServerOverlay(cache.Path) is null,
            "Setup and the processor both ignore non-ASCII overlay markers");
    }

    private sealed class FixtureMapSource(MapSourceObservation observation) : IMapSourceIdentityProvider
    {
        public int Calls { get; private set; }

        public Task<MapSourceObservation> ComputeAsync(string datDirectory, CancellationToken ct)
        {
            ct.ThrowIfCancellationRequested();
            Calls++;
            return Task.FromResult(observation);
        }
    }

    private static async Task ProcessValidatorMapsResultsAsync()
    {
        using TestDirectory files = new();
        string helper = System.IO.Path.Combine(files.Path, "map-validator-helper");
        string pack = System.IO.Path.Combine(files.Path, "pack.bin");
        string identity = System.IO.Path.Combine(files.Path, "identity.json");
        await File.WriteAllTextAsync(helper, "helper", Encoding.ASCII);
        await File.WriteAllTextAsync(identity, "identity", Encoding.ASCII);
        string executable = Environment.ProcessPath
            ?? throw new InvalidOperationException("test process path is unavailable");
        MapPackProcessValidator validator = new(executable, helper);

        await File.WriteAllTextAsync(pack, "valid", Encoding.ASCII);
        await validator.ValidateAsync(pack, identity, CancellationToken.None);

        await File.WriteAllTextAsync(pack, "invalid", Encoding.ASCII);
        await ThrowsAsync<InvalidDataException>(() =>
            validator.ValidateAsync(pack, identity, CancellationToken.None));

        await File.WriteAllTextAsync(pack, "transient", Encoding.ASCII);
        await ThrowsAsync<IOException>(() =>
            validator.ValidateAsync(pack, identity, CancellationToken.None));

        await File.WriteAllTextAsync(pack, "crash", Encoding.ASCII);
        await ThrowsAsync<IOException>(() =>
            validator.ValidateAsync(pack, identity, CancellationToken.None));

        await File.WriteAllTextAsync(pack, "flood", Encoding.ASCII);
        await ThrowsAsync<IOException>(() =>
            validator.ValidateAsync(pack, identity, CancellationToken.None));

        await File.WriteAllTextAsync(pack, "sleep", Encoding.ASCII);
        using CancellationTokenSource cancellation = new(TimeSpan.FromMilliseconds(100));
        await ThrowsAsync<OperationCanceledException>(() =>
            validator.ValidateAsync(pack, identity, cancellation.Token));
    }

    private static async Task RealValidatorStagesFixtureAsync()
    {
        string repoRoot = FindRepoRoot();
        string fixtureRoot = System.IO.Path.Combine(repoRoot, "tests", "fixtures", "map");
        byte[] pack = await File.ReadAllBytesAsync(
            System.IO.Path.Combine(fixtureRoot, "synthetic.acmap"));
        byte[] identity = await File.ReadAllBytesAsync(
            System.IO.Path.Combine(fixtureRoot, "synthetic.identity.json"));
        using JsonDocument identityDocument = JsonDocument.Parse(identity);
        string sourceIdentity = identityDocument.RootElement
            .GetProperty("source_identity")
            .GetProperty("sha256")
            .GetString()
            ?? throw new InvalidDataException("fixture source identity is missing");

        using TestDirectory install = new();
        using TestDirectory import = new();
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(import.Path,
                MapArtifactDownloader.OfflineVolumeFileName("pack", 0)), pack);
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(import.Path,
                MapArtifactDownloader.OfflineVolumeFileName("identity", 0)), identity);
        MapArtifactManifest manifest = Manifest("https://example.invalid/", pack, identity);
        manifest.SourceIdentitySha256 = sourceIdentity;

        using HttpClient http = new();
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        string python = Environment.GetEnvironmentVariable("MATTEKAR_TEST_PYTHON") ?? "py";
        MapPackProcessValidator validator = new(
            python, System.IO.Path.Combine(repoRoot, "tools", "map", "map_pack.py"));
        MapArtifactStage stage = await downloader.StageOfflineImportAsync(
            manifest, import.Path, install.Path, validator, CancellationToken.None);
        SequenceEqual(pack, await File.ReadAllBytesAsync(stage.PackPath),
            "real-validator staged pack");
        SequenceEqual(identity, await File.ReadAllBytesAsync(stage.IdentityPath),
            "real-validator staged identity");

        MapPackProcessValidator unavailableValidator = new(
            python, System.IO.Path.Combine(repoRoot, "tools", "map", "missing-validator.py"));
        await ThrowsAsync<FileNotFoundException>(() => downloader.StageOfflineImportAsync(
            manifest, import.Path, install.Path, unavailableValidator, CancellationToken.None));
        True(Directory.Exists(ReadyPath(install.Path, manifest)),
            "transient real-adapter failure must retain ready staging");

        using CancellationTokenSource cancelled = new();
        cancelled.Cancel();
        await ThrowsAsync<OperationCanceledException>(() => downloader.StageOfflineImportAsync(
            manifest, import.Path, install.Path, validator, cancelled.Token));
        True(Directory.Exists(ReadyPath(install.Path, manifest)),
            "cancelled real-adapter reuse must retain ready staging");

        using TestDirectory downloadInstall = new();
        // Exercise a nested version's game directory near the Windows path limit.
        string nestedGame = Path.Combine(downloadInstall.Path,
            new string('r', 150 - downloadInstall.Path.Length - 1));
        using HttpClient downloadHttp = new(new TimeoutThenSuccessHandler(pack, identity));
        MapArtifactDownloader download = new(downloadHttp, _ => long.MaxValue);
        MapArtifactStage downloaded = await download.StageDownloadAsync(
            manifest, nestedGame, new LegacyPathValidator(validator), CancellationToken.None);
        SequenceEqual(pack, await File.ReadAllBytesAsync(downloaded.PackPath),
            "real-validator downloaded pack");

        byte[] corruptPack = pack.ToArray();
        corruptPack[^1] ^= 0x5a;
        JsonNode corruptIdentityNode = JsonNode.Parse(identity)
            ?? throw new InvalidDataException("fixture identity did not parse");
        corruptIdentityNode["pack"]!["sha256"] = Sha256(corruptPack);
        byte[] corruptIdentity = Encoding.ASCII.GetBytes(corruptIdentityNode.ToJsonString());
        using TestDirectory corruptImport = new();
        using TestDirectory corruptInstall = new();
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(corruptImport.Path,
                MapArtifactDownloader.OfflineVolumeFileName("pack", 0)), corruptPack);
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(corruptImport.Path,
                MapArtifactDownloader.OfflineVolumeFileName("identity", 0)), corruptIdentity);
        MapArtifactManifest corruptManifest = Manifest(
            "https://example.invalid/", corruptPack, corruptIdentity);
        corruptManifest.SourceIdentitySha256 = sourceIdentity;
        await ThrowsAsync<InvalidDataException>(() => downloader.StageOfflineImportAsync(
            corruptManifest, corruptImport.Path, corruptInstall.Path, validator,
            CancellationToken.None));
        False(Directory.Exists(ReadyPath(corruptInstall.Path, corruptManifest)),
            "confirmed-invalid real-adapter pair must be removed");
    }

    // Enforce MAX_PATH even on a test machine that has enabled long paths.
    private sealed class LegacyPathValidator(IMapPairValidator inner) : IMapPairValidator
    {
        public Task ValidateAsync(string packPath, string identityPath, CancellationToken cancellationToken)
        {
            True(packPath.Length < InstallPathLimit.MaxPath, "map pack fits in a legacy Windows path");
            True(identityPath.Length < InstallPathLimit.MaxPath, "map identity fits in a legacy Windows path");
            return inner.ValidateAsync(packPath, identityPath, cancellationToken);
        }
    }

    private static Task MapStageFailureExitCodes()
    {
        Equal(-1, MapStageFailurePolicy.ExitCode(
            new OperationCanceledException(), callerCancellationRequested: true),
            "caller cancellation exit");
        Equal(-1, MapStageFailurePolicy.ExitCode(
            new AggregateException(
                new OperationCanceledException(), new IOException("rollback failed")),
            callerCancellationRequested: true),
            "caller cancellation wrapped by rollback failure exit");
        Equal(1, MapStageFailurePolicy.ExitCode(
            new OperationCanceledException(), callerCancellationRequested: false),
            "non-caller cancellation exit");
        Equal(1, MapStageFailurePolicy.ExitCode(
            new IOException("transient"), callerCancellationRequested: false),
            "transient failure exit");
        Equal(2, MapStageFailurePolicy.ExitCode(
            new InvalidDataException("invalid"), callerCancellationRequested: false),
            "invalid input exit");
        Equal(2, MapStageFailurePolicy.ExitCode(
            new FileNotFoundException("missing"), callerCancellationRequested: false),
            "missing configured input exit");
        return Task.CompletedTask;
    }

    private static async Task InheritedPipeDeadlineIsBoundedAsync()
    {
        using TestDirectory files = new();
        string pidPath = System.IO.Path.Combine(files.Path, "grandchild.pid");
        string executable = Environment.ProcessPath
            ?? throw new InvalidOperationException("test process path is unavailable");
        ProcessStartInfo start = new()
        {
            FileName = executable,
            WorkingDirectory = files.Path,
        };
        start.ArgumentList.Add("bounded-pipe-parent");
        start.ArgumentList.Add(pidPath);
        Stopwatch elapsed = Stopwatch.StartNew();
        try
        {
            try
            {
                await BoundedProcessRunner.RunAsync(start,
                    maximumStandardOutputCharacters: 1024,
                    maximumStandardErrorCharacters: 1024,
                    maximumDuration: TimeSpan.FromMilliseconds(200),
                    label: "synthetic inherited-pipe helper",
                    cancellationToken: CancellationToken.None);
                throw new InvalidOperationException("the process pipe deadline did not expire");
            }
            catch (Exception error) when (error is TimeoutException && ChannelInstaller.IsWorldComponentFailure(error))
            {
                // The same deadline exception is recoverable when an optional world component uses datpipe.
            }
            True(elapsed.Elapsed < TimeSpan.FromSeconds(2),
                "inherited pipe handles must not extend the compiled deadline");
        }
        finally
        {
            await KillRecordedChildAsync(pidPath);
        }
    }

    // #8492: setup stayed up, idle, after a finished update. A process the content processor started
    // can hold its output pipes after it exits; setup must not wait on them without limit.
    private static async Task ProcessorOutputDrainIsBoundedAsync()
    {
        using TestDirectory files = new();
        string tools = System.IO.Path.Combine(files.Path, "tools");
        string pidPath = System.IO.Path.Combine(files.Path, "grandchild.pid");
        string executable = Environment.ProcessPath
            ?? throw new InvalidOperationException("test process path is unavailable");
        PackRunner runner = new() { OutputDrainBound = TimeSpan.FromMilliseconds(500) };
        List<string> lines = new();
        runner.Line += line => { lock (lines) lines.Add(line); };
        Stopwatch elapsed = Stopwatch.StartNew();
        try
        {
            int rc = await runner.RunInPlaceAsync(executable, tools, files.Path, files.Path, CancellationToken.None);
            Equal(0, rc, "the processor's own exit code");
            // The pipe holder lives 5 s.
            True(elapsed.Elapsed < TimeSpan.FromSeconds(4), "a held output pipe must not hold setup");
            lock (lines)
            {
                True(lines.Any(line => line.Contains("still holds its output", StringComparison.Ordinal)),
                     "the log says why setup went on");
                True(lines.Contains("[wizard] processor exit: 0"), "the exit is logged");
            }
        }
        finally
        {
            await KillRecordedChildAsync(pidPath);
        }
    }

    private static async Task ExitWatchdogEndsAndLogsAsync()
    {
        using TestDirectory files = new();
        string log = System.IO.Path.Combine(files.Path, "update-check.log");
        TaskCompletionSource<int> ended = new(TaskCreationOptions.RunContinuationsAsynchronously);
        Thread watchdog = ExitWatchdog.Arm(10, TimeSpan.FromMilliseconds(50), log, code => ended.TrySetResult(code));
        True(watchdog.IsBackground, "the watchdog never keeps setup up itself");
        Equal(10, await ended.Task.WaitAsync(TimeSpan.FromSeconds(5)), "it ends with the requested exit code");
        Contains("still running", await File.ReadAllTextAsync(log), "the update log says it fired");
    }

    private static async Task KillRecordedChildAsync(string pidPath)
    {
        if (File.Exists(pidPath)
            && int.TryParse(await File.ReadAllTextAsync(pidPath), out int childId))
        {
            try
            {
                using Process child = Process.GetProcessById(childId);
                if (!child.HasExited)
                {
                    child.Kill(entireProcessTree: true);
                    await child.WaitForExitAsync();
                }
            }
            catch (ArgumentException)
            {
            }
            catch (InvalidOperationException)
            {
            }
        }
    }

    // #7304: Windows throttled setup's windowless children onto a hybrid CPU's efficiency cores;
    // the runner opts each child out, and the child reports what it sees.
    private static async Task BoundedProcessRunsAtFullSpeedAsync()
    {
        string executable = Environment.ProcessPath
            ?? throw new InvalidOperationException("test process path is unavailable");
        ProcessStartInfo start = new() { FileName = executable };
        start.ArgumentList.Add("throttling-probe");
        BoundedProcessResult result = await BoundedProcessRunner.RunAsync(
            start, 1024, 1024, TimeSpan.FromSeconds(30), "throttling probe",
            CancellationToken.None);
        if (result.ExitCode == ThrottlingProbeUnsupported)
        {
            return; // this Windows cannot report ProcessPowerThrottling
        }
        Equal(0, result.ExitCode, "the child runs with execution-speed throttling off");
    }

    private const int ThrottlingProbeUnsupported = 4;

    [StructLayout(LayoutKind.Sequential)]
    private struct ProbeThrottlingState
    {
        public uint Version;
        public uint ControlMask;
        public uint StateMask;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool GetProcessInformation(IntPtr process, int informationClass,
        ref ProbeThrottlingState information, uint size);

    /// <summary>The child side: 0 once its own execution-speed throttling is explicitly off
    /// (polled for 5 s, as the parent opts it out just after it starts), 3 if it never is.</summary>
    private static async Task<int> ThrottlingProbeAsync()
    {
        Stopwatch elapsed = Stopwatch.StartNew();
        using Process self = Process.GetCurrentProcess();
        while (true)
        {
            ProbeThrottlingState state = new() { Version = 1 };
            if (!GetProcessInformation(self.Handle, 4, ref state,
                (uint)Marshal.SizeOf<ProbeThrottlingState>()))
            {
                return ThrottlingProbeUnsupported;
            }
            if ((state.ControlMask & 1) != 0 && (state.StateMask & 1) == 0)
            {
                return 0;
            }
            if (elapsed.Elapsed > TimeSpan.FromSeconds(5))
            {
                return 3;
            }
            await Task.Delay(50);
        }
    }

    private static async Task SourceIdentityProcessIsBoundedAsync()
    {
        using TestDirectory files = new();
        string helper = System.IO.Path.Combine(files.Path, "map-source-identity-helper");
        await File.WriteAllTextAsync(helper, "helper", Encoding.ASCII);
        string executable = Environment.ProcessPath
            ?? throw new InvalidOperationException("test process path is unavailable");

        MapSourceIdentityProcess valid = new(
            executable, new[] { helper, "valid" }, files.Path);
        MapSourceObservation observation = await valid.ComputeAsync(
            files.Path, CancellationToken.None);
        Equal(TestSourceIdentity, observation.SourceIdentitySha256,
            "observed source identity");

        MapSourceIdentityProcess failed = new(
            executable, new[] { helper, "failed" }, files.Path);
        await ThrowsAsync<IOException>(() => failed.ComputeAsync(
            files.Path, CancellationToken.None));

        MapSourceIdentityProcess malformed = new(
            executable, new[] { helper, "malformed" }, files.Path);
        await ThrowsAsync<InvalidDataException>(() => malformed.ComputeAsync(
            files.Path, CancellationToken.None));

        MapSourceIdentityProcess flood = new(
            executable, new[] { helper, "flood" }, files.Path);
        await ThrowsAsync<IOException>(() => flood.ComputeAsync(
            files.Path, CancellationToken.None));

        MapSourceIdentityProcess sleeping = new(
            executable, new[] { helper, "sleep" }, files.Path);
        using CancellationTokenSource cancelled = new(TimeSpan.FromMilliseconds(100));
        await ThrowsAsync<OperationCanceledException>(() => sleeping.ComputeAsync(
            files.Path, cancelled.Token));

        // #10290: a read that does run out says so in plain words, not by the command's name.
        try
        {
            await sleeping.ComputeWorldSourceAsync(files.Path, null, CancellationToken.None,
                TimeSpan.FromMilliseconds(100));
            throw new InvalidOperationException("the DAT read deadline did not expire");
        }
        catch (TimeoutException error)
        {
            True(error.Message.Contains("could not be read in time", StringComparison.Ordinal), error.Message);
        }
    }

    private static async Task ArtifactCatalogSelectsExactSourceAsync()
    {
        string otherSource = Sha256(PatternBytes(64, 173));
        MapArtifactCatalog catalog = new()
        {
            Schema = MapArtifactSelector.CatalogSchema,
            AssetId = MapArtifactDownloader.AssetId,
            Entries =
            [
                new MapArtifactCatalogEntry
                {
                    SourceIdentitySha256 = otherSource,
                    Manifest = "other.json",
                },
                new MapArtifactCatalogEntry
                {
                    SourceIdentitySha256 = TestSourceIdentity,
                    Manifest = "selected.json",
                },
            ],
        };
        using TestDirectory files = new();
        string catalogPath = System.IO.Path.Combine(files.Path, "catalog.json");
        string selected = MapArtifactSelector.SelectManifestSource(
            catalog, catalogPath, TestSourceIdentity);
        Equal(System.IO.Path.Combine(files.Path, "selected.json"), selected,
            "selected local manifest");
        string selectedRemote = MapArtifactSelector.SelectManifestSource(
            catalog, "https://example.invalid/maps/catalog.json", TestSourceIdentity);
        Equal("https://example.invalid/maps/selected.json", selectedRemote,
            "selected remote manifest");
        Throws<InvalidDataException>(() => MapArtifactSelector.SelectManifestSource(
            catalog, catalogPath, Sha256(PatternBytes(64, 179))));

        catalog.Entries[1].Manifest = "../escape.json";
        Throws<InvalidDataException>(() => MapArtifactSelector.SelectManifestSource(
            catalog, catalogPath, TestSourceIdentity));
        catalog.Entries[1].Manifest = System.IO.Path.Combine(files.Path, "absolute.json");
        Throws<InvalidDataException>(() => MapArtifactSelector.SelectManifestSource(
            catalog, catalogPath, TestSourceIdentity));
        catalog.Entries[1].Manifest = "selected.json";

        catalog.Entries.Add(new MapArtifactCatalogEntry
        {
            SourceIdentitySha256 = TestSourceIdentity,
            Manifest = "duplicate.json",
        });
        Throws<InvalidDataException>(() => MapArtifactSelector.SelectManifestSource(
            catalog, catalogPath, TestSourceIdentity));
        catalog.Entries.RemoveAt(catalog.Entries.Count - 1);

        string json = JsonSerializer.Serialize(catalog);
        await File.WriteAllTextAsync(catalogPath, json, Encoding.ASCII);
        using HttpClient http = new();
        MapArtifactCatalog loaded = await MapArtifactSelector.LoadCatalogAsync(
            catalogPath, http, CancellationToken.None);
        Equal(2, loaded.Entries.Count, "loaded catalog entries");

        using HttpClient redirectedHttp = new(new CatalogResponseHandler(
            Encoding.ASCII.GetBytes(json),
            "https://cdn.example.invalid/maps/catalog.json"));
        MapArtifactCatalog redirected = await MapArtifactSelector.LoadCatalogAsync(
            "https://origin.example.invalid/catalog.json", redirectedHttp,
            CancellationToken.None);
        string redirectSelected = MapArtifactSelector.SelectManifestSource(
            redirected, "https://origin.example.invalid/catalog.json", TestSourceIdentity);
        Equal("https://cdn.example.invalid/maps/selected.json", redirectSelected,
            "redirected catalog manifest base");

        await File.WriteAllTextAsync(catalogPath,
            json[..^1] + ",\"unknown\":true}", Encoding.ASCII);
        await ThrowsAsync<InvalidDataException>(() => MapArtifactSelector.LoadCatalogAsync(
            catalogPath, http, CancellationToken.None));

        string adjacentManifest = System.IO.Path.Combine(
            files.Path, MapArtifactDownloader.OfflineManifestFileName);
        await File.WriteAllTextAsync(adjacentManifest, "{}", Encoding.ASCII);
        StartOptions defaults = new();
        Equal<string?>(null, MapArtifactSelector.ResolveDirectManifestSource(
            defaults, files.Path, catalogConfigured: true),
            "catalog suppresses adjacent fallback manifest");

        StartOptions explicitManifest = new() { MapManifestPathOrUrl = "explicit.json" };
        Equal("explicit.json", MapArtifactSelector.ResolveDirectManifestSource(
            explicitManifest, files.Path, catalogConfigured: true),
            "explicit manifest remains visible for ambiguity rejection");

        using TestDirectory import = new();
        string importedManifest = System.IO.Path.Combine(
            import.Path, MapArtifactDownloader.OfflineManifestFileName);
        await File.WriteAllTextAsync(importedManifest, "{}", Encoding.ASCII);
        StartOptions offline = new() { MapImportDir = import.Path };
        Equal(importedManifest, MapArtifactSelector.ResolveDirectManifestSource(
            offline, files.Path, catalogConfigured: false),
            "offline import contains its direct manifest");
        Throws<InvalidDataException>(() => MapArtifactSelector.ResolveDirectManifestSource(
            offline, files.Path, catalogConfigured: true));

        using TestDirectory missingImport = new();
        StartOptions missingOffline = new() { MapImportDir = missingImport.Path };
        Throws<InvalidDataException>(() => MapArtifactSelector.ResolveDirectManifestSource(
            missingOffline, files.Path, catalogConfigured: true));
    }

    private static async Task ConfiguredMapSetupStagesAsync()
    {
        string repoRoot = FindRepoRoot();
        string fixtureRoot = System.IO.Path.Combine(repoRoot, "tests", "fixtures", "map");
        byte[] pack = await File.ReadAllBytesAsync(
            System.IO.Path.Combine(fixtureRoot, "synthetic.acmap"));
        byte[] identity = await File.ReadAllBytesAsync(
            System.IO.Path.Combine(fixtureRoot, "synthetic.identity.json"));
        using JsonDocument identityDocument = JsonDocument.Parse(identity);
        string sourceIdentity = identityDocument.RootElement
            .GetProperty("source_identity")
            .GetProperty("sha256")
            .GetString()
            ?? throw new InvalidDataException("fixture source identity is missing");

        using TestDirectory helperFiles = new();
        string helper = System.IO.Path.Combine(
            helperFiles.Path, "map-source-identity-helper");
        await File.WriteAllTextAsync(helper, "helper", Encoding.ASCII);
        string executable = Environment.ProcessPath
            ?? throw new InvalidOperationException("test process path is unavailable");
        MapSourceIdentityProcess sourceProcess = new(
            executable, new[] { helper, "valid-hash", sourceIdentity }, helperFiles.Path);
        string python = Environment.GetEnvironmentVariable("MATTEKAR_TEST_PYTHON") ?? "py";
        MapPackProcessValidator validator = new(
            python, System.IO.Path.Combine(repoRoot, "tools", "map", "map_pack.py"));
        MapArtifactManifest manifest = Manifest("https://example.invalid/", pack, identity);
        manifest.SourceIdentitySha256 = sourceIdentity;

        using TestDirectory catalogFiles = new();
        string selectedManifest = System.IO.Path.Combine(catalogFiles.Path, "selected.json");
        await File.WriteAllTextAsync(
            selectedManifest, JsonSerializer.Serialize(manifest), Encoding.ASCII);
        MapArtifactCatalog catalog = new()
        {
            Schema = MapArtifactSelector.CatalogSchema,
            AssetId = MapArtifactDownloader.AssetId,
            Entries =
            [
                new MapArtifactCatalogEntry
                {
                    SourceIdentitySha256 = sourceIdentity,
                    Manifest = "selected.json",
                },
            ],
        };
        await File.WriteAllTextAsync(
            System.IO.Path.Combine(catalogFiles.Path, MapArtifactSelector.CatalogFileName),
            JsonSerializer.Serialize(catalog), Encoding.ASCII);
        using TestDirectory catalogInstall = new();
        using HttpClient catalogHttp = new(new TimeoutThenSuccessHandler(pack, identity));
        RecordingValidator catalogValidator = new();
        MapArtifactSetup catalogSetup = new(catalogHttp, sourceProcess, catalogValidator);
        List<string> catalogLog = new();
        MapArtifactReady catalogReady = await catalogSetup.StageConfiguredAsync(
            new StartOptions(), catalogFiles.Path, helperFiles.Path, catalogInstall.Path,
            catalogLog.Add, CancellationToken.None);
        SequenceEqual(pack, await File.ReadAllBytesAsync(catalogReady.Stage.PackPath),
            "catalog setup pack");
        True(catalogLog.Any(line => line.Contains("selected manifest", StringComparison.Ordinal)),
            "catalog selection log");

        MapArtifactActivator catalogActivator = new(
            catalogValidator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        MapActivationResult catalogActivation = await catalogActivator.ActivateAsync(
            catalogReady, catalogInstall.Path, CancellationToken.None);
        Equal(1, catalogValidator.Calls, "stage and activation deep-check byte-identical maps once");
        byte[] damaged = pack.ToArray();
        damaged[^1] ^= 1;
        await File.WriteAllBytesAsync(catalogActivation.ActivePackPath, damaged);
        MapActivationResult repair = await catalogActivator.ActivateAsync(
            catalogReady, catalogInstall.Path, CancellationToken.None);
        True(repair.Changed, "a same-length corrupt active copy must be replaced");
        SequenceEqual(pack, await File.ReadAllBytesAsync(repair.ActivePackPath), "repaired map bytes");
        await File.WriteAllBytesAsync(catalogReady.Stage.PackPath, damaged);
        await ThrowsAsync<InvalidDataException>(() =>
            catalogActivator.ActivateAsync(catalogReady, catalogInstall.Path, CancellationToken.None));

        using TestDirectory import = new();
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(import.Path,
                MapArtifactDownloader.OfflineVolumeFileName("pack", 0)), pack);
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(import.Path,
                MapArtifactDownloader.OfflineVolumeFileName("identity", 0)), identity);
        await File.WriteAllTextAsync(
            System.IO.Path.Combine(import.Path, MapArtifactDownloader.OfflineManifestFileName),
            JsonSerializer.Serialize(manifest), Encoding.ASCII);
        using TestDirectory offlineBase = new();
        using TestDirectory offlineInstall = new();
        using HttpClient offlineHttp = new();
        MapArtifactSetup offlineSetup = new(offlineHttp, sourceProcess, validator);
        MapArtifactReady offlineReady = await offlineSetup.StageConfiguredAsync(
            new StartOptions { MapImportDir = import.Path },
            offlineBase.Path, helperFiles.Path, offlineInstall.Path,
            _ => { }, CancellationToken.None);
        SequenceEqual(identity, await File.ReadAllBytesAsync(offlineReady.Stage.IdentityPath),
            "offline setup identity");
        MapArtifactActivator realActivator = new(
            validator, InstalledRuntimeActivation.Instance, _ => long.MaxValue, null);
        MapActivationResult realActivation = await realActivator.ActivateAsync(
            offlineReady, offlineInstall.Path, CancellationToken.None);
        SequenceEqual(pack, await File.ReadAllBytesAsync(realActivation.ActivePackPath),
            "real-validator active pack");

        MapSourceIdentityProcess mismatchProcess = new(
            executable, new[] { helper, "valid" }, helperFiles.Path);
        RecordingValidator mismatchValidator = new();
        MapArtifactSetup mismatchSetup = new(offlineHttp, mismatchProcess, mismatchValidator);
        await ThrowsAsync<InvalidDataException>(() => mismatchSetup.StageConfiguredAsync(
            new StartOptions { MapImportDir = import.Path },
            offlineBase.Path, helperFiles.Path, offlineInstall.Path,
            _ => { }, CancellationToken.None));
        Equal(0, mismatchValidator.Calls,
            "source mismatch must fail before structural validation");

        using TestDirectory missingLayout = new();
        string missingTools = System.IO.Path.Combine(missingLayout.Path, "tools");
        string noMapBase = System.IO.Path.Combine(missingLayout.Path, "base");
        string noMapInstall = System.IO.Path.Combine(missingLayout.Path, "install");
        Directory.CreateDirectory(missingTools);
        Directory.CreateDirectory(noMapBase);
        Directory.CreateDirectory(noMapInstall);
        MapArtifactSetup noMapSetup = new(
            offlineHttp,
            MapSourceIdentityProcess.DeferredForToolsDirectory(missingTools),
            new RecordingValidator());
        InvalidDataException noMap = await ThrowsAsync<InvalidDataException>(() =>
            noMapSetup.StageConfiguredAsync(
                new StartOptions(), noMapBase, missingLayout.Path, noMapInstall,
                _ => { }, CancellationToken.None));
        True(noMap.Message.Contains("required world-map artifact", StringComparison.Ordinal),
            "missing required map reports a clear configuration failure");
    }

}
