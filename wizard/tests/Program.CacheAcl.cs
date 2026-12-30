using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using ACSetupWizard;

internal static partial class Program
{
    private static string CurrentWindowsAccount() =>
        string.IsNullOrEmpty(Environment.UserDomainName)
            ? Environment.UserName
            : $"{Environment.UserDomainName}\\{Environment.UserName}";

    private static void RunIcacls(bool ignoreFailure, params string[] arguments)
    {
        ProcessStartInfo start = new("icacls")
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
        };
        foreach (string argument in arguments)
        {
            start.ArgumentList.Add(argument);
        }
        using Process process = Process.Start(start)
            ?? throw new InvalidOperationException("could not start icacls");
        string stdout = process.StandardOutput.ReadToEnd();
        string stderr = process.StandardError.ReadToEnd();
        process.WaitForExit();
        if (!ignoreFailure && process.ExitCode != 0)
        {
            throw new InvalidOperationException($"icacls exited {process.ExitCode}: {stdout} {stderr}".Trim());
        }
    }

    private static void DenyThisAccount(string path, string rights) =>
        RunIcacls(ignoreFailure: false, path, "/deny", $"{CurrentWindowsAccount()}:({rights})");

    private static void ClearDeniedAclsTree(string root)
    {
        if (Directory.Exists(root))
        {
            RunIcacls(ignoreFailure: true, root, "/remove:d", CurrentWindowsAccount(), "/T", "/C", "/Q");
        }
        else if (File.Exists(root))
        {
            RunIcacls(ignoreFailure: true, root, "/remove:d", CurrentWindowsAccount(), "/Q");
        }
    }

    private static Task CacheAccessRecognisesAccessDeniedExceptions()
    {
        True(CacheAccess.IsAccessDenied(new UnauthorizedAccessException("denied")),
             "UnauthorizedAccessException is access denied");
        True(CacheAccess.IsAccessDenied(new IOException("denied", unchecked((int)0x80070005))),
             "IOException with E_ACCESSDENIED HResult is access denied");
        True(CacheAccess.IsAccessDenied(
                 new IOException("outer", new IOException("inner", unchecked((int)0x80070005)))),
             "wrapped access-denied IOException is access denied");
        False(CacheAccess.IsAccessDenied(new IOException("sharing violation", unchecked((int)0x80070020))),
              "sharing violation is not access denied");
        False(CacheAccess.IsAccessDenied(new InvalidDataException("corrupt")),
              "InvalidDataException is not access denied");
        return Task.CompletedTask;
    }

    // #8987: an elevated run can leave cache\retail-map-source-v1.json (or cache\ itself)
    // unwritable or unreadable to a later normal run. The cache treats access denied as a miss,
    // sets the entry aside and rebuilds it, or skips caching without failing Setup.
    private static async Task MapSourceCacheRecoversFromDeniedAclsAsync()
    {
        using TestDirectory dat = new();
        using TestDirectory cache = new();
        try
        {
            const string basis = "{\"fixture\":\"acl\"}";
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
            string fingerprint = Sha256("dat"u8.ToArray()) + ":" + Sha256("datpipe"u8.ToArray());
            string cacheFile = Path.Combine(cache.Path, MapSourceIdentityCache.CacheFileName);
            List<string> logs = [];

            Task<MapSourceObservation> Observe() =>
                new MapSourceIdentityCache(
                    source, cache.Path, fingerprint,
                    MapSourceIdentityCache.CaptureInputs(dat.Path, cache.Path, includeLastServerOverlay: false),
                    logs.Add).ComputeAsync(dat.Path, CancellationToken.None);

            // 1. Stale cache file denied write (W): replaced/rebuilt, then reused on the next run.
            await File.WriteAllTextAsync(cacheFile, "{\"stale\":true}");
            DenyThisAccount(cacheFile, "W");
            Throws<UnauthorizedAccessException>(() => File.WriteAllText(cacheFile, "blocked"));

            MapSourceObservation first = await Observe();
            Equal(observation.SourceIdentitySha256, first.SourceIdentitySha256, "computed despite denied write");
            Equal(1, source.Calls, "recomputed once for stale denied cache");
            MapSourceObservation reused = await Observe();
            Equal(observation.SourceIdentitySha256, reused.SourceIdentitySha256, "reused rebuilt cache");
            Equal(1, source.Calls, "rebuilt cache is reused on next run");

            // 2. Cache file denied read and write (R,W): treated as a miss, set aside, rebuilt, reused.
            DenyThisAccount(cacheFile, "R,W");
            Throws<UnauthorizedAccessException>(() => File.ReadAllText(cacheFile));

            logs.Clear();
            MapSourceObservation rebuilt = await Observe();
            Equal(observation.SourceIdentitySha256, rebuilt.SourceIdentitySha256, "computed despite denied read/write");
            Equal(2, source.Calls, "denied read treated as cache miss");
            True(logs.Any(line => line.Contains("cannot be read", StringComparison.Ordinal)),
                 "logs why the denied cache was bypassed");
            MapSourceObservation reusedAgain = await Observe();
            Equal(observation.SourceIdentitySha256, reusedAgain.SourceIdentitySha256, "reused after R,W recovery");
            Equal(2, source.Calls, "rebuilt cache is readable and reusable");

            // 3. Cache directory itself denied write (W): skips caching and still returns observation.
            string lockedDir = Path.Combine(cache.Path, "locked");
            Directory.CreateDirectory(lockedDir);
            DenyThisAccount(lockedDir, "W");
            logs.Clear();
            MapSourceObservation uncached = await new MapSourceIdentityCache(
                source, lockedDir, fingerprint,
                MapSourceIdentityCache.CaptureInputs(dat.Path, lockedDir, includeLastServerOverlay: false),
                logs.Add).ComputeAsync(dat.Path, CancellationToken.None);
            Equal(observation.SourceIdentitySha256, uncached.SourceIdentitySha256, "succeeds when cache dir denies write");
            Equal(3, source.Calls, "computed observation when cache dir is unwritable");
            True(logs.Any(line => line.Contains("could not cache source observation", StringComparison.Ordinal)),
                 "logs skipped cache write");
        }
        finally
        {
            ClearDeniedAclsTree(cache.Path);
        }
    }

    // #8987: system-check.json left unwritable by an elevated run is set aside and rebuilt.
    private static Task SystemCheckCacheRecoversFromDeniedAclsAsync()
    {
        using TestDirectory root = new();
        try
        {
            string cacheFile = Path.Combine(root.Path, SystemCheck.CacheFileName);
            File.WriteAllText(cacheFile, "{\"revision\":0,\"outcome\":\"passed\"}");
            DenyThisAccount(cacheFile, "W");
            Throws<UnauthorizedAccessException>(() => File.WriteAllText(cacheFile, "blocked"));

            Equal(null, SystemCheck.TryRecord(root.Path, "passed"), "TryRecord replaces a deny-write cache");
            True(SystemCheck.IsSettled(root.Path), "rebuilt system-check cache is settled");

            DenyThisAccount(cacheFile, "R,W");
            Throws<UnauthorizedAccessException>(() => File.ReadAllText(cacheFile));
            False(SystemCheck.IsSettled(root.Path), "denied-read system-check cache is treated as a miss");
            Equal(null, SystemCheck.TryRecord(root.Path, "passed"), "TryRecord rebuilds after denied-read");
            True(SystemCheck.IsSettled(root.Path), "rebuilt cache after R,W deny is settled");
            return Task.CompletedTask;
        }
        finally
        {
            ClearDeniedAclsTree(root.Path);
        }
    }

    // #8987: map staging and activation caches (lock files, volumes, resume state, ready pair)
    // left denied by an elevated run are treated as cache misses, set aside, and rebuilt.
    private static async Task MapStagingRecoversFromDeniedCacheFilesAsync()
    {
        using TestDirectory install = new();
        try
        {
            byte[] pack = PatternBytes(4096, 31);
            byte[] identity = IdentityBytes(pack);
            await using ScriptedHttpServer server = new(
            [
                async (request, stream) =>
                {
                    Equal("/pack", request.Target, "pack request");
                    await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-acl\"");
                    await stream.WriteAsync(pack);
                },
                async (request, stream) =>
                {
                    Equal("/identity", request.Target, "identity request");
                    await WriteHeadersAsync(stream, "200 OK", identity.Length, "\"id-acl\"");
                    await stream.WriteAsync(identity);
                },
            ]);
            MapArtifactManifest manifest = Manifest(server.BaseUrl, pack, identity);
            string stagingRoot = Path.Combine(
                install.Path, MapArtifactDownloader.MapRootDirectoryName,
                MapArtifactDownloader.StagingDirectoryName, manifest.Pack.Sha256);
            string readyDir = Path.Combine(stagingRoot, "ready");
            string volumesDir = Path.Combine(stagingRoot, "volumes");
            Directory.CreateDirectory(readyDir);
            Directory.CreateDirectory(volumesDir);

            string lockFile = Path.Combine(stagingRoot, ".map-artifact.lock");
            string staleReadyPack = Path.Combine(readyDir, MapArtifactDownloader.PackFileName);
            string staleVolume = Path.Combine(volumesDir, MapArtifactDownloader.OfflineVolumeFileName("pack", 0));
            string stalePartial = staleVolume + ".partial";
            string staleResume = staleVolume + ".resume.json";
            await File.WriteAllBytesAsync(lockFile, [1]);
            await File.WriteAllBytesAsync(staleReadyPack, [2, 3]);
            await File.WriteAllBytesAsync(staleVolume, [4, 5]);
            await File.WriteAllBytesAsync(stalePartial, [6, 7]);
            await File.WriteAllTextAsync(staleResume, "{\"Url\":\"http://127.0.0.1/old\"}");

            DenyThisAccount(lockFile, "W");
            DenyThisAccount(staleReadyPack, "R,W");
            DenyThisAccount(staleVolume, "R,W");
            DenyThisAccount(stalePartial, "W");
            DenyThisAccount(staleResume, "R,W");

            using HttpClient http = new() { Timeout = TimeSpan.FromSeconds(15) };
            MapArtifactDownloader downloader = new(http);
            RecordingValidator validator = new();
            MapArtifactStage stage = await downloader.StageDownloadAsync(
                manifest, install.Path, validator, CancellationToken.None);
            SequenceEqual(pack, await File.ReadAllBytesAsync(stage.PackPath), "rebuilt ready pack");
            SequenceEqual(identity, await File.ReadAllBytesAsync(stage.IdentityPath), "rebuilt ready identity");
            Equal(1, validator.Calls, "rebuilt stage validated");

            string activationDir = Path.Combine(
                install.Path, MapArtifactDownloader.MapRootDirectoryName,
                MapArtifactActivator.ActivationDirectoryName);
            Directory.CreateDirectory(activationDir);
            string activationLock = Path.Combine(activationDir, ".map-activation.lock");
            await File.WriteAllBytesAsync(activationLock, [1]);
            DenyThisAccount(activationLock, "W");

            MapArtifactActivator activator = new(validator, InstalledRuntimeActivation.Instance);
            MapActivationResult activation = await activator.ActivateAsync(
                MapArtifactReady.FromValidatedStage(manifest, stage, validator),
                install.Path, CancellationToken.None);
            True(activation.Changed, "activation completed despite denied lock file");
            SequenceEqual(pack, await File.ReadAllBytesAsync(activation.ActivePackPath), "activated pack");
        }
        finally
        {
            ClearDeniedAclsTree(install.Path);
        }
    }

    // #8987: seed map, overlay cache, seed files, release manifest cache, and updater staging
    // all treat access denied as a cache miss without failing Setup.
    private static async Task SetupAuxiliaryCachesRecoverFromDeniedAclsAsync()
    {
        using TestDirectory root = new();
        try
        {
            // 1. PlayerLayout.SeedMap skips a denied staged pair from an earlier version.
            string oldVersion = PlayerLayout.VersionDirectory(root.Path, "2026.12.20.1");
            string newVersion = PlayerLayout.VersionDirectory(root.Path, "2026.12.21.1");
            string oldReady = Path.Combine(oldVersion, "game", "map", "staging", "abc", "ready");
            Directory.CreateDirectory(oldReady);
            string oldPack = Path.Combine(oldReady, MapArtifactDownloader.PackFileName);
            string oldIdentity = Path.Combine(oldReady, MapArtifactDownloader.IdentityFileName);
            File.WriteAllBytes(oldPack, [1, 2, 3]);
            File.WriteAllBytes(oldIdentity, [4]);
            DenyThisAccount(oldPack, "R");
            Equal(0, PlayerLayout.SeedMap(oldVersion, newVersion), "denied seed map pair is skipped");

            // 2. DatFolderSlots.ImportLegacyOverlays skips a denied overlay and replaces a denied marker.
            string cache = PlayerLayout.CacheDirectory(root.Path);
            string overlayRoot = Path.Combine(cache, "dat-overlay");
            string serverDir = Path.Combine(overlayRoot, "server.example_9000");
            Directory.CreateDirectory(serverDir);
            string ovl = Path.Combine(serverDir, "client_portal.ovl");
            File.WriteAllText(ovl, "overlay bytes");
            DenyThisAccount(ovl, "R");
            string dat = Path.Combine(root.Path, "dat");
            DatFolderSlots.ImportLegacyOverlays(cache, dat, dat, "2072-982-994-key");
            True(File.Exists(Path.Combine(overlayRoot, ".legacy-dat-source")), "marker written despite denied ovl");

            // Denied overlay directory in ServerOverlays returns empty instead of throwing.
            DenyThisAccount(overlayRoot, "R");
            Equal(0, DatFolderSlots.ServerOverlays(root.Path, "2072-982-994-key", "retail", "retail").Count,
                  "denied dat-overlay dir returns no overlays");
            ClearDeniedAclsTree(overlayRoot);

            // Junctioned dat-overlay root is not followed by ServerOverlays.
            using TestDirectory redirectedRoot = new();
            string outsideOverlay = Path.Combine(redirectedRoot.Path, "outside");
            string outsideScoped = DatFolderSlots.ScopedOverlay(
                Path.Combine(outsideOverlay, "server.example_9000"), "2072-982-994-key");
            Directory.CreateDirectory(outsideScoped);
            File.WriteAllText(Path.Combine(outsideScoped, "client_portal.ovl"), "outside patch");
            string linkedInstall = Path.Combine(redirectedRoot.Path, "install");
            string linkedCache = PlayerLayout.CacheDirectory(linkedInstall);
            Directory.CreateDirectory(linkedCache);
            string linkedOverlays = Path.Combine(linkedCache, "dat-overlay");
            Junction(linkedOverlays, outsideOverlay);
            try
            {
                Equal(0, DatFolderSlots.ServerOverlays(linkedInstall, "2072-982-994-key", "retail", "retail").Count,
                      "junctioned dat-overlay root is not followed");
            }
            finally
            {
                Directory.Delete(linkedOverlays);
            }

            // 3. ChannelInstaller.DownloadAsync treats a denied seed file as a miss and downloads fresh.
            byte[] shared = PatternBytes(512, 41);
            SyntheticRelease first = new(new Dictionary<string, byte[]>
            {
                ["game/shared.bin"] = shared, ["setup/Mattekar.exe"] = [1, 2],
            }, "2026.12.20.1");
            SyntheticRelease second = new(new Dictionary<string, byte[]>
            {
                ["game/shared.bin"] = shared,
                ["setup/Mattekar.exe"] = [1, 2],
                ["setup/MattekarSetup.exe"] = PatternBytes(256, 42),
            }, "2026.12.21.1", updaterSchema: PlayerRelease.UpdaterSchema);

            using TestDirectory seedRoot = new();
            try
            {
                ReleasePlan firstPlan = await InstallAsync(seedRoot.Path, first, seed: null);
                PlayerLayout.WriteReleaseManifest(seedRoot.Path, firstPlan.Pointer.Version, firstPlan.ReleaseBytes);
                InstallSeed seed = ChannelInstaller.LoadSeed(seedRoot.Path, firstPlan.Pointer.Version)!;
                string deniedSeedFile = Path.Combine(seed.VersionDirectory, "game", "shared.bin");
                DenyThisAccount(deniedSeedFile, "R,W");

                using HttpClient http = new(new FixtureHandler(second.Hosted, "/player/"));
                ChannelInstaller installer = new(http);
                ReleasePlan secondPlan = await installer.FetchAsync(
                    "https://cdn.example.test/player/channels/stable.json", second.PublicKey, CancellationToken.None);
                string nextDir = PlayerLayout.VersionDirectory(seedRoot.Path, secondPlan.Pointer.Version);
                DownloadSummary summary = await installer.DownloadAsync(
                    secondPlan, nextDir, 2, CancellationToken.None, seed);
                True(summary.Fetched >= 1, "denied seed file was downloaded fresh instead of failing");
                SequenceEqual(shared, File.ReadAllBytes(Path.Combine(nextDir, "game", "shared.bin")),
                              "downloaded bytes match release");

                // 4. UpdateHandoff.StageAsync recovers when updater\<version> has a deny-write file
                // or when the staging directory itself is read-denied.
                string staleUpdaterDir = UpdateHandoff.StagingDirectory(seedRoot.Path, secondPlan.Pointer.Version);
                Directory.CreateDirectory(staleUpdaterDir);
                string staleExe = Path.Combine(staleUpdaterDir, "MattekarSetup.exe");
                File.WriteAllBytes(staleExe, [9, 9, 9]);
                DenyThisAccount(staleExe, "R,W");
                (string stagedEntry, _) = await UpdateHandoff.StageAsync(
                    installer, secondPlan.BaseUri, secondPlan.Pointer, seedRoot.Path, null, CancellationToken.None);
                True(File.Exists(stagedEntry), "updater staged despite denied earlier copy");

                // Recursive (OI)(CI) deny on updater\<version>: neither the directory nor its files
                // can be read or written, so StageAsync must set it aside or use an alternate folder.
                RunIcacls(ignoreFailure: false, staleUpdaterDir, "/deny", $"{CurrentWindowsAccount()}:(OI)(CI)(R,W)");
                (string restagedEntry, _) = await UpdateHandoff.StageAsync(
                    installer, secondPlan.BaseUri, secondPlan.Pointer, seedRoot.Path, null, CancellationToken.None);
                True(File.Exists(restagedEntry), "updater staged despite recursively denied staging directory");
            }
            finally
            {
                ClearDeniedAclsTree(seedRoot.Path);
            }
        }
        finally
        {
            ClearDeniedAclsTree(root.Path);
        }
    }

    // #8987: read/write-denied map staging directories (staging/<sha>, volumes, ready) are
    // moved aside and rebuilt without failing Setup, while junctions remain rejected.
    private static async Task MapStagingRecoversFromDeniedDirectoriesAsync()
    {
        using TestDirectory install = new();
        try
        {
            byte[] pack = PatternBytes(2048, 53);
            byte[] identity = IdentityBytes(pack);
            await using ScriptedHttpServer server = new(
            [
                async (request, stream) =>
                {
                    Equal("/pack", request.Target, "pack request 1");
                    await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-dir-1\"");
                    await stream.WriteAsync(pack);
                },
                async (request, stream) =>
                {
                    Equal("/identity", request.Target, "identity request 1");
                    await WriteHeadersAsync(stream, "200 OK", identity.Length, "\"id-dir-1\"");
                    await stream.WriteAsync(identity);
                },
                async (request, stream) =>
                {
                    Equal("/pack", request.Target, "pack request 2");
                    await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-dir-2\"");
                    await stream.WriteAsync(pack);
                },
                async (request, stream) =>
                {
                    Equal("/identity", request.Target, "identity request 2");
                    await WriteHeadersAsync(stream, "200 OK", identity.Length, "\"id-dir-2\"");
                    await stream.WriteAsync(identity);
                },
            ]);
            MapArtifactManifest manifest = Manifest(server.BaseUrl, pack, identity);
            string stagingRoot = Path.Combine(
                install.Path, MapArtifactDownloader.MapRootDirectoryName,
                MapArtifactDownloader.StagingDirectoryName, manifest.Pack.Sha256);

            // 1. Entire staging/<sha> directory (non-empty) is read/write-denied.
            Directory.CreateDirectory(stagingRoot);
            await File.WriteAllBytesAsync(Path.Combine(stagingRoot, "stale.bin"), [1, 2, 3]);
            RunIcacls(ignoreFailure: false, stagingRoot, "/deny", $"{CurrentWindowsAccount()}:(OI)(CI)(R,W)");
            using HttpClient http = new() { Timeout = TimeSpan.FromSeconds(15) };
            MapArtifactDownloader downloader = new(http);
            RecordingValidator validator = new();
            MapArtifactStage first = await downloader.StageDownloadAsync(
                manifest, install.Path, validator, CancellationToken.None);
            SequenceEqual(pack, await File.ReadAllBytesAsync(first.PackPath), "rebuilt pack after denied staging dir");

            // 2. Non-empty ready/ and volumes/ subdirectories are recursively read/write-denied.
            string readyDir = Path.Combine(stagingRoot, "ready");
            string volumesDir = Path.Combine(stagingRoot, "volumes");
            RunIcacls(ignoreFailure: false, readyDir, "/deny", $"{CurrentWindowsAccount()}:(OI)(CI)(R,W)");
            RunIcacls(ignoreFailure: false, volumesDir, "/deny", $"{CurrentWindowsAccount()}:(OI)(CI)(R,W)");
            MapArtifactStage second = await downloader.StageDownloadAsync(
                manifest, install.Path, validator, CancellationToken.None);
            SequenceEqual(pack, await File.ReadAllBytesAsync(second.PackPath), "rebuilt pack after denied ready/volumes dirs");
            SequenceEqual(identity, await File.ReadAllBytesAsync(second.IdentityPath), "rebuilt identity after denied ready/volumes dirs");

            // 3. A denied junction is never traversed during cleanup and stays rejected by RejectReparsePoint.
            using TestDirectory linkScratch = new();
            try
            {
                string outsideTarget = Path.Combine(linkScratch.Path, "target");
                Directory.CreateDirectory(outsideTarget);
                string sentinel = Path.Combine(outsideTarget, "keep.txt");
                await File.WriteAllTextAsync(sentinel, "do not delete");
                string deniedLink = Path.Combine(linkScratch.Path, "link");
                Junction(deniedLink, outsideTarget);
                try
                {
                    RunIcacls(ignoreFailure: false, deniedLink, "/deny", $"{CurrentWindowsAccount()}:(R,W)", "/L");
                    Throws<InvalidDataException>(() => MapArtifactDownloader.RejectReparsePoint(deniedLink, "denied link"));
                    CacheAccess.TryDeleteDirectory(deniedLink);
                    True(File.Exists(sentinel), "cleanup never traverses a denied junction to delete its target");
                }
                finally
                {
                    if (Directory.Exists(deniedLink) || CacheAccess.HasDirectoryEntry(deniedLink))
                    {
                        RunIcacls(ignoreFailure: true, deniedLink, "/remove:d", CurrentWindowsAccount(), "/L", "/Q");
                        Directory.Delete(deniedLink);
                    }
                }
            }
            finally
            {
                ClearDeniedAclsTree(linkScratch.Path);
            }
        }
        finally
        {
            ClearDeniedAclsTree(install.Path);
        }
    }

    // #8987: end-to-end Setup run (MainWindow.InstallAsync) finishes and commits current.json
    // even when wizard cache files were denied write access via icacls.
    private static async Task SetupFinishesWithDeniedWizardCacheAsync()
    {
        using TestDirectory scratch = new();
        using TestRegistry registry = new();
        string? previousRegistry = Environment.GetEnvironmentVariable(UninstallEntry.ParentVariable);
        try
        {
            string root = Path.Combine(scratch.Path, "install");
            string dat = GameFolder(scratch.Path, "dats");
            string cache = PlayerLayout.CacheDirectory(root);
            Directory.CreateDirectory(cache);
            Directory.CreateDirectory(Path.Combine(root, "versions"));

            string processorStub =
                "print('[ACPACK] phase=1/1 step=validate status=start elapsed=0', flush=True)\n"
                + "print('[ACPACK] input_fingerprint ' + 'a' * 64 + ':' + 'b' * 64, flush=True)\n"
                + "print('[cookless] Local DAT source: 2072-982-994-' + 'a' * 64, flush=True)\n"
                + "print('[ACPACK] phase=1/1 step=validate status=ok elapsed=0', flush=True)\n";
            SyntheticRelease release = new(new Dictionary<string, byte[]>
            {
                ["setup/Mattekar.exe"] = PatternBytes(256, 71),
                ["game/MattekarHost.exe"] = PatternBytes(256, 72),
                ["tools/rendition/cookless_content_pack_v1.py"] = Encoding.ASCII.GetBytes(processorStub),
                ["tools/rendition/dat_source_v1.py"] = Encoding.ASCII.GetBytes("# keyed\n"),
            }, "2026.12.21.1");

            // Pre-populate wizard cache files as left by an elevated run and deny write access via icacls.
            string mapCacheFile = Path.Combine(cache, MapSourceIdentityCache.CacheFileName);
            string systemCheckFile = Path.Combine(root, SystemCheck.CacheFileName);
            string releaseManifestCache = PlayerLayout.ReleaseManifestPath(root, release.Version);
            File.WriteAllText(mapCacheFile, "{\"stale\":true}");
            File.WriteAllText(systemCheckFile, "{\"revision\":0,\"outcome\":\"passed\"}");
            File.WriteAllText(releaseManifestCache, "{\"stale\":true}");
            DenyThisAccount(mapCacheFile, "W");
            DenyThisAccount(systemCheckFile, "W");
            DenyThisAccount(releaseManifestCache, "W");
            Throws<UnauthorizedAccessException>(() => File.WriteAllText(mapCacheFile, "blocked"));
            Throws<UnauthorizedAccessException>(() => File.WriteAllText(systemCheckFile, "blocked"));
            Throws<UnauthorizedAccessException>(() => File.WriteAllText(releaseManifestCache, "blocked"));

            string keyPath = Path.Combine(scratch.Path, "key.b64");
            File.WriteAllText(keyPath, Convert.ToBase64String(release.PublicKey));

            await using HostedReleaseLoopbackServer server = new(release.Hosted);
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, registry.Parent);
            int exitCode = await OnUiThreadAsync(async () =>
            {
                StartOptions options = new()
                {
                    Root = root,
                    DatDir = dat,
                    ChannelUrl = server.BaseUrl + "channels/stable.json",
                    TrustKeyPath = keyPath,
                    Auto = true,
                    AcceptTerms = true,
                };
                MainWindow window = new(options);
                return await window.InstallAsync(CancellationToken.None);
            });

            Equal(0, exitCode, "Setup finishes with exit code 0 despite denied wizard cache files");
            Equal(release.Version, PlayerLayout.CurrentVersion(root), "Setup committed current.json");
            SequenceEqual(release.Hosted[$"releases/{release.Version}/release.json"],
                          File.ReadAllBytes(releaseManifestCache),
                          "denied release manifest cache was replaced and rebuilt");
        }
        finally
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, previousRegistry);
            ClearDeniedAclsTree(scratch.Path);
        }
    }

    private static Task<T> OnUiThreadAsync<T>(Func<Task<T>> action)
    {
        TaskCompletionSource<T> done = new(TaskCreationOptions.RunContinuationsAsynchronously);
        Thread thread = new(() =>
        {
            System.Windows.Threading.Dispatcher dispatcher = System.Windows.Threading.Dispatcher.CurrentDispatcher;
            System.Threading.SynchronizationContext.SetSynchronizationContext(
                new System.Windows.Threading.DispatcherSynchronizationContext(dispatcher));
            dispatcher.InvokeAsync(async () =>
            {
                try
                {
                    if (System.Windows.Application.Current is null)
                    {
                        new App().InitializeComponent();   // the styles, when no earlier test made them
                    }
                    done.TrySetResult(await action());
                }
                catch (Exception exception)
                {
                    done.TrySetException(exception);
                }
                finally
                {
                    dispatcher.BeginInvokeShutdown(System.Windows.Threading.DispatcherPriority.Background);
                }
            });
            System.Windows.Threading.Dispatcher.Run();
        });
        thread.SetApartmentState(ApartmentState.STA);
        thread.IsBackground = true;
        thread.Start();
        return done.Task;
    }

    private sealed class HostedReleaseLoopbackServer : IAsyncDisposable
    {
        private readonly TcpListener _listener;
        private readonly IReadOnlyDictionary<string, byte[]> _hosted;
        private readonly CancellationTokenSource _stop = new();
        private readonly Task _loop;

        public HostedReleaseLoopbackServer(IReadOnlyDictionary<string, byte[]> hosted)
        {
            _hosted = hosted;
            _listener = new TcpListener(IPAddress.Loopback, 0);
            _listener.Start();
            BaseUrl = $"http://127.0.0.1:{((IPEndPoint)_listener.LocalEndpoint).Port}/";
            _loop = Task.Run(ServeAsync);
        }

        public string BaseUrl { get; }

        /// <summary>How many release files were asked for.</summary>
        public int ObjectRequests => _objectRequests;
        private int _objectRequests;

        public async ValueTask DisposeAsync()
        {
            _stop.Cancel();
            _listener.Stop();
            try
            {
                await _loop;
            }
            catch (Exception)
            {
            }
            _stop.Dispose();
        }

        private async Task ServeAsync()
        {
            while (!_stop.IsCancellationRequested)
            {
                TcpClient client;
                try
                {
                    client = await _listener.AcceptTcpClientAsync(_stop.Token);
                }
                catch (Exception)
                {
                    break;
                }
                _ = Task.Run(() => HandleClientAsync(client));
            }
        }

        private async Task HandleClientAsync(TcpClient client)
        {
            using (client)
            await using (NetworkStream stream = client.GetStream())
            {
                try
                {
                    List<byte> headerBytes = [];
                    byte[] one = new byte[1];
                    while (headerBytes.Count < 16 * 1024)
                    {
                        int read = await stream.ReadAsync(one, _stop.Token);
                        if (read == 0)
                        {
                            return;
                        }
                        headerBytes.Add(one[0]);
                        int n = headerBytes.Count;
                        if (n >= 4 && headerBytes[n - 4] == '\r' && headerBytes[n - 3] == '\n'
                            && headerBytes[n - 2] == '\r' && headerBytes[n - 1] == '\n')
                        {
                            break;
                        }
                    }
                    string[] lines = Encoding.ASCII.GetString(headerBytes.ToArray()).Split("\r\n");
                    string target = lines[0].Split(' ')[1].TrimStart('/');
                    if (target.Contains("objects/", StringComparison.Ordinal))
                    {
                        Interlocked.Increment(ref _objectRequests);
                    }
                    if (_hosted.TryGetValue(target, out byte[]? body))
                    {
                        string headers = $"HTTP/1.1 200 OK\r\nContent-Length: {body.Length}\r\nConnection: close\r\n\r\n";
                        await stream.WriteAsync(Encoding.ASCII.GetBytes(headers), _stop.Token);
                        await stream.WriteAsync(body, _stop.Token);
                    }
                    else
                    {
                        string headers = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                        await stream.WriteAsync(Encoding.ASCII.GetBytes(headers), _stop.Token);
                    }
                }
                catch (Exception)
                {
                }
            }
        }
    }

    // #9054: an interrupted elevated update can leave a Mattekar.exe.new this account cannot
    // overwrite, and a front door it cannot read; neither blocks the next placement.
    private static Task FrontDoorPlacementSurvivesDeniedLeftovers()
    {
        using TestDirectory root = new();
        try
        {
            string version = PlayerLayout.VersionDirectory(root.Path, "2026.09.26.1");
            string setup = Path.Combine(version, "setup");
            Directory.CreateDirectory(setup);
            File.WriteAllBytes(Path.Combine(setup, PlayerLayout.FrontDoorName), [1, 2, 3]);
            string frontDoor = Path.Combine(root.Path, PlayerLayout.FrontDoorName);
            File.WriteAllBytes(frontDoor, [4, 5]);
            string leftover = frontDoor + ".new";
            File.WriteAllBytes(leftover, [9]);
            DenyThisAccount(leftover, "WD,AD,WEA,WA");
            DenyThisAccount(frontDoor, "RD");
            Throws<UnauthorizedAccessException>(() => File.WriteAllBytes(leftover, [8]));
            Throws<UnauthorizedAccessException>(() => File.ReadAllBytes(frontDoor));

            string? aside = PlayerLayout.PlaceFrontDoor(root.Path, version);
            True(aside is not null && File.Exists(aside), "the unreadable front door is set aside");
            SequenceEqual([1, 2, 3], File.ReadAllBytes(frontDoor), "the new front door is in place");
            PlayerLayout.CommitFrontDoor(root.Path);
            Equal(PlayerLayout.FrontDoorName,
                  string.Join(",", Directory.EnumerateFiles(root.Path, PlayerLayout.FrontDoorName + "*")
                                       .Select(Path.GetFileName)),
                  "the commit removes the set-aside and leftover copies");
            return Task.CompletedTask;
        }
        finally
        {
            ClearDeniedAclsTree(root.Path);
        }
    }

    // #9054: a setup.lock an elevated run left behind (one this account may not write) is set
    // aside, so the next setup takes the lock; a held lock still keeps a second setup out.
    private static Task SetupLockRecoversFromDeniedLeftover()
    {
        using TestDirectory root = new();
        try
        {
            string lockFile = Path.Combine(root.Path, PlayerLayout.LockFileName);
            void LeaveDeniedLock()
            {
                File.WriteAllBytes(lockFile, []);
                DenyThisAccount(lockFile, "WD,AD,WEA,WA");
                Throws<UnauthorizedAccessException>(() =>
                    new FileStream(lockFile, FileMode.Open, FileAccess.ReadWrite).Dispose());
            }

            LeaveDeniedLock();
            using (FileStream held = PlayerLayout.Lock(root.Path))
            {
                Throws<IOException>(() => PlayerLayout.Lock(root.Path).Dispose());
                Equal(null, PlayerLayout.TryLock(root.Path), "a held lock still keeps a second setup out");
            }
            LeaveDeniedLock();
            using (FileStream? tried = PlayerLayout.TryLock(root.Path))
            {
                True(tried is not null, "TryLock takes the lock past the leftover");
            }

            // One that cannot even be removed is a refusal that says what to do, not "setup is running".
            LeaveDeniedLock();
            DenyThisAccount(lockFile, "DE");
            DenyThisAccount(root.Path, "DC");
            Throws<SetupRefusalException>(() => PlayerLayout.Lock(root.Path).Dispose());
            using (FileStream? refused = PlayerLayout.TryLock(root.Path, out string? refusal))
            {
                True(refused is null && refusal is not null && refusal.Contains(PlayerLayout.LockFileName),
                     "TryLock passes the refusal on");
            }
            return Task.CompletedTask;
        }
        finally
        {
            ClearDeniedAclsTree(root.Path);
        }
    }

    // #9054: an update.json this account cannot read is never replaced with defaults, which would
    // erase the player's choices (checks, a skipped version, mods, DAT folders).
    private static Task UnreadableUpdateSettingsAreNotOverwritten()
    {
        using TestDirectory root = new();
        try
        {
            Uri channel = new("https://cdn.example.test/player/");
            PlayerLayout.WriteUpdateSettings(root.Path, new PlayerLayout.UpdateSettings(
                channel.AbsoluteUri, "stable", false, "2026.09.26.1", null, null, Mods: false));
            string path = Path.Combine(root.Path, PlayerLayout.UpdateFileName);
            byte[] saved = File.ReadAllBytes(path);
            DenyThisAccount(path, "RD");
            Throws<UnauthorizedAccessException>(() => File.ReadAllBytes(path));
            True(PlayerLayout.RecordChannel(root.Path, channel, "stable", null) is not null, "nothing is recorded");
            ClearDeniedAclsTree(path);
            SequenceEqual(saved, File.ReadAllBytes(path), "the player's settings are untouched");

            File.Delete(path);
            Equal(null, PlayerLayout.RecordChannel(root.Path, channel, "stable", null), "a missing one is written");
            True(PlayerLayout.ReadUpdateSettings(root.Path) is { Checks: true, Mods: true }, "with the defaults");
            return Task.CompletedTask;
        }
        finally
        {
            ClearDeniedAclsTree(root.Path);
        }
    }

    // #9054: a Mods folder this account cannot list shows no mods instead of failing the page.
    private static Task ModsListSurvivesUnreadableFolder()
    {
        using TestDirectory root = new();
        string mods = PlayerMods.Folder(root.Path);
        try
        {
            ModsRoot(root.Path, ["AcSampleUiMod"]);
            DenyThisAccount(mods, "RD");
            True(Directory.Exists(mods), "the folder is still there");
            Throws<UnauthorizedAccessException>(() => Directory.GetDirectories(mods));
            Equal(0, PlayerMods.List(root.Path).Count, "no mods listed");
            return Task.CompletedTask;
        }
        finally
        {
            ClearDeniedAclsTree(root.Path);
        }
    }
}
