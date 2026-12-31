using System.Diagnostics;
using System.IO;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Text.Json;
using ACSetupWizard;

internal static partial class Program
{
    private static Task ParallelFolderBudgetScalesForSmallAndLargeMachines()
    {
        // Small machine (4 cores, 5 GiB available): stays serial with 1 export worker.
        FolderParallelBudget small = ParallelFolderBudget.Compute(3, 4, 5UL << 30);
        Equal(1, small.MaxParallelFolders, "small machine runs folders serially");
        Equal(1, small.ExportWorkersPerFolder, "small machine caps export workers");

        // Mid-range machine (8 cores, 10 GiB available, 3 folders): 2 folders side by side.
        FolderParallelBudget medium = ParallelFolderBudget.Compute(3, 8, 10UL << 30);
        Equal(2, medium.MaxParallelFolders, "10 GiB machine runs 2 folders in parallel");
        Equal(1, medium.ExportWorkersPerFolder, "workers divide across parallel folders");

        // Large machine (32 threads, 48 GiB available, 3 folders): all 3 in parallel, 2 workers each.
        FolderParallelBudget large = ParallelFolderBudget.Compute(3, 32, 48UL << 30);
        Equal(3, large.MaxParallelFolders, "large machine runs 3 folders in parallel");
        Equal(2, large.ExportWorkersPerFolder, "8 total workers split across 3 folders");

        // Single folder gets the full worker cap.
        FolderParallelBudget single = ParallelFolderBudget.Compute(1, 32, 48UL << 30);
        Equal(1, single.MaxParallelFolders, "single folder stays 1");
        Equal(8, single.ExportWorkersPerFolder, "single folder gets full export workers");
        Equal(8, ParallelFolderBudget.Compute(1, 16, 10UL << 30).ExportWorkersPerFolder, "a 16 GB machine does too");
        Equal(4, ParallelFolderBudget.Compute(1, 16, 5UL << 30).ExportWorkersPerFolder, "an 8 GB machine gets half");

        // Many folders stay capped at 4 concurrent processes.
        FolderParallelBudget many = ParallelFolderBudget.Compute(6, 32, 64UL << 30);
        Equal(4, many.MaxParallelFolders, "parallel folders capped at 4");
        Equal(2, many.ExportWorkersPerFolder, "workers split across 4 folders");

        // Drives with a seek penalty (or unknown storage) stay serial even on large hosts.
        FolderParallelBudget hdd = ParallelFolderBudget.Compute(3, 32, 64UL << 30, noSeekPenalty: false);
        Equal(1, hdd.MaxParallelFolders, "seek-penalty or unknown drive stays serial across folders");
        Equal(8, hdd.ExportWorkersPerFolder, "serial folder keeps full worker cap");

        // Unknown / unresolvable volume paths fail closed (noSeekPenalty = false).
        Equal(false, ParallelFolderBudget.HasNoSeekPenalty(""), "empty path fails closed");
        Equal(false, ParallelFolderBudget.HasNoSeekPenalty(@"\\nonexistent-share-9913\missing\cache"),
            "UNC path fails closed to serial");
        return Task.CompletedTask;
    }

