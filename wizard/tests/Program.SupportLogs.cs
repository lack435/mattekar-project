using System.IO;
using System.IO.Compression;
using System.Security.AccessControl;
using System.Security.Principal;
using ACSetupWizard;

internal static partial class Program
{
    private static async Task ProcessorFailureEndsWithExportDetail()
    {
        using TestDirectory root = new();
        string tools = Path.Combine(root.Path, "tools");
        string script = PackRunner.ProcessorScript(tools);
        Directory.CreateDirectory(Path.GetDirectoryName(script)!);
        await File.WriteAllTextAsync(script,
            "print('[ACPACK] phase=3/4 step=export status=start elapsed=0')\n"
            + "print('[ACPACK] item_icons 0/1200')\n"
            + "print('[ACPACK] item_icons 1000/1200')\n"
            + "print('[ACPACK] phase=3/4 step=export status=fail elapsed=1')\n"
            + "print('[cookless] export step failed: landblocks: exit code 7')\n"
            + "raise SystemExit(1)\n");
        PackRunner runner = new();
        List<string> lines = [];
        List<(int, int)> iconProgress = [];
        runner.Line += lines.Add;
        runner.ItemIconProgress += (processed, total) => iconProgress.Add((processed, total));
        int exit = await runner.RunInPlaceAsync("py", tools, root.Path, root.Path, CancellationToken.None);
        Equal(1, exit, "processor exit");
        True(iconProgress.SequenceEqual(new[] { (0, 1200), (1000, 1200) }), "icon progress reaches Setup in order");
        Equal("[wizard] processor exit: 1", lines[^2], "overall processor status");
        Equal("[cookless] export step failed: landblocks: exit code 7", lines[^1], "actionable failure at the tail");
    }

