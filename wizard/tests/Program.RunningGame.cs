using System.Diagnostics;
using System.Text;
using System.Windows;
using ACSetupWizard;

// #9473: Setup on the installed version while a game still holds its content's install.lock.
internal static partial class Program
{
    private const string HoldInstallLock = "hold-install-lock";

    /// <summary>Stands in for a game: holds the lock with the sharing a game uses until its input closes,
    /// with or without a window on the desktop.</summary>
    private static int HoldLockLikeAGame(string path, bool withWindow)
    {
        using FileStream held = new(path, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite);
        Thread ui = new(() =>
        {
            if (withWindow)
            {
                // Off the desktop and never activated: visible to Windows, not to whoever is working here.
                new Window
                {
                    Left = -20000, Top = -20000, Width = 60, Height = 60, ShowActivated = false,
                    ShowInTaskbar = false, WindowStartupLocation = WindowStartupLocation.Manual,
                }.Show();
            }
            Console.WriteLine("held");
            System.Windows.Threading.Dispatcher.Run();
        })
        { IsBackground = true };
        ui.SetApartmentState(ApartmentState.STA);
        ui.Start();
        Console.In.ReadToEnd();
        return 0;
    }

    private sealed class LockHolder : IDisposable
    {
        private readonly Process _process;

        /// <summary>program: where the stand-in runs from (a copy of this test program), or null for this one.</summary>
        public LockHolder(string path, bool withWindow, string? program = null)
        {
            if (program is not null)
            {
                string directory = Path.GetDirectoryName(program)!;
                Directory.CreateDirectory(directory);
                foreach (string file in Directory.GetFiles(AppContext.BaseDirectory))
                {
                    File.Copy(file, Path.Combine(directory, Path.GetFileName(file)));
                }
                File.Copy(Environment.ProcessPath!, program);
            }
            ProcessStartInfo start = new(program ?? Environment.ProcessPath!)
            {
                UseShellExecute = false, CreateNoWindow = true, RedirectStandardInput = true, RedirectStandardOutput = true,
            };
            foreach (string argument in new[] { HoldInstallLock, path, withWindow ? "window" : "none" })
            {
                start.ArgumentList.Add(argument);
            }
            _process = Process.Start(start)!;
            Equal("held", _process.StandardOutput.ReadLine(), "the stand-in game holds the lock");
        }

        /// <summary>The game's process ends.</summary>
        public void Exit()
        {
            _process.StandardInput.Close();
            True(_process.WaitForExit(20_000), "the stand-in game exits");
        }

        public bool HasExited => _process.HasExited;

        public void Dispose()
        {
            if (!_process.HasExited)
            {
                Exit();
            }
            _process.Dispose();
        }
    }

    /// <summary>Install a small release twice into a scratch root, the second time (the same version) with a
    /// stand-in game holding the content's lock. The processor stub takes the real activation's lock check.
    /// whileWaiting runs once the window says it waits. atGamePath: the stand-in runs from the version's own
    /// game program path.</summary>
    private static async Task<(int Code, string Title, string Text, TimeSpan Elapsed)> RepairWithAGameAsync(
        TestDirectory scratch, bool gameWindow, TimeSpan limit,
        Func<MainWindow, LockHolder, CancellationTokenSource, Task>? whileWaiting = null, bool atGamePath = false)
    {
        using TestRegistry registry = new();
        string? previousRegistry = Environment.GetEnvironmentVariable(UninstallEntry.ParentVariable);
        try
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, registry.Parent);
            string root = Path.Combine(scratch.Path, "install");
            string processor = $"""
                import sys
                from pathlib import Path
                sys.path.insert(0, {System.Text.Json.JsonSerializer.Serialize(FindRepoRoot())})
                from tools.rendition import activation_v1 as activation
                local = Path(__file__).resolve().parents[2] / "game" / "Local"
                try:
                    activation.require_unheld(local)
                except activation.InstallLockHeld as held:
                    print(f"[ACPACK] install_in_use {"{held.path}"}", flush=True)
                    sys.exit(2)
                local.mkdir(exist_ok=True)
                (local / activation.LOCK_NAME).write_bytes(b"\0")
                print("[cookless] Local DAT source: 2072-982-994-" + "a" * 64, flush=True)
                """;
            SyntheticRelease release = new(new Dictionary<string, byte[]>
            {
                ["setup/Mattekar.exe"] = PatternBytes(256, 81),
                ["game/MattekarHost.exe"] = PatternBytes(256, 82),
                ["tools/rendition/cookless_content_pack_v1.py"] = Encoding.UTF8.GetBytes(processor),
                ["tools/rendition/dat_source_v1.py"] = Encoding.ASCII.GetBytes("# keyed\n"),
            }, "2026.12.24.1");
            string keyPath = Path.Combine(scratch.Path, "key.b64");
            File.WriteAllText(keyPath, Convert.ToBase64String(release.PublicKey));
            string dat = GameFolder(scratch.Path, "dats");
            await using HostedReleaseLoopbackServer server = new(release.Hosted);
            StartOptions Options() => new()
            {
                Root = root, DatDir = dat, ChannelUrl = server.BaseUrl + "channels/stable.json", TrustKeyPath = keyPath,
            };