    private static async Task MapTerrainIdentityCacheReusesVerifiedTerrainAndBypassesRepairAsync()
    {
        using TestDirectory temp = new();
        string versionDir = Path.Combine(temp.Path, "versions", NewVersion);
        string tools = Path.Combine(versionDir, "tools");
        string game = Path.Combine(versionDir, "game");
        string cache = Path.Combine(temp.Path, "cache");
        string dat = GameFolder(temp.Path, "dd-dats");
        Directory.CreateDirectory(tools);
        Directory.CreateDirectory(cache);

        string slotKey = "10086-10009-10002-" + new string('a', 64);
        string localRoot = Path.Combine(game, "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        string setDir = Path.Combine(localRoot, slotKey, "Sets", new string('b', 64));
        Directory.CreateDirectory(setDir);

        static object DatStamps(string dir)
        {
            var dict = new Dictionary<string, object>();
            foreach (string name in new[] { "client_portal.dat", "client_cell_1.dat", "client_local_English.dat", "client_highres.dat" })
            {
                FileInfo info = new(Path.Combine(dir, name));
                long mtimeNs = (info.LastWriteTimeUtc.Ticks - DateTime.UnixEpoch.Ticks) * 100L;
                dict[name] = new { bytes = info.Length, mtime_ns = mtimeNs.ToString() };
            }
            return dict;
        }

        void WriteSources()
        {
            var sources = new
            {
                @default = slotKey,
                slots = new[]
                {
                    new
                    {
                        key = slotKey,
                        dat,
                        overlay = (string?)null,
                        dat_files = DatStamps(dat),
                        overlay_files = new { },
                    },
                },
            };
            File.WriteAllBytes(Path.Combine(localRoot, "sources.json"), JsonSerializer.SerializeToUtf8Bytes(sources));
        }

        string contentId = new('b', 64);

        void WriteInstallRecord(string terrainWorldSha, string terrainControlSha,
            bool corruptActiveChecksum = false, bool mismatchRecordHash = false,
            ulong recordGeneration = 1, string recordPackId = "classic-dat-local")
        {
            var record = new
            {
                state = 1,
                local_content_id = contentId,
                commit_generation = recordGeneration,
                local_pack_id = recordPackId,
                loose = new[]
                {
                    new { name = "AcAssets/terrain_world.bin", bytes = 1024, sha256 = terrainWorldSha },
                    new { name = "AcAssets/terrain_control.bin", bytes = 2048, sha256 = terrainControlSha },
                },
            };
            byte[] recordBytes = JsonSerializer.SerializeToUtf8Bytes(record);
            File.WriteAllBytes(Path.Combine(setDir, "install.json"), recordBytes);
            string recordSha = mismatchRecordHash
                ? new string('f', 64)
                : Convert.ToHexStringLower(SHA256.HashData(recordBytes));
            string setRel = $"Sets/{contentId}";
            string recordRel = $"Sets/{contentId}/install.json";
            string checksum = MapTerrainIdentityCache.ComputeActiveChecksum(
                1, 1, setRel, "classic-dat-local", contentId, recordRel, recordSha,
                false, new byte[32], 0);
            if (corruptActiveChecksum)
            {
                checksum = new string('0', 64);
            }
            var active = new
            {
                schema = "mattekar.rendition-active.v1",
                record_version = 1,
                commit_generation = 1,
                set_relative_path = setRel,
                pack_id = "classic-dat-local",
                content_id = contentId,
                install_record_path = recordRel,
                install_record_sha256 = recordSha,
                previous_content_id = (string?)null,
                previous_generation = (ulong?)null,
                active_checksum = checksum,
            };
            File.WriteAllBytes(Path.Combine(localRoot, slotKey, "active.json"), JsonSerializer.SerializeToUtf8Bytes(active));
        }

        WriteSources();
        string worldSha1 = new('1', 64);
        string ctrlSha1 = new('2', 64);
        string terrainHash1 = new('3', 64);
        string controlHash1 = new('4', 64);
        WriteInstallRecord(worldSha1, ctrlSha1);

        int calls = 0;
        List<string> logs = [];
        Task<(string, string)> Compute(CancellationToken _)
        {
            calls++;
            return Task.FromResult((terrainHash1, controlHash1));
        }

        // First call computes and caches.
        var first = await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
        Equal((terrainHash1, controlHash1), first, "first call returns computed terrain");
        Equal(1, calls, "first call invokes compute once");

        // Second call reuses the cache with 0 compute invocations.
        var second = await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
        Equal((terrainHash1, controlHash1), second, "second call returns cached terrain");
        Equal(1, calls, "second call hits cache");

        // Repair (bypassCache: true) always recomputes.
        var repaired = await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: true, Compute, logs.Add, CancellationToken.None);
        Equal((terrainHash1, controlHash1), repaired, "repair returns recomputed terrain");
        Equal(2, calls, "repair bypasses terrain cache");

        // Changing terrain_control.bin SHA-256 invalidates the cache key.
        WriteInstallRecord(worldSha1, new string('5', 64));
        await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
        Equal(3, calls, "changed terrain_control.bin digest misses cache");

        // Restoring original record hits again, until commit binding or DAT stamp fails.
        WriteInstallRecord(worldSha1, ctrlSha1);
        await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
        Equal(3, calls, "original terrain digest hits cache again");

        // Replaced install.json whose SHA-256 does not match active.json's install_record_sha256
        // must fail closed and recompute.
        WriteInstallRecord(worldSha1, ctrlSha1, mismatchRecordHash: true);
        await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
        Equal(4, calls, "mismatched install_record_sha256 rejects terrain cache key");

        // Corrupted active_checksum must also fail closed and recompute.
        WriteInstallRecord(worldSha1, ctrlSha1, corruptActiveChecksum: true);
        await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
        Equal(5, calls, "corrupted active_checksum rejects terrain cache key");

        // Mismatched commit_generation or local_pack_id between active.json and install.json must fail closed.
        WriteInstallRecord(worldSha1, ctrlSha1, recordGeneration: 2);
        await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
        Equal(6, calls, "mismatched commit_generation rejects terrain cache key");

        WriteInstallRecord(worldSha1, ctrlSha1, recordPackId: "other-pack");
        await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
        Equal(7, calls, "mismatched local_pack_id rejects terrain cache key");

        WriteInstallRecord(worldSha1, ctrlSha1);
        string portalDat = Path.Combine(dat, "client_portal.dat");
        File.SetLastWriteTimeUtc(portalDat, File.GetLastWriteTimeUtc(portalDat).AddSeconds(5));
        await MapTerrainIdentityCache.GetOrComputeAsync(
            tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
        Equal(8, calls, "changed DAT stamp invalidates terrain cache lookup");

        // Denied ACL on the cache files recovers via CacheAccess.SetAsideFile instead of failing.
        WriteSources();
        string[] cacheFiles = Directory.EnumerateFiles(Path.Combine(cache, "map-terrain-identity"), "*.json").ToArray();
        FileSystemAccessRule denyRead = new(
            new SecurityIdentifier(WellKnownSidType.WorldSid, null),
            FileSystemRights.ReadData, AccessControlType.Deny);
        foreach (string file in cacheFiles)
        {
            FileInfo info = new(file);
            FileSecurity sec = info.GetAccessControl();
            sec.AddAccessRule(denyRead);
            info.SetAccessControl(sec);
        }
        try
        {
            await MapTerrainIdentityCache.GetOrComputeAsync(
                tools, game, cache, dat, null, bypassCache: false, Compute, logs.Add, CancellationToken.None);
            Equal(9, calls, "denied terrain cache file falls back to recomputing");
        }
        finally
        {
            foreach (string file in cacheFiles)
            {
                if (File.Exists(file))
                {
                    FileInfo info = new(file);
                    FileSecurity sec = info.GetAccessControl();
                    sec.RemoveAccessRule(denyRead);
                    info.SetAccessControl(sec);
                }
            }
        }
    }

    private static async Task ParallelFoldersBufferReadableLogsAndPreservePreviousOnFailureAsync()
    {
        using TestDirectory scratch = new();
        using TestRegistry registry = new();
        string? previousRegistry = Environment.GetEnvironmentVariable(UninstallEntry.ParentVariable);
        try
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, registry.Parent);
            string root = Path.Combine(scratch.Path, "install");
            string dat1 = GameFolder(scratch.Path, "dat-retail");
            string dat2 = GameFolder(scratch.Path, "dat-custom-a");
            string dat3 = GameFolder(scratch.Path, "dat-custom-b");

            // Fake processor logs its argv and DAT folder name across two sleeps so concurrent
            // passes overlap in time, and optionally fails when a marker file exists.
            string argsDir = Path.Combine(scratch.Path, "recorded-args");
            Directory.CreateDirectory(argsDir);
            string failMarker = Path.Combine(scratch.Path, "fail-folder-2");
            string processor = $$"""
                import json, os, sys, time
                from pathlib import Path
                argv = sys.argv[1:]
                dat = argv[argv.index("--dat") + 1]
                name = Path(dat).name
                print(f"[fake] start {name}", flush=True)
                time.sleep(0.25)
                if name == "dat-custom-a" and Path({{JsonSerializer.Serialize(failMarker)}}).exists():
                    print(f"[cookless] export step failed: simulated: {name}", flush=True)
                    sys.exit(1)
                print(f"[fake] finish {name}", flush=True)
                tag = "1" if name == "dat-retail" else ("2" if name == "dat-custom-a" else "3")
                print(f"[cookless] Local DAT source: 2072-982-99{tag}-" + tag * 64, flush=True)
                Path({{JsonSerializer.Serialize(argsDir)}}).joinpath(f"{name}.json").write_text(json.dumps(argv))
                """;

            SyntheticRelease MakeRelease(string version) => new(new Dictionary<string, byte[]>
            {
                ["setup/Mattekar.exe"] = PatternBytes(256, 41),
                ["game/MattekarHost.exe"] = PatternBytes(256, 42),
                ["tools/rendition/cookless_content_pack_v1.py"] = Encoding.UTF8.GetBytes(processor),
                ["tools/rendition/dat_source_v1.py"] = Encoding.ASCII.GetBytes("# keyed\n"),
                ["tools/rendition/shared_archives_v1.py"] = Encoding.ASCII.GetBytes("# shares\n"),
            }, version);

            // Seed v1 as the current install with 3 configured DAT folders.
            SyntheticRelease release1 = MakeRelease(OldVersion);
            string keyPath1 = Path.Combine(scratch.Path, "key1.b64");
            File.WriteAllText(keyPath1, Convert.ToBase64String(release1.PublicKey));
            await using (HostedReleaseLoopbackServer server1 = new(release1.Hosted))
            {
                StartOptions opts1 = new()
                {
                    Root = root, DatDir = dat1, Auto = true,
                    ChannelUrl = server1.BaseUrl + "channels/stable.json", TrustKeyPath = keyPath1,
                };
                int rc1 = await OnUiThreadAsync(() => new MainWindow(opts1).InstallAsync(CancellationToken.None));
                Equal(0, rc1, "initial v1 install succeeds");
            }
            PlayerLayout.UpdateSettings v1Settings = PlayerLayout.ReadUpdateSettings(root)!;
            PlayerLayout.WriteUpdateSettings(root, v1Settings with
            {
                DatFolders =
                [
                    new(PlayerDatFolders.RetailId, "Retail", dat1),
                    new("custom-a", "Custom A", dat2),
                    new("custom-b", "Custom B", dat3),
                ],
            });

            // Now update to v2: all 3 folders run in parallel with --previous-local and readable grouped logs.
            SyntheticRelease release2 = MakeRelease(NewVersion);
            string keyPath2 = Path.Combine(scratch.Path, "key2.b64");
            File.WriteAllText(keyPath2, Convert.ToBase64String(release2.PublicKey));
            await using HostedReleaseLoopbackServer server2 = new(release2.Hosted);
            StartOptions opts2 = new()
            {
                Root = root, DatDir = dat1, Auto = true,
                ChannelUrl = server2.BaseUrl + "channels/stable.json", TrustKeyPath = keyPath2,
            };

            // First, simulate a failed update (folder 2 fails): current.json must keep OldVersion playable.
            File.WriteAllText(failMarker, "fail");
            int rcFail = await OnUiThreadAsync(() => new MainWindow(opts2).InstallAsync(CancellationToken.None));
            True(rcFail != 0, "failed folder fails the update");
            Equal(OldVersion, PlayerLayout.CurrentVersion(root),
                  "interrupted/failed parallel update keeps previous version current");
            File.Delete(failMarker);

            // Now run the clean update to v2.
            int rc2 = await OnUiThreadAsync(() => new MainWindow(opts2).InstallAsync(CancellationToken.None));
            Equal(0, rc2, "parallel 3-folder update succeeds");
            Equal(NewVersion, PlayerLayout.CurrentVersion(root), "current.json commits v2");

            // Check that each folder received --previous-local (not --verify-local) on update.
            foreach (string folderName in new[] { "dat-retail", "dat-custom-a", "dat-custom-b" })
            {
                string[] argv = JsonSerializer.Deserialize<string[]>(
                    File.ReadAllText(Path.Combine(argsDir, $"{folderName}.json")))!;
                True(argv.Contains("--previous-local"), $"{folderName} update receives --previous-local");
                False(argv.Contains("--verify-local"), $"{folderName} update does not set --verify-local");
                int beside = Array.IndexOf(argv, "--default-dat-beside");
                Equal(folderName == "dat-retail" ? null : dat1, beside < 0 ? null : argv[beside + 1],
                      $"{folderName} shares the records of the default folder prepared beside it");
            }

            // Check that MattekarSetup.log kept each folder's output in contiguous readable blocks
            // when parallelized (or sequentially on a 1-core machine).
            string logText = File.ReadAllText(Path.Combine(root, PlayerLayout.LogFileName));
            if (ParallelFolderBudget.Compute(3, Environment.ProcessorCount, ParallelFolderBudget.AvailableMemoryBytes()).MaxParallelFolders > 1)
            {
                foreach (string folderTag in new[] { "default DAT folder", "DAT folder 2 (Custom A)", "DAT folder 3 (Custom B)" })
                {
                    int begin = logText.IndexOf($"[wizard] ---- begin {folderTag} ----", StringComparison.Ordinal);
                    int end = logText.IndexOf($"[wizard] ---- end {folderTag} ----", StringComparison.Ordinal);
                    True(begin >= 0 && end > begin, $"{folderTag} log lines are grouped in a begin/end block");
                }
            }

            // Re-running Setup on v2 (Repair: current == version) passes --verify-local and omits --previous-local.
            int rcRepair = await OnUiThreadAsync(() => new MainWindow(opts2).InstallAsync(CancellationToken.None));
            Equal(0, rcRepair, "repair on v2 succeeds");
            foreach (string folderName in new[] { "dat-retail", "dat-custom-a", "dat-custom-b" })
            {
                string[] argv = JsonSerializer.Deserialize<string[]>(
                    File.ReadAllText(Path.Combine(argsDir, $"{folderName}.json")))!;
                True(argv.Contains("--verify-local"), $"{folderName} repair receives --verify-local");
                False(argv.Contains("--previous-local"), $"{folderName} repair omits --previous-local");
            }
        }
        finally
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, previousRegistry);
        }
    }

    // #8044: an update prepares the servers that patch the DATs side by side where the PC has room.
    private static async Task PatchedServersPrepareSideBySideAsync()
    {
        using TestDirectory scratch = new();
        using TestRegistry registry = new();
        string? previousRegistry = Environment.GetEnvironmentVariable(UninstallEntry.ParentVariable);
        try
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, registry.Parent);
            string root = Path.Combine(scratch.Path, "install");
            string dat = GameFolder(scratch.Path, "dat-retail");
            string baseKey = "2072-982-994-" + new string('a', 64);
            string record = Path.Combine(scratch.Path, "passes");
            Directory.CreateDirectory(record);
            // Registers the folder's slot as the real processor does, and notes when each server's pass ran.
            string processor = $$"""
                import json, sys, time
                from pathlib import Path
                argv = sys.argv[1:]
                dat = Path(argv[argv.index("--dat") + 1])
                if "--server-overlay" in argv:
                    server = Path(argv[argv.index("--server-overlay") + 1]).parent.parent.name
                    started = time.time()
                    time.sleep(2)
                    (Path({{JsonSerializer.Serialize(record)}}) / server).write_text(json.dumps([started, time.time()]))
                    sys.exit(1 if server.startswith("broken") else 0)
                local = Path(__file__).parents[2] / "game/Mattekar/Content/Mattekar/Rendition/Local"
                local.mkdir(parents=True, exist_ok=True)
                files = {path.name: {"bytes": path.stat().st_size, "mtime_ns": str(path.stat().st_mtime_ns)}
                         for path in dat.glob("*.dat")}
                (local / "sources.json").write_text(json.dumps({"slots": [
                    {"dat": str(dat), "overlay": None, "key": "{{baseKey}}", "dat_files": files, "overlay_files": {} }]}))
                print("[cookless] Local DAT source: {{baseKey}}", flush=True)
                """;
            SyntheticRelease release = new(new Dictionary<string, byte[]>
            {
                ["setup/Mattekar.exe"] = PatternBytes(256, 51),
                ["game/MattekarHost.exe"] = PatternBytes(256, 52),
                ["tools/rendition/cookless_content_pack_v1.py"] = Encoding.UTF8.GetBytes(processor),
                ["tools/rendition/dat_source_v1.py"] = Encoding.ASCII.GetBytes("# keyed\n"),
            }, NewVersion);
            string[] servers = ["broken.example_9000", "first.example_9000", "second.example_9000"];
            foreach (string server in servers)
            {
                string overlay = DatFolderSlots.ScopedOverlay(
                    Path.Combine(PlayerLayout.CacheDirectory(root), "dat-overlay", server), baseKey);
                Directory.CreateDirectory(overlay);
                File.WriteAllText(Path.Combine(overlay, "client_portal.ovl"), "patch of " + server);
            }
            File.WriteAllText(Path.Combine(root, PlayerLayout.LogFileName), "");   // an earlier Setup's: the folder is Mattekar's
            string keyPath = Path.Combine(scratch.Path, "key.b64");
            File.WriteAllText(keyPath, Convert.ToBase64String(release.PublicKey));
            await using HostedReleaseLoopbackServer host = new(release.Hosted);
            StartOptions options = new()
            {
                Root = root, DatDir = dat, Auto = true,
                ChannelUrl = host.BaseUrl + "channels/stable.json", TrustKeyPath = keyPath,
            };
            int code = await OnUiThreadAsync(() => new MainWindow(options).InstallAsync(CancellationToken.None));
            Equal(0, code, "a server that cannot be prepared does not fail Setup");

            double[][] times = servers.Select(server => JsonSerializer.Deserialize<double[]>(
                File.ReadAllText(Path.Combine(record, server)))!).ToArray();
            string log = File.ReadAllText(Path.Combine(root, PlayerLayout.LogFileName));
            Contains("could not refresh patched Local content in", log, "the log names the failed server");
            if (log.Contains("preparing 3 server overlays in parallel", StringComparison.Ordinal))
            {
                True(times.Any(one => times.Any(other => one != other && one[0] < other[1] && other[0] < one[1])),
                    "the passes overlap");
                foreach (int number in new[] { 1, 2, 3 })
                {
                    Contains($"[wizard] ---- begin server overlay {number} ----", log, "each server has its own log block");
                }
            }
        }
        finally
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, previousRegistry);
        }
    }
}
