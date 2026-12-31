using System.Collections.Concurrent;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using ACSetupWizard;

internal static partial class Program
{
    private static async Task<int> Main(string[] args)
    {
        if (args.Length == 2 && args[0] == "--render-item4")
        {
            await RenderItem4ScreensAsync(args[1]);
            Console.WriteLine($"rendered Item 4 screens (100% and 200%) to {args[1]}");
            return 0;
        }
        if (args.Length == 5
            && System.IO.Path.GetFileName(args[0]) == "certify-map-publication")
        {
            using HttpClient http = new() { Timeout = Timeout.InfiniteTimeSpan };
            MapArtifactManifest manifest = await MapArtifactDownloader.LoadManifestAsync(
                args[1], http, CancellationToken.None);
            MapPackProcessValidator validator = new(args[3], args[4]);
            MapArtifactDownloader downloader = new(http);
            MapArtifactStage stage = await downloader.StageDownloadAsync(
                manifest, args[2], validator, CancellationToken.None);
            if (!File.Exists(stage.PackPath) || !File.Exists(stage.IdentityPath))
            {
                throw new InvalidDataException("local publication certification produced no ready pair");
            }
            Console.WriteLine("LOCAL_MAP_STAGE_OK " + manifest.Pack.Sha256);
            return 0;
        }
        if (args.Length == 7
            && System.IO.Path.GetFileName(args[0]) == "certify-map-publication-select-activate")
        {
            using HttpClient http = new() { Timeout = Timeout.InfiniteTimeSpan };
            MapPackProcessValidator validator = new(args[3], args[4]);
            MapArtifactSetup setup = new(
                http, MapSourceIdentityProcess.ForToolsDirectory(args[6]), validator);
            StartOptions options = new() { MapCatalogPathOrUrl = args[1] };
            MapArtifactReady ready = await setup.StageConfiguredAsync(
                options, AppContext.BaseDirectory, args[5], args[2], Console.WriteLine,
                CancellationToken.None)
                ?? throw new InvalidDataException("public map selection returned no artifact");
            MapArtifactActivator activator = new(validator, InstalledRuntimeActivation.Instance);
            MapActivationResult activation = await activator.ActivateAsync(
                ready, args[2], CancellationToken.None);
            Console.WriteLine("PUBLIC_MAP_SELECTION_OK changed="
                + activation.Changed.ToString().ToLowerInvariant()
                + " source=" + ready.Manifest.SourceIdentitySha256
                + " pack=" + ready.Manifest.Pack.Sha256);
            return 0;
        }
        if (args.Length == 6 && args[0] == "install-world-set")
        {
            return await InstallWorldSetForReal(args[1], args[2], args[3], args[4], args[5]);
        }
        if (args.Length == 1 && args[0] == SystemCheck.ProbeOption)
        {
            // SystemCheck.RunAsync starts its own process with this option; under test that is this one.
            return SystemCheck.RunProbe(Console.Out);
        }
        if (args.Length == 2 && args[0] == "render-screens")
        {
            return await RenderSetupScreens(args[1]);
        }
        if (args.Length == 3 && args[0] == HoldInstallLock)
        {
            return HoldLockLikeAGame(args[1], withWindow: args[2] == "window");
        }
        if (args.Length >= 1 && args[0] == "throttling-probe")
        {
            return await ThrottlingProbeAsync();
        }
        if (args.Length >= 1
            && System.IO.Path.GetFileName(args[0]) == "bounded-pipe-grandchild")
        {
            await Task.Delay(TimeSpan.FromSeconds(5));
            return 0;
        }
        // A processor (PackRunner's "python" is this executable) that exits at once but leaves a
        // process holding its output pipes, as the content processor's descendants can (#8492).
        if (args.Length >= 1
            && System.IO.Path.GetFileName(args[0]) == System.IO.Path.GetFileName(PackRunner.ProcessorScript(".")))
        {
            args = ["bounded-pipe-parent", System.IO.Path.Combine(Environment.CurrentDirectory, "grandchild.pid")];
        }
        if (args.Length >= 2
            && System.IO.Path.GetFileName(args[0]) == "bounded-pipe-parent")
        {
            string executable = Environment.ProcessPath
                ?? throw new InvalidOperationException("test process path is unavailable");
            ProcessStartInfo childStart = new()
            {
                FileName = executable,
                UseShellExecute = false,
                CreateNoWindow = true,
            };
            childStart.ArgumentList.Add("bounded-pipe-grandchild");
            using Process child = Process.Start(childStart)
                ?? throw new InvalidOperationException("could not start pipe-holding child");
            await File.WriteAllTextAsync(args[1], child.Id.ToString(), Encoding.ASCII);
            return 0;
        }
        if (args.Length >= 2
            && System.IO.Path.GetFileName(args[0]) == "map-source-identity-helper")
        {
            switch (args[1])
            {
                case "valid":
                    Console.Write("{\"schema\":\"mattekar.map-source-observation.v1\","
                        + "\"sourceIdentitySha256\":\"" + TestSourceIdentity + "\","
                        + "\"basis\":{},\"world\":{}}");
                    return 0;
                case "valid-hash" when args.Length >= 3:
                    Console.Write("{\"schema\":\"mattekar.map-source-observation.v1\","
                        + "\"sourceIdentitySha256\":\"" + args[2] + "\","
                        + "\"basis\":{},\"world\":{}}");
                    return 0;
                case "malformed":
                    Console.Write("{}");
                    return 0;
                case "flood":
                    Console.Write(new string('x', (1 << 20) + 4096));
                    return 0;
                case "sleep":
                    await Task.Delay(TimeSpan.FromSeconds(30));
                    return 0;
                default:
                    Console.Error.Write("synthetic source identity failure");
                    return 2;
            }
        }
        if (args.Length >= 5
            && System.IO.Path.GetFileName(args[0]) == "map-validator-helper")
        {
            string mode = await File.ReadAllTextAsync(args[2]);
            if (mode == "sleep")
            {
                await Task.Delay(TimeSpan.FromSeconds(30));
            }
            if (mode == "flood")
            {
                Console.Write(new string('x', 70 * 1024));
                return 0;
            }
            return mode switch
            {
                "valid" => 0,
                "invalid" => MapPackProcessValidator.InvalidArtifactExitCode,
                "transient" => MapPackProcessValidator.TransientFailureExitCode,
                "crash" => 1,
                _ => 7,
            };
        }

        (string Name, Func<Task> Run)[] tests =
        [
            ("strong ETag resumes with If-Range", StrongEtagResumeAsync),
            ("a folder that shares records needs their archive", SharedArchivesNeedTheirBase),
            ("changed ETag restarts a cancelled transfer", ChangedEtagRestartsAsync),
            ("range refusal restarts instead of appending", RangeRefusalRestartsAsync),
            ("416 resume refusal clears state and restarts", RangeNotSatisfiableRestartsAsync),
            ("invalid 206 resume metadata is rejected", InvalidPartialResponseIsRejectedAsync),
            ("hash mismatch preserves the active pair", HashMismatchPreservesActiveAsync),
            ("offline import shares validation and cleanup", OfflineImportSharesValidationAsync),
            ("manifest and disk bounds fail before transfer", BoundsFailBeforeTransferAsync),
            ("manifest loading is bounded and rejects unknown fields", ManifestLoadingIsBoundedAsync),
            ("release map source preserves packaged precedence", ReleaseMapSourcePrecedence),
            ("publisher-signed release fixture verifies", PublisherFixtureVerifies),
            ("tampered channel and release are rejected", TamperedChannelIsRejected),
            ("managed release verifier checks an RFC 6979 vector", ManagedReleaseSignatureChecksKnownVector),
            ("channel signature falls back after platform crypto fails", ChannelSignatureFallsBackAfterCryptoFailure),
            ("release path rule matches the publisher", ReleasePathRuleMatchesPublisher),
            ("channel install downloads verifies and resumes", ChannelInstallDownloadsVerifiesAndResumes),
            ("support logs stay inside the selected install and filter secrets", SupportBundleUsesSelectedInstall),
            ("setup run log timestamps lines, rotates previous run, and times stages", SetupRunLogTimestampsRotatesAndTimesStagesAsync),
            ("parallel folder budget scales for small and large machines", ParallelFolderBudgetScalesForSmallAndLargeMachines),
            ("map terrain identity cache reuses verified terrain and bypasses repair", MapTerrainIdentityCacheReusesVerifiedTerrainAndBypassesRepairAsync),
            ("failed export detail is the last setup log line", ProcessorFailureEndsWithExportDetail),
            ("setup waits for the incomplete DAT decision", ProcessorWaitsForIncompleteDatDecision),
            ("world set activation reuses verified files", WorldSetActivationReusesVerifiedFiles),
            ("world set files are built from installed blocks", WorldSetFilesAreBuiltFromInstalledBlocks),
            ("a world set block problem falls back to the whole file", WorldSetBlockProblemsFetchTheWholeFile),
            ("an interrupted world set update keeps what it built", InterruptedWorldSetUpdateResumes),
            ("unused world sets are removed", UnusedWorldSetsAreRemoved),
            ("an older server set stays until the new one is installed", OlderServerSetStaysUntilTheNewOneIsInstalled),
            ("server map selects and activates one world", ServerMapSelectsAndActivatesOneWorldAsync),
            ("world update prompt names each component", WorldUpdatePromptNamesEachComponent),
            ("gzip objects decompress and verify", GzipObjectsDecompressAndVerify),
            ("many small objects run beside the large ones", ManySmallObjectsRunBesideTheLargeOnes),
            ("a failed object mid-run stops the pass and resumes", FailedObjectMidRunStopsThePassAndResumes),
            ("a dropped large object resumes with a range request", DroppedLargeObjectResumesWithRange),
            ("hostile sources and links are refused", HostileSourcesAndLinksAreRefused),
            ("channel trust rules", ChannelTrustRules),
            ("the launch-time check decides", LaunchTimeCheckDecides),
            ("the launch-time check waits for a slow pointer", LaunchTimeCheckWaitsForSlowPointer),
            ("the channel choice resolves", ChannelChoiceResolves),
            ("setup's screens lay out in the brand theme", SetupScreensLayOut),
            ("installed setup opens at the page with every choice", InstalledSetupOpensAtEveryChoice),
            ("the terms read as plain text", TermsReadAsPlainText),
            ("showing the details shows the newest lines", DetailsShowTheNewestLines),
            ("a server folder with two DATs takes the rest from the normal one", TwoDatFolderIsCompleted),
            ("a changed DAT folder offers Prepare now", ChangedDatFolderOffersPrepareNow),
            ("the lobby's Prepare now hands back to the game", LobbyPrepareHandsBackToTheGame),
            ("update progress follows every content pass", UpdateProgressFollowsContentPasses),
            ("install needs the player's agreement to the terms", InstallNeedsTheTerms),
            ("the done page offers Play now after an install", DonePageOffersPlayNowAfterAnInstall),
            ("channels own their roots", ChannelsOwnTheirRoots),
            ("legacy updates follow the installed channel", LegacyUpdateFollowsInstalledChannel),
            ("channel shell entries stay separate", ChannelShellEntriesStaySeparate),
            ("dead entries of cut-short test runs are removed", DeadTestEntriesAreRemoved),
            ("a channel with nothing published is not offered", UnpublishedChannelIsNotOffered),
            ("a version's setup finds its root", VersionSetupFindsItsRoot),
            ("a newer release links from the installed one", NewerReleaseLinksFromTheInstalledOne),
            ("the hand-off stages the offered setup", HandoffStagesTheOfferedSetup),
            ("a Windows Security block is recognised", WindowsSecurityBlockIsRecognised),
            ("the launch-time update works under a linked install root", LaunchUpdateWorksUnderALinkedInstallRoot),
            ("replacing a read-only linked file keeps its other name", ReplacingAReadOnlyLinkedFileKeepsItsOtherName),
            ("the updater document is checked against the pointer", UpdaterDocumentIsCheckedAgainstThePointer),
            ("a pieced file installs and updates from the installed pieces", PiecedFileInstallsAndUpdatesFromTheInstalledPieces),
            ("bad pieces never produce a file", BadPiecesNeverProduceAFile),
            ("map pairs are seeded from the installed version", MapPairsAreSeededFromTheInstalledVersion),
            ("the install root length follows the release", InstallRootLengthFollowsTheRelease),
            ("an update that would not fit fails before download", AnUpdateThatWouldNotFitFailsBeforeDownload),
            ("a generated export path that would not fit fails before download", GeneratedExportPathWouldNotFitFailsBeforeDownload),
            ("update.json and current.json record channel and previous", UpdateSettingsAndCurrentRecordPreviousAndChannel),
            ("update.json records the game folder as setup writes it", UpdateJsonRecordsTheGameFolderAsWritten),
            ("old DDD patches are imported for the original DAT source only", ImportLegacyDatOverlay),
            ("world staging follows compatible endpoint patches", WorldInputsFollowDatAssignments),
            ("joined servers' changes are prepared after the game closes", ServerPatchesArePreparedAfterTheGameClosesAsync),
            ("waiting folders are prepared one by one and survive interruptions", WaitingFoldersArePreparedAsync),
            ("folders are prepared quietly beside a game", FoldersArePreparedQuietlyBesideAGameAsync),
            ("a memory shortage has its own title", AMemoryShortageHasItsOwnTitleAsync),
            ("a waiting folder keeps the version it is ready in", WaitingFolderKeepsItsLastReadyVersionAsync),
            ("an install lets the player in after the first waiting folder", InstallLetsThePlayerInAfterTheFirstFolderAsync),
            ("folder progress moves on and never back", FolderProgressMovesOnAndNeverBack),
            ("a game folder without acclient.exe installs without a note", GameFolderWithoutClientInstallsWithoutANote),
            ("the mods page shows the last launch and saves the toggle", ModsPageShowsTheLastLaunchAndSavesTheToggle),
            ("the mods page says when mods were off", ModsPageSaysWhenModsWereOff),
            ("the mods page before an install", ModsPageBeforeAnInstall),
            ("retirement keeps the versions named and versions in use", RetirementKeepsCurrentPreviousAndVersionsInUse),
            ("retirement waits out a brief hold", RetirementWaitsOutABriefHold),
            ("retirement restores the installed version set aside", RetirementRestoresTheInstalledVersionSetAside),
            ("an update leaves only the current version", AnUpdateLeavesOnlyTheCurrentVersion),
            ("front door placement and the current.json commit point", FrontDoorAndCommitPoint),
            ("the host is the version's game\\MattekarHost.exe", HostIsTheVersionsMattekarHost),
            ("processor runs in place with the shared cache", ProcessorRunsInPlace),
            ("the Apps & Features entry is written, updated and removed", UninstallEntryIsWrittenUpdatedAndRemoved),
            ("uninstall refuses while the install is in use", UninstallRefusesWhileInUse),
            ("uninstall removes the install and keeps settings when asked", UninstallRemovesTheInstall),
            ("uninstall removes its own folder after it exits", UninstallRemovesItsOwnFolderAfterExit),
            ("uninstall settles the saved passwords", UninstallSettlesTheSavedPasswords),
            ("uninstall removes only its own Start-menu shortcut", UninstallRemovesOnlyItsOwnShortcut),
            ("folders Setup refuses to install into, and why", InstallFolderRefusals),
            ("Setup finds an install in another folder", SetupFindsAnInstallElsewhere),
            ("saved passwords are named as the game names them", CredentialNamesMatchTheGames),
            ("a finished move removes the earlier copy", FinishedMoveRemovesTheEarlierCopy),
            ("an install is not moved onto another", MoveRefusals),
            ("a move ends only the launcher that waited", LauncherIsTheOneThatWaited),
            ("a refusal names the room Setup's pages name", RoomIsOneFigure),
            ("Setup moves an install, and a failed move leaves it alone", SetupMovesAnInstallAsync),
            ("the folder page chooses the folder", FolderPageChoosesTheFolder),
            ("staging reparse points are rejected", StagingReparsePointIsRejectedAsync),
            ("transport timeouts are retried", TransportTimeoutIsRetriedAsync),
            ("process validator maps success failure and cancellation", ProcessValidatorMapsResultsAsync),
            ("bounded process deadline includes inherited output pipes", InheritedPipeDeadlineIsBoundedAsync),
            ("a held processor output pipe does not hold setup", ProcessorOutputDrainIsBoundedAsync),
            ("the exit watchdog ends setup and logs it", ExitWatchdogEndsAndLogsAsync),
            ("bounded processes run without power throttling", BoundedProcessRunsAtFullSpeedAsync),
            ("real validator stages the committed ACMP fixture", RealValidatorStagesFixtureAsync),
            ("map stage failures preserve wizard exit semantics", MapStageFailureExitCodes),
            ("wizard exposes only the cookless processor", ProcessorSelection),
            ("source identity process is bounded and fail closed", SourceIdentityProcessIsBoundedAsync),
            ("retail map source cache reuses only verified export inputs", MapSourceCacheReusesVerifiedInputsAsync),
            ("artifact catalog selects one exact supported source", ArtifactCatalogSelectsExactSourceAsync),
            ("configured map setup wires observation selection and staging", ConfiguredMapSetupStagesAsync),
            ("map activation installs repairs and retains last known good", MapActivationLifecycleAsync),
            ("map activation move failure restores the active pair", MapActivationMoveFailureRollsBackAsync),
            ("interrupted rollback retains the restored previous pair", InterruptedRollbackRecoversAsync),
            ("committed cleanup interruption resumes deterministically", CommittedCleanupInterruptionRecoversAsync),
            ("base activation failure rolls both participants back", BaseActivationFailureRollsBackAsync),
            ("base rollback failure retains a recoverable transaction", BaseRollbackFailureRetainsTransactionAsync),
            ("interrupted committed activation recovers without guessing", CommittedActivationRecoversAsync),
            ("prepared activation recovery removes an incomplete next pair", PreparedActivationRecoversAsync),
            ("activation recovery does not require a selected artifact", RecoveryWithoutSelectionAsync),
            ("committed recovery rejects a swapped valid generation", SwappedCommittedGenerationRollsBackAsync),
            ("recovery fails closed without its previous generation", MissingPreviousGenerationFailsClosedAsync),
            ("last-known-good reparse children are never promoted", LastKnownGoodReparseIsRejectedAsync),
            ("activation journal is bounded and fails closed", ActivationJournalFailsClosedAsync),
            ("the system check evaluates fake caps", SystemCheckEvaluatesFakeCaps),
            ("the system check runs on this machine", SystemCheckRunsOnThisMachine),
            ("cache access recognises access-denied exceptions", CacheAccessRecognisesAccessDeniedExceptions),
            ("retail map source cache recovers from denied ACLs", MapSourceCacheRecoversFromDeniedAclsAsync),
            ("system check cache recovers from denied ACLs", SystemCheckCacheRecoversFromDeniedAclsAsync),
            ("map staging recovers from denied cache files", MapStagingRecoversFromDeniedCacheFilesAsync),
            ("map staging recovers from denied directories", MapStagingRecoversFromDeniedDirectoriesAsync),
            ("setup auxiliary caches recover from denied ACLs", SetupAuxiliaryCachesRecoverFromDeniedAclsAsync),
            ("setup finishes with denied wizard cache files", SetupFinishesWithDeniedWizardCacheAsync),
            ("parallel folders buffer readable logs and preserve previous on failure", ParallelFoldersBufferReadableLogsAndPreservePreviousOnFailureAsync),
            ("patched servers prepare side by side, and one failing keeps the others", PatchedServersPrepareSideBySideAsync),
            ("front door placement survives denied leftovers", FrontDoorPlacementSurvivesDeniedLeftovers),
            ("setup lock recovers from a denied leftover", SetupLockRecoversFromDeniedLeftover),
            ("mods list survives an unreadable folder", ModsListSurvivesUnreadableFolder),
            ("unreadable update settings are not overwritten", UnreadableUpdateSettingsAreNotOverwritten),
            ("an elevated run warns, a watched run asks", ElevationWarningFollowsTheRun),
            ("setup waits for a closed game that is still exiting", SetupWaitsForAClosingGameAsync),
            ("setup goes on after a forced close", SetupGoesOnAfterAForcedCloseAsync),
            ("a forced close never ends another program or an open game", ForcedCloseEndsOnlyTheLeftoverGameAsync),
            ("setup says at once when a game is open", SetupSaysWhenAGameIsOpenAsync),
            ("setup gives up on a game that never finishes closing", SetupGivesUpOnAGameThatStaysAsync),
            ("cancel works while setup waits for a game", CancelWorksWhileWaitingForAGameAsync),
            ("bandwidth throttle paces and backs off without delaying traffic", BandwidthThrottlePacesAndBacksOffAsync),
            ("background root isolation and low-priority budget", BackgroundRootIsolationAndBudget),
            ("prepared update verifies integrity and fails closed", PreparedUpdateVerifiesIntegrityAndFailsClosed),
            ("updates page and background notice lay out and honor setting", UpdatesPageAndNoticeLayoutAndOfflineSafety),
            ("offline next launch preserves prepared update receipt", OfflineLaunchPreservesPreparedUpdateAsync),
        ];

        if (args.Length == 2 && args[0] == "--only")
        {
            tests = tests.Where(test => test.Item1.Contains(args[1], StringComparison.OrdinalIgnoreCase)).ToArray();
        }
        int failures = 0;
        // Every install a test commits is listed under a scratch key: never in Windows' installed apps, and so never in
        // the Start menu either (#10399).
        using TestRegistry installedApps = new();
        TestRegistry.RemoveDead();
        Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, installedApps.Parent);
        foreach ((string name, Func<Task> run) in tests)
        {
            try
            {
                await run();
                Console.WriteLine($"PASS: {name}");
            }
            catch (Exception exception)
            {
                failures++;
                Console.Error.WriteLine($"FAIL: {name}: {exception}");
            }
        }
        Console.WriteLine($"Map artifact downloader tests: {tests.Length - failures}/{tests.Length} passed");
        return failures == 0 ? 0 : 1;
    }

    private static Task ProcessorSelection()
    {
        string tools = System.IO.Path.Combine("root", "tools");
        string cookless = PackRunner.ProcessorScript(tools);
        Equal("cookless_content_pack_v1.py", System.IO.Path.GetFileName(cookless),
              "default processor");
        Equal("rendition", System.IO.Path.GetFileName(
                  System.IO.Path.GetDirectoryName(cookless)!), "cookless processor directory");
        True(PackRunner.CooklessExpectedSeconds.ContainsKey("export"),
             "cookless ETA includes export");
        True(PackRunner.CooklessExpectedSeconds.ContainsKey("base"),
             "cookless ETA includes Base placement");
        False(PackRunner.CooklessExpectedSeconds.ContainsKey("cook"),
              "cookless ETA excludes cook");
        return Task.CompletedTask;
    }

    private static async Task<MapArtifactReady> WriteReadyAsync(
        string installRoot,
        MapArtifactManifest manifest,
        byte[] pack,
        byte[] identity)
    {
        string ready = ReadyPath(installRoot, manifest);
        Directory.CreateDirectory(ready);
        string packPath = System.IO.Path.Combine(
            ready, MapArtifactDownloader.PackFileName);
        string identityPath = System.IO.Path.Combine(
            ready, MapArtifactDownloader.IdentityFileName);
        await File.WriteAllBytesAsync(packPath, pack);
        await File.WriteAllBytesAsync(identityPath, identity);
        return new MapArtifactReady(
            manifest, new MapArtifactStage(packPath, identityPath));
    }

    private static string ActivationJournalPath(string installRoot) =>
        System.IO.Path.Combine(
            installRoot,
            MapArtifactDownloader.MapRootDirectoryName,
            MapArtifactActivator.ActivationDirectoryName,
            MapArtifactActivator.JournalFileName);

    private static MapActivationJournal ActivationJournal(
        MapArtifactManifest manifest,
        string transactionId,
        string state,
        bool hadActive,
        MapArtifactManifest? previousManifest = null)
    {
        MapArtifactManifest previous = previousManifest ?? manifest;
        return new MapActivationJournal
        {
            Schema = MapArtifactActivator.JournalSchema,
            TransactionId = transactionId,
            State = state,
            HadActive = hadActive,
            PackBytes = manifest.Pack.Bytes,
            PackSha256 = manifest.Pack.Sha256,
            IdentityBytes = manifest.Identity.Bytes,
            IdentitySha256 = manifest.Identity.Sha256,
            SourceIdentitySha256 = manifest.SourceIdentitySha256,
            MinimumMapFormat = manifest.MinimumMapFormat,
            MaximumMapFormat = manifest.MaximumMapFormat,
            PreviousMapFormat = MapArtifactDownloader.MaximumCompiledMapFormat,
            PreviousPackBytes = hadActive ? previous.Pack.Bytes : 0,
            PreviousPackSha256 = hadActive ? previous.Pack.Sha256 : "",
            PreviousIdentityBytes = hadActive ? previous.Identity.Bytes : 0,
            PreviousIdentitySha256 = hadActive ? previous.Identity.Sha256 : "",
        };
    }

    private static string FindRepoRoot()
    {
        for (DirectoryInfo? directory = new(AppContext.BaseDirectory);
             directory is not null;
             directory = directory.Parent)
        {
            if (File.Exists(System.IO.Path.Combine(
                    directory.FullName, "tools", "map", "map_pack.py")))
            {
                return directory.FullName;
            }
        }
        throw new DirectoryNotFoundException("repository root was not found from the test executable");
    }

    private static MapArtifactManifest Manifest(string baseUrl, byte[] pack, byte[] identity)
    {
        return new MapArtifactManifest
        {
            Schema = MapArtifactDownloader.ManifestSchema,
            AssetId = MapArtifactDownloader.AssetId,
            SourceIdentitySha256 = TestSourceIdentity,
            MinimumMapFormat = MapArtifactDownloader.MinimumCompiledMapFormat,
            MaximumMapFormat = MapArtifactDownloader.MaximumCompiledMapFormat,
            Pack = FileManifest(baseUrl + "pack", pack),
            Identity = FileManifest(baseUrl + "identity", identity),
        };
    }

    private static MapArtifactFile FileManifest(string url, byte[] bytes)
    {
        string hash = Sha256(bytes);
        return new MapArtifactFile
        {
            Bytes = bytes.Length,
            Sha256 = hash,
            Volumes =
            [
                new MapArtifactVolume { Url = url, Bytes = bytes.Length, Sha256 = hash },
            ],
        };
    }

    private static MapArtifactVolume Volume(string url, byte[] bytes)
    {
        return new MapArtifactVolume
        {
            Url = url,
            Bytes = bytes.Length,
            Sha256 = Sha256(bytes),
        };
    }

    private static string ReadyPath(string installRoot, MapArtifactManifest manifest)
    {
        return System.IO.Path.Combine(installRoot, MapArtifactDownloader.MapRootDirectoryName,
            MapArtifactDownloader.StagingDirectoryName, manifest.Pack.Sha256, "ready");
    }

    private static byte[] PatternBytes(int count, int seed)
    {
        byte[] bytes = new byte[count];
        for (int index = 0; index < bytes.Length; index++)
        {
            bytes[index] = (byte)((index * 31 + seed) & 0xff);
        }
        return bytes;
    }

    private static string Sha256(byte[] bytes) =>
        Convert.ToHexString(SHA256.HashData(bytes)).ToLowerInvariant();

    private static string TestSourceIdentity { get; } = Sha256(PatternBytes(64, 107));

    private static byte[] IdentityBytes(byte[] pack)
    {
        string json = "{\"schema\":\"mattekar.map-pack-identity.v1\","
            + $"\"pack\":{{\"bytes\":{pack.Length},\"sha256\":\"{Sha256(pack)}\"}},"
            + $"\"runtime\":{{\"minimum_map_format\":{MapArtifactDownloader.MinimumCompiledMapFormat},\"maximum_map_format\":{MapArtifactDownloader.MaximumCompiledMapFormat}}},"
            + $"\"source_identity\":{{\"sha256\":\"{TestSourceIdentity}\"}}}}";
        return Encoding.ASCII.GetBytes(json);
    }

    private static TaskCompletionSource NewSignal() =>
        new(TaskCreationOptions.RunContinuationsAsynchronously);

    private static async Task WriteHeadersAsync(
        Stream stream, string status, int contentLength, string etag, string? contentRange = null)
    {
        StringBuilder headers = new();
        headers.Append($"HTTP/1.1 {status}\r\n");
        headers.Append($"Content-Length: {contentLength}\r\n");
        headers.Append($"ETag: {etag}\r\n");
        if (contentRange is not null)
        {
            headers.Append($"Content-Range: {contentRange}\r\n");
        }
        headers.Append("Connection: close\r\n\r\n");
        await stream.WriteAsync(Encoding.ASCII.GetBytes(headers.ToString()));
    }

    private static void Equal<T>(T expected, T actual, string label)
    {
        if (!EqualityComparer<T>.Default.Equals(expected, actual))
        {
            throw new InvalidOperationException($"{label}: expected {expected}, got {actual}");
        }
    }

    private static void False(bool value, string label)
    {
        if (value)
        {
            throw new InvalidOperationException(label);
        }
    }

    private static void True(bool value, string label)
    {
        if (!value)
        {
            throw new InvalidOperationException(label);
        }
    }

    private static void SequenceEqual(byte[] expected, byte[] actual, string label)
    {
        if (!expected.AsSpan().SequenceEqual(actual))
        {
            throw new InvalidOperationException($"{label}: byte sequences differ");
        }
    }

    private static void Throws<ExceptionType>(Action action) where ExceptionType : Exception
    {
        try
        {
            action();
        }
        catch (ExceptionType)
        {
            return;
        }
        throw new InvalidOperationException($"expected {typeof(ExceptionType).Name}");
    }

    private static async Task<ExceptionType> ThrowsAsync<ExceptionType>(Func<Task> action)
        where ExceptionType : Exception
    {
        try
        {
            await action();
        }
        catch (ExceptionType exception)
        {
            return exception;
        }
        throw new InvalidOperationException($"expected {typeof(ExceptionType).Name}");
    }
}
