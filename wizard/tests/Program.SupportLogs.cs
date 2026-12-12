using System.IO;
using System.IO.Compression;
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
        string[] expected = [PlayerLayout.LogFileName, "update-check.log", "frontdoor.log", hostLog,
                             "Saved/Logs/Mattekar.log", $"{crashFolder}/Mattekar.log",
                             $"{crashFolder}/CrashContext.runtime-xml", "system-summary.txt"];
        Equal(expected.Length, bundle.Entries.Count, "only expected files are archived");
        foreach (string name in expected)
        {
            False(Read(name).Contains("log-test-marker"), $"{name} has no credential");
        }
        Contains("exit code 7", Read(PlayerLayout.LogFileName), "setup failure detail survives");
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
}