            return await OnUiThreadAsync(async () =>
            {
                Equal(0, await new MainWindow(Options()).InstallAsync(CancellationToken.None), "the first install");
                string version = PlayerLayout.VersionDirectory(root, release.Version);
                using LockHolder game = new(Path.Combine(version, "game", "Local", "install.lock"), gameWindow,
                    atGamePath ? RunningGame.ProgramFor(Path.Combine(version, "tools")) : null);
                using CancellationTokenSource cancel = new();
                MainWindow window = new(Options()) { ClosingGameLimit = limit };
                window.Show(2);
                Stopwatch elapsed = Stopwatch.StartNew();
                Task<int> repair = window.InstallAsync(cancel.Token);
                if (whileWaiting is not null)
                {
                    await UntilAsync(() => Waits(window) || repair.IsCompleted, "Setup waits for the game");
                    await whileWaiting(window, game, cancel);
                }
                int code = await repair;
                elapsed.Stop();
                window.FinishRun(code, window.Refusal);
                return (code, window.DoneTitle.Text, window.DoneText.Text, elapsed.Elapsed);
            });
        }
        finally
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, previousRegistry);
        }
    }

    private static bool Waits(MainWindow window) => window.StepRun.Visibility == Visibility.Visible
        && window.PhaseText.Text.StartsWith("Waiting for Mattekar", StringComparison.Ordinal);

    private static bool Asks(MainWindow window) => window.StepClosingGame.Visibility == Visibility.Visible;

    private static async Task UntilAsync(Func<bool> reached, string what)
    {
        for (Stopwatch waited = Stopwatch.StartNew(); !reached(); await Task.Delay(20))
        {
            True(waited.Elapsed < TimeSpan.FromSeconds(30), what);
        }
    }

    private static void Press(System.Windows.Controls.Button button) =>
        button.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));

    private static async Task SetupWaitsForAClosingGameAsync()
    {
        using TestDirectory scratch = new();
        bool waited = false;
        string? hint = null;
        (int code, string title, _, _) = await RepairWithAGameAsync(scratch, gameWindow: false,
            TimeSpan.FromSeconds(60), (page, game, _) =>
            {
                waited = true;
                hint = page.EtaText.Text;
                game.Exit();
                return Task.CompletedTask;
            });
        True(waited, "the run page says it waits");
        Equal("Setup goes on by itself once it has closed.", hint, "and that nothing is asked of the player");
        Equal(0, code, "Setup finishes once the game has gone");
        Equal("Ready to play", title, "the done page");
    }

    private static async Task SetupSaysWhenAGameIsOpenAsync()
    {
        using TestDirectory scratch = new();
        (int code, string title, string text, TimeSpan elapsed) = await RepairWithAGameAsync(scratch, gameWindow: true,
            TimeSpan.FromMinutes(5));
        Equal(2, code, "a refusal");
        True(elapsed < TimeSpan.FromMinutes(1), "it does not wait for a game the player has open");
        Equal("Mattekar is still running", title, "not \"something went wrong\"");
        Equal(RunningGame.StillOpen, text, "it says to close the game");
    }

    /// <summary>The stand-in holds the lock but is not the game's program, so nothing may end it.</summary>
    private static async Task SetupGivesUpOnAGameThatStaysAsync()
    {
        using TestDirectory scratch = new();
        bool alive = false;
        (int code, string title, string text, _) = await RepairWithAGameAsync(scratch, gameWindow: false,
            TimeSpan.FromSeconds(1), async (page, game, _) =>
            {
                await UntilAsync(() => Asks(page), "Setup asks what to do");
                Equal("Cancel", page.NextBtn.Content, "the page can be left");
                Press(page.KeepWaitingBtn);
                await UntilAsync(() => Waits(page), "it waits again");
                await UntilAsync(() => Asks(page), "and asks again");
                Press(page.ForceCloseBtn);
                await UntilAsync(() => page.Refusal is not null, "the forced close ends the run");
                alive = !game.HasExited;
            });
        True(alive, "a program that is not this install's game is left alone");
        Equal(2, code, "a refusal");
        Equal("Mattekar is still running", title, "not \"something went wrong\"");
        Equal(RunningGame.CouldNotClose, text, "it says to restart");
    }

    private static async Task SetupGoesOnAfterAForcedCloseAsync()
    {
        using TestDirectory scratch = new();
        bool ended = false;
        (int code, string title, _, _) = await RepairWithAGameAsync(scratch, gameWindow: false,
            TimeSpan.FromSeconds(1), async (page, game, _) =>
            {
                await UntilAsync(() => Asks(page), "Setup asks what to do");
                Press(page.ForceCloseBtn);
                await UntilAsync(() => game.HasExited, "the leftover game is ended");
                ended = true;
            }, atGamePath: true);
        True(ended, "the leftover game is ended");
        Equal(0, code, "Setup finishes by itself");
        Equal("Ready to play", title, "the done page");
    }

    /// <summary>A window that appears between the question and the answer keeps the game alive.</summary>
    private static async Task ForcedCloseEndsOnlyTheLeftoverGameAsync()
    {
        using TestDirectory scratch = new();
        string heldLock = Path.Combine(scratch.Path, "install.lock");
        File.WriteAllBytes(heldLock, [0]);
        string program = RunningGame.ProgramFor(Path.Combine(scratch.Path, "version", "tools"));
        using LockHolder open = new(heldLock, withWindow: true, program);
        Equal(InstallLockState.Open,
            await RunningGame.ForceCloseAsync(heldLock, program, _ => { }, CancellationToken.None), "it is open");
        True(!open.HasExited, "and is not ended");
    }

    private static async Task CancelWorksWhileWaitingForAGameAsync()
    {
        using TestDirectory scratch = new();
        (int code, string title, _, _) = await RepairWithAGameAsync(scratch, gameWindow: false,
            TimeSpan.FromMinutes(5), (_, _, cancel) => cancel.CancelAsync());
        Equal(-1, code, "cancelled, not failed");
        Equal("Setup stopped", title, "the done page");
    }
}