    private static async Task ProcessorWaitsForIncompleteDatDecision()
    {
        using TestDirectory root = new();
        string tools = Path.Combine(root.Path, "tools");
        string script = PackRunner.ProcessorScript(tools);
        Directory.CreateDirectory(Path.GetDirectoryName(script)!);
        await File.WriteAllTextAsync(script,
            "import os, sys\n"
            + "print('[ACPACK] dat_warning 12', flush=True)\n"
            + "if os.environ.get('MATTEKAR_SETUP_DAT_PROMPT') == '1':\n"
            + "    raise SystemExit(0 if sys.stdin.readline().strip() == 'continue' else 2)\n");
        PackRunner runner = new();
        foreach (bool proceed in new[] { false, true })
        {
            int count = 0;
            using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(20));
            int exit = await runner.RunInPlaceAsync("py", tools, root.Path, root.Path, deadline.Token,
                missing => { count = missing; return proceed; });
            Equal(12, count, "the prompt receives the missing landblock count");
            Equal(12, runner.MissingLandblocks, "the map step receives the same count");
            Equal(proceed ? 0 : -1, exit, "the player's answer decides whether to continue");
        }
        using var headlessDeadline = new CancellationTokenSource(TimeSpan.FromSeconds(20));
        Equal(0, await runner.RunInPlaceAsync("py", tools, root.Path, root.Path, headlessDeadline.Token),
            "headless mode logs the warning without waiting for input");
        Equal(12, runner.MissingLandblocks, "headless mode still knows the DAT is incomplete");
    }

    private static Task SupportBundleUsesSelectedInstall()
    {
        using TestDirectory temp = new();
        string root = Path.Combine(temp.Path, "Mattekar-beta");
        Directory.CreateDirectory(root);
        PlayerLayout.WriteCurrent(root, "beta", NewVersion);
        void Fixture(string relativePath, string content)
        {
            string path = Path.Combine(root, relativePath);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            File.WriteAllText(path, content);
        }

        string hostLog = $"versions/{NewVersion}/game/MattekarHost.i1.log";
        const string crashFolder = "Saved/Crashes/UECC-Windows-test";
        Fixture(PlayerLayout.LogFileName,
                "export step failed: terrain: exit code 7\npassword=log-test-marker\n"
                + "fetching https://user:log-test-marker@example.test/release?sig=log-test-marker\n");
        Fixture(PlayerLayout.PreviousLogFileName,
                "previous run trace\npassword=log-test-marker\n");
        Fixture("update-check.log", "update trace");
        Fixture("frontdoor.log", "front door trace");
        Fixture(hostLog, "host trace");
        Fixture($"versions/{OldVersion}/game/MattekarHost.log", "other version");
        Fixture("Saved/Logs/Mattekar.log", "game trace\nCommand Line: -v log-test-marker\n");
        Fixture($"{crashFolder}/Mattekar.log", "crash log trace");
        Fixture($"{crashFolder}/CrashContext.runtime-xml",
                "<FGenericCrashContext><RuntimeProperties><CommandLine>-v log-test-marker</CommandLine>"
                + "<ErrorMessage>example crash</ErrorMessage></RuntimeProperties>"
                + "<GameData><Auth>log-test-marker</Auth></GameData></FGenericCrashContext>");
        Fixture($"{crashFolder}/UEMinidump.dmp", "log-test-marker");
        Fixture($"{crashFolder}/client_portal.dat", "log-test-marker");
        Fixture("Saved/Config/Game.ini", "log-test-marker");
        Fixture("../Mattekar-stable/Saved/Logs/Mattekar.log", "other channel");

        using FileStream runningLog = File.Open(Path.Combine(root, "frontdoor.log"),
                                                FileMode.Open, FileAccess.Write, FileShare.Read);
        DateTime savedAt = new(2026, 12, 9, 8, 59, 2);
        string zip = SupportLogs.Save(root, temp.Path, savedAt);
        Equal("Mattekar-support-2026-12-09-0859.zip", Path.GetFileName(zip), "short filename");
        string otherZip = SupportLogs.Save(root, temp.Path, savedAt.AddSeconds(15));
        Equal("Mattekar-support-2026-12-09-0859-2.zip", Path.GetFileName(otherZip), "same-minute collision");
        True(File.Exists(otherZip), "both saves are kept");
        using ZipArchive bundle = ZipFile.OpenRead(zip);
        string Read(string name)
        {
            using StreamReader reader = new(bundle.GetEntry(name)!.Open());
            return reader.ReadToEnd();
        }
        string[] expected = [PlayerLayout.LogFileName, PlayerLayout.PreviousLogFileName, "update-check.log",
                             "frontdoor.log", hostLog,
                             "Saved/Logs/Mattekar.log", $"{crashFolder}/Mattekar.log",
                             $"{crashFolder}/CrashContext.runtime-xml", "system-summary.txt"];
        Equal(expected.Length, bundle.Entries.Count, "only expected files are archived");
        foreach (string name in expected)
        {
            False(Read(name).Contains("log-test-marker"), $"{name} has no credential");
        }
        Contains("exit code 7", Read(PlayerLayout.LogFileName), "setup failure detail survives");
        Contains("previous run trace", Read(PlayerLayout.PreviousLogFileName), "previous setup log survives");
        Contains("https://example.test/release", Read(PlayerLayout.LogFileName), "safe URL remains");
        Contains("front door trace", Read("frontdoor.log"), "a running log is shareable");
        Contains("example crash", Read($"{crashFolder}/CrashContext.runtime-xml"), "crash diagnostic survives");
        string summary = Read("system-summary.txt");
        Contains($"Mattekar version: {NewVersion}", summary, "selected install version");
        Contains("Channel: beta", summary, "selected install channel");
        Contains("Windows:", summary, "Windows version");
        Contains("Installed RAM:", summary, "physical memory summary");
        Contains("GPU:", summary, "graphics summary");
        Contains("Free space on the install drive:", summary, "install drive space");
        return Task.CompletedTask;
    }

    private static async Task SetupRunLogTimestampsRotatesAndTimesStagesAsync()
    {
        using TestDirectory root = new();
        string currentPath = Path.Combine(root.Path, PlayerLayout.LogFileName);
        string previousPath = Path.Combine(root.Path, PlayerLayout.PreviousLogFileName);
        DateTime stamp = new(2026, 12, 27, 8, 15, 30, 425);

        using (SetupRunLog first = SetupRunLog.Open(root.Path, () => stamp))
        {
            first.WriteLine("[wizard] first run");
        }
        True(File.Exists(currentPath), "first run writes current log");
        False(File.Exists(previousPath), "first run leaves no previous log");
        Equal("2026-12-27 08:15:30.425 [wizard] first run", File.ReadAllLines(currentPath).Single(),
              "log lines carry timestamp prefix");

        DateTime secondStamp = stamp.AddMinutes(5);
        using (SetupRunLog second = SetupRunLog.Open(root.Path, () => secondStamp))
        {
            second.WriteLine("[wizard] second run");
        }
        Contains("[wizard] first run", File.ReadAllText(previousPath), "second run rotates first log to previous");
        Contains("[wizard] second run", File.ReadAllText(currentPath), "second run writes fresh current log");

        // An empty current log (e.g. interrupted before writing) does not wipe a non-empty previous log.
        File.WriteAllText(currentPath, "");
        using (SetupRunLog third = SetupRunLog.Open(root.Path, () => secondStamp.AddMinutes(1)))
        {
            third.WriteLine("[wizard] third run");
        }
        Contains("[wizard] first run", File.ReadAllText(previousPath), "empty current log does not clobber previous");
        Contains("[wizard] third run", File.ReadAllText(currentPath), "third run writes current log");

        // A non-empty current log replaces previous on the next run.
        using (SetupRunLog fourth = SetupRunLog.Open(root.Path, () => secondStamp.AddMinutes(2)))
        {
            fourth.WriteLine("[wizard] fourth run");
        }
        Contains("[wizard] third run", File.ReadAllText(previousPath), "previous log tracks the immediately prior run");
        Contains("[wizard] fourth run", File.ReadAllText(currentPath), "fourth run writes current log");

        // When rotation fails (current log locked by another handle while previous is sealed),
        // the previous log stays at its expected path instead of being deleted or displaced.
        using (TestDirectory lockedRoot = new())
        {
            string lockedCurrent = Path.Combine(lockedRoot.Path, PlayerLayout.LogFileName);
            string lockedPrevious = Path.Combine(lockedRoot.Path, PlayerLayout.PreviousLogFileName);
            File.WriteAllText(lockedCurrent, "current run\n");
            File.WriteAllText(lockedPrevious, "preserved previous\n");
            Seal(lockedPrevious);
            using (FileStream hold = new(lockedCurrent, FileMode.Open, FileAccess.ReadWrite, FileShare.Read))
            using (SetupRunLog log = SetupRunLog.Open(lockedRoot.Path, () => secondStamp))
            {
                log.WriteLine("[wizard] skipped while locked");
            }
            True(File.Exists(lockedPrevious), "previous log stays at its expected path on failed rotation");
            Equal("preserved previous\n", File.ReadAllText(lockedPrevious), "previous log contents preserved");
        }

        // A reparse point at MattekarSetup.log never truncates or writes through to its target.
        using (TestDirectory linkRoot = new())
        using (TestDirectory outside = new())
        {
            string linkLog = Path.Combine(linkRoot.Path, PlayerLayout.LogFileName);
            Junction(linkLog, outside.Path);
            using (SetupRunLog log = SetupRunLog.Open(linkRoot.Path, () => secondStamp))
            {
                log.WriteLine("[wizard] should not touch junction target");
            }
            False(Directory.EnumerateFileSystemEntries(outside.Path).Any(), "junction target stays empty");
            Directory.Delete(linkLog);

            string victim = Path.Combine(outside.Path, "victim.txt");
            File.WriteAllText(victim, "do not truncate");
            bool symlinkCreated = false;
            try
            {
                File.CreateSymbolicLink(linkLog, victim);
                symlinkCreated = true;
            }
            catch (Exception error) when (error is UnauthorizedAccessException or IOException)
            {
            }
            if (symlinkCreated)
            {
                using (SetupRunLog log = SetupRunLog.Open(linkRoot.Path, () => secondStamp))
                {
                    log.WriteLine("[wizard] replaced symlink safely");
                }
                Equal("do not truncate", File.ReadAllText(victim), "symlink target is never truncated");
                False(File.GetAttributes(linkLog).HasFlag(FileAttributes.ReparsePoint), "log path is now a regular file");
                Contains("[wizard] replaced symlink safely", File.ReadAllText(linkLog), "new log writes to regular file");
            }

            // If attribute inspection itself is denied (even when writes remain allowed), Setup
            // treats the path as unknown and refuses to open/truncate it.
            using TestDirectory opaqueRoot = new();
            string opaqueLog = Path.Combine(opaqueRoot.Path, PlayerLayout.LogFileName);
            File.WriteAllText(opaqueLog, "untouched opaque content");
            SecurityIdentifier everyone = new(WellKnownSidType.WorldSid, null);
            FileInfo opaqueInfo = new(opaqueLog);
            DirectoryInfo opaqueDir = new(opaqueRoot.Path);
            FileSystemAccessRule denyReadAttributes = new(
                everyone, FileSystemRights.ReadAttributes, AccessControlType.Deny);
            FileSystemAccessRule denyList = new(
                everyone, FileSystemRights.ListDirectory, AccessControlType.Deny);
            FileSecurity opaqueSecurity = opaqueInfo.GetAccessControl();
            opaqueSecurity.AddAccessRule(denyReadAttributes);
            opaqueInfo.SetAccessControl(opaqueSecurity);
            DirectorySecurity dirSecurity = opaqueDir.GetAccessControl();
            dirSecurity.AddAccessRule(denyList);
            opaqueDir.SetAccessControl(dirSecurity);
            try
            {
                Throws<UnauthorizedAccessException>(() => File.GetAttributes(opaqueLog));
                using (SetupRunLog log = SetupRunLog.Open(opaqueRoot.Path, () => secondStamp))
                {
                    log.WriteLine("[wizard] must not truncate opaque log");
                }
            }
            finally
            {
                dirSecurity.RemoveAccessRule(denyList);
                opaqueDir.SetAccessControl(dirSecurity);
                opaqueSecurity.RemoveAccessRule(denyReadAttributes);
                opaqueInfo.SetAccessControl(opaqueSecurity);
            }
            Equal("untouched opaque content", File.ReadAllText(opaqueLog),
                  "uninspectable log path is not opened or truncated");
        }

        // Stage timer records completed and failed stages and writes the summary table.
        List<string> lines = [];
        SetupStageTimer timer = new();
        int value = timer.Time("check plan", () => 42, lines.Add);
        Equal(42, value, "Time returns action result");
        await timer.TimeAsync("download release", () => Task.Delay(20), lines.Add);
        await ThrowsAsync<InvalidOperationException>(() =>
            timer.TimeAsync("default DAT folder", () => Task.FromException(new InvalidOperationException("boom")), lines.Add));
        timer.WriteSummary(lines.Add);

        True(lines.Any(line => line.StartsWith("[wizard] stage check plan: ", StringComparison.Ordinal)
                               && line.EndsWith("s", StringComparison.Ordinal)), "completed sync stage logged");
        True(lines.Any(line => line.StartsWith("[wizard] stage download release: ", StringComparison.Ordinal)
                               && line.EndsWith("s", StringComparison.Ordinal)), "completed async stage logged");
        True(lines.Any(line => line.StartsWith("[wizard] stage default DAT folder: ", StringComparison.Ordinal)
                               && line.EndsWith("s (stopped)", StringComparison.Ordinal)), "failed stage logged as stopped");
        int header = lines.IndexOf("[wizard] ---- setup stages ----");
        True(header >= 0, "summary header present");
        Contains("check plan", lines[header + 1], "first stage in summary");
        Contains("download release", lines[header + 2], "second stage in summary");
        Contains("default DAT folder (stopped)", lines[header + 3], "stopped stage in summary");
        Contains("TOTAL", lines[header + 4], "total line closes summary");
    }
}
