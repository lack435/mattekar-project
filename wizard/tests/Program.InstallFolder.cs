using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using ACSetupWizard;

internal static partial class Program
{
    // #10392: the folder the player chooses, and moving an install.

    private static InstallDrive HardDrive(long freeGigabytes = 500) =>
        new("drive D", DriveType.Fixed, "NTFS", true, freeGigabytes << 30);

    // Every folder Setup refuses says why in plain words; an empty, new or interrupted one is fine.
    private static Task InstallFolderRefusals()
    {
        using TestDirectory scratch = new();
        string? Problem(string folder, InstallDrive? drive = null) => InstallFolder.Problem(folder, "beta", _ => drive ?? HardDrive(), longPathsEnabled: false);
        string New(string name) => Path.Combine(scratch.Path, name);

        Equal(null, Problem(New("Mattekar")), "a folder that is not there yet");
        Equal(null, Problem(Directory.CreateDirectory(New("empty")).FullName), "an empty folder");
        Contains("Choose a folder", Problem(" ")!, "nothing typed");
        Contains("not a full folder path", Problem(@"Games\Mattekar")!, "a relative path");
        Contains("not a full folder path", Problem(@"D:\what?")!, "a character no folder can have");
        Contains("on a network", Problem(@"\\server\share\Mattekar")!, "a share");
        Contains("network drive", Problem(@"N:\Mattekar", new("drive N", DriveType.Network, "", false, 0))!, "a mapped drive");
        Contains("Choose a hard drive", Problem(@"E:\Mattekar", new("drive E", DriveType.CDRom, "", false, 0))!, "a disc drive");
        Contains("formatted as exFAT", Problem(@"F:\Mattekar", new("drive F", DriveType.Removable, "exFAT", false, 1L << 40))!,
                 "a USB stick without hard links");
        Equal(null, InstallFolder.Problem(@"F:\Mattekar", "beta", _ => new("drive F", DriveType.Removable, "NTFS", true, 1L << 40)),
              "an NTFS USB drive");
        Contains("cannot read", InstallFolder.Problem(@"Q:\Mattekar", "beta", _ => null)!, "a drive that is not there");
        Contains(@"for example D:\Mattekar-beta", Problem(@"D:\")!, "a whole drive");
        Contains("too long", Problem(New(new string('m', 200)))?.ToLowerInvariant() ?? "", "a path too long for a release");

        Directory.CreateDirectory(New("target"));
        Junction(New("link"), New("target"));
        Contains("is a link", Problem(Path.Combine(New("link"), "Mattekar"))!, "a link on the way");
        Directory.Delete(New("link"));
        File.WriteAllText(New("file"), "");
        Contains("is a file", Problem(Path.Combine(New("file"), "Mattekar"))!, "a file on the way");

        string games = Directory.CreateDirectory(New("games")).FullName;
        File.WriteAllText(Path.Combine(games, "mine.txt"), "");
        Contains("other files", Problem(games)!, "somebody's files");
        Equal(Path.Combine(games, "Mattekar-beta"), InstallFolder.Suggest(games, "beta"), "picking it proposes a folder inside");
        Equal(@"D:\Mattekar-beta", InstallFolder.Suggest(@"D:\", "beta"), "and so does picking a drive");
        string saves = Directory.CreateDirectory(New("saves")).FullName;
        Directory.CreateDirectory(Path.Combine(saves, "Saved"));
        Contains("other files", Problem(saves)!, "a Saved folder alone is not Mattekar's");

        Directory.CreateDirectory(Path.Combine(saves, "Saved", "Logs"));
        File.WriteAllText(Path.Combine(saves, "Saved", "Logs", "Mattekar.log"), "");
        Equal(null, Problem(saves), "but one the game wrote is, after an uninstall that kept the settings");
        Directory.CreateDirectory(Path.Combine(saves, "cache"));
        Contains("other files", Problem(saves)!, "a cache made beside those settings since is somebody's");
        string locked = Directory.CreateDirectory(New("locked")).FullName;
        File.WriteAllText(Path.Combine(locked, PlayerLayout.LockFileName), "");
        Contains("other files", Problem(locked)!, "another program's lock is not Setup's to remove");

        string held = TinyInstall(Directory.CreateDirectory(New("held")).FullName, "beta");
        File.WriteAllText(Path.Combine(held, PlayerLayout.LockFileName), "");
        Equal(null, Problem(held), "a lock a crash left in an install stops nothing");
        File.WriteAllText(Path.Combine(held, PlayerLayout.LockFileName), "mine");
        Contains("is not Setup's file", Problem(held)!, "a file of that name with something in it is not Setup's to remove");

        // What a command line names is checked as the page checks it; an install stays usable where it is.
        InstallDrive mapped = new("drive N", DriveType.Network, "", false, 0);
        Contains("network drive", InstallFolder.InstallProblem(New("Mattekar"), "beta", _ => mapped)!, "a new folder named with --root");
        Equal(null, InstallFolder.InstallProblem(TinyInstall(Directory.CreateDirectory(New("there")).FullName, "beta"), "beta", _ => mapped),
              "an install that is already there");
        Equal(null, InstallFolder.InstallProblem(PlayerLayout.DefaultRoot + "-stable", "stable", _ => mapped), "the default folder");

        string interrupted = Directory.CreateDirectory(New("interrupted")).FullName;
        Directory.CreateDirectory(Path.Combine(interrupted, "versions"));
        File.WriteAllText(Path.Combine(interrupted, PlayerLayout.LogFileName), "log");
        Equal(null, Problem(interrupted), "what an interrupted Setup left is taken up again");
        File.WriteAllText(Path.Combine(interrupted, PlayerLayout.FrontDoorName + ".new-1"), "");
        Equal(null, Problem(interrupted), "with an unfinished copy of the launcher");
        PlayerLayout.WriteCurrent(interrupted, "test", OldVersion);
        Contains("holds Mattekar (Test)", Problem(interrupted)!, "another channel's install");

        string junk = Directory.CreateDirectory(New("junk")).FullName;
        Directory.CreateDirectory(Path.Combine(junk, "versions"));
        foreach (string record in new[] { PlayerLayout.CurrentFileName, PlayerLayout.UpdateFileName, InstallMove.FileName })
        {
            File.WriteAllText(Path.Combine(junk, record), "{\"version\":\"1.0\",\"channel\":\"main\"}");
            Contains("other files", Problem(junk)!, $"another program's {record}");
        }
        PlayerLayout.WriteCurrent(junk, "beta", OldVersion);
        File.WriteAllText(Path.Combine(junk, "notes.txt"), "");
        Equal(null, Problem(junk), "an install may have the player's files beside it");

        // A drive is offered by its room, and a removable one only when it is the only one.
        string? Elsewhere(params (string Root, InstallDrive Drive)[] drives) => InstallFolder.SuggestElsewhere(
            @"C:\Mattekar", "beta", 21L << 30, drives.Select(drive => drive.Root), root => drives.First(drive => drive.Root == root).Drive);
        InstallDrive stick = new("drive Y", DriveType.Removable, "NTFS", true, 900L << 30);
        Equal(@"Y:\Mattekar-beta", Elsewhere((@"C:\", HardDrive()), (@"X:\", HardDrive(20)), (@"Y:\", stick)), "the only drive with room");
        Equal(@"X:\Mattekar-beta", Elsewhere((@"X:\", HardDrive()), (@"Y:\", stick)), "a fixed drive comes first");
        Equal(null, Elsewhere((@"Y:\", stick with { Format = "exFAT", HardLinks = false })), "one Setup would refuse is not offered");

        Equal(null, InstallFolder.WriteProblem(Path.Combine(New("deep"), "er", "Mattekar")), "a new folder can be written");
        False(Directory.Exists(New("deep")), "and the check leaves nothing behind");
        return Task.CompletedTask;
    }

    /// <summary>The least a folder needs to be a channel's playable install.</summary>
    private static string TinyInstall(string root, string channel, string version = OldVersion)
    {
        string setup = Path.Combine(PlayerLayout.VersionDirectory(root, version), "setup");
        Directory.CreateDirectory(setup);
        File.WriteAllBytes(Path.Combine(setup, "MattekarSetup.exe"), [1]);
        File.WriteAllBytes(Path.Combine(root, PlayerLayout.FrontDoorName), [1]);
        PlayerLayout.WriteCurrent(root, channel, version);
        PlayerLayout.RecordChannel(root, new Uri("https://cdn.example.test/player/"), channel, null, root);
        return root;
    }

    // A freshly downloaded Setup works on the install there is, wherever it is.
    private static Task SetupFindsAnInstallElsewhere() => OnUiThread(() =>
    {
        using TestDirectory scratch = new();
        using TestRegistry registry = new();
        string New(string name) => Directory.CreateDirectory(Path.Combine(scratch.Path, name)).FullName;
        string standard = Path.Combine(scratch.Path, "standard");
        StartMenuShortcut beta = registry.Shortcut.ForChannel("beta");
        string Door(string root) => Path.Combine(root, PlayerLayout.FrontDoorName);
        string Found(string channel) =>
            InstallFolder.RootFor(channel, standard, registry.Shortcut.ForChannel(channel), registry.Entry);

        Equal(standard, Found("beta"), "nothing installed: the standard folder");
        string listed = TinyInstall(New("listed"), "beta");
        registry.Entry.Write(listed, OldVersion, "setup.exe", 1);
        Equal(listed, Found("beta"), "the one Apps & Features lists");
        Equal(standard, Found("test"), "but not for another channel");
        TinyInstall(standard, "beta");
        Equal(standard, Found("beta"), "the standard folder's install comes before a listed one");
        string started = TinyInstall(New("started"), "beta");
        beta.Write(started);
        Equal(started, Found("beta"), "the one the Start menu starts comes first");

        True(beta.StartsAnotherInstall(standard, "beta"), "a second install leaves the Start menu to the first");
        False(beta.StartsAnotherInstall(started, "beta"), "the first keeps refreshing it");
        string moved = TinyInstall(New("moved"), "beta");
        True(!registry.Shortcut.Refresh(moved, "beta", OldVersion, movedFrom: listed, _ => { }) && beta.Target() == Door(started),
             "moving a second install leaves the Start menu to the first");
        True(registry.Shortcut.Refresh(moved, "beta", OldVersion, movedFrom: started, _ => { }) && beta.Target() == Door(moved),
             "moving the one it starts takes it along");
        beta.Write(started);
        using (File.Open(beta.LinkPath, FileMode.Open, FileAccess.Read, FileShare.Read))
        {
            False(registry.Shortcut.Refresh(moved, "beta", OldVersion, movedFrom: started, _ => { }), "a shortcut that is held is not taken");
            new InstallMove(started, DateTime.UtcNow).Write(moved);
            False(InstallMove.Finish(moved, registry.Entry, registry.Shortcut, _ => { }), "so the old copy it starts stays");
        }
        True(beta.Target() == Door(started) && PlayerLayout.CurrentVersion(started) == OldVersion, "and still plays");
        File.Delete(Path.Combine(moved, InstallMove.FileName));
        False(StartMenuShortcut.WriteFor(PlayerLayout.DefaultRootFor("beta"), "beta", OldVersion, null, _ => { }),
              "a scratch run writes no shortcut, not even for a default folder");
        PlayerLayout.WriteUpdateSettings(started, PlayerLayout.ReadUpdateSettings(started)! with { BaseUrl = "http://127.0.0.1:1/player/" });
        Equal(standard, Found("beta"), "a local rehearsal's install is nobody's");
        False(registry.Shortcut.Refresh(started, "beta", OldVersion, null, _ => { }), "and never gets the Start menu");
        File.Delete(Path.Combine(started, PlayerLayout.CurrentFileName));
        False(beta.StartsAnotherInstall(standard, "beta"), "one that is gone gives the Start menu up");
    });

    // The game (AcLobbyCredentials::TargetName, whose test pins the same value) and Setup must agree on this name,
    // or a moved install forgets every password.
    private static Task CredentialNamesMatchTheGames()
    {
        Equal("Mattekar/Login/16ABA7C7F0B07176DBA35CB16C7B4F404F381B11/", LoginCredentials.PrefixFor(@"D:\Games\Mattekar-Beta"),
              "a chosen folder's");
        Equal(LoginCredentials.PrefixFor(@"D:\Games\Mattekar-Beta"), LoginCredentials.PrefixFor(@"d:\games\mattekar-beta\"),
              "however it is spelled");
        Equal("Mattekar/Login/", LoginCredentials.PrefixFor(Path.Combine(
              Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Mattekar")), "the first default folder's");
        return Task.CompletedTask;
    }

    /// <summary>A throwaway credential for a scratch folder; its secret is random bytes that open nothing.</summary>
    private static byte[] SaveTestCredential(string root, string account)
    {
        byte[] secret = Guid.NewGuid().ToByteArray();
        IntPtr blob = Marshal.AllocCoTaskMem(secret.Length);
        try
        {
            Marshal.Copy(secret, 0, blob, secret.Length);
            TestCredential credential = new()
            {
                Type = 1, TargetName = LoginCredentials.PrefixFor(root) + account, BlobSize = (uint)secret.Length, Blob = blob,
                Persist = 2, UserName = "wizard-test",
            };
            True(CredWriteW(ref credential, 0), "saved a throwaway credential");
        }
        finally
        {
            Marshal.FreeCoTaskMem(blob);
        }
        return secret;
    }

    private static byte[]? ReadTestCredential(string root, string account)
    {
        if (!CredReadW(LoginCredentials.PrefixFor(root) + account, 1, 0, out IntPtr pointer))
        {
            return null;
        }
        try
        {
            TestCredential credential = Marshal.PtrToStructure<TestCredential>(pointer);
            byte[] secret = new byte[credential.BlobSize];
            Marshal.Copy(credential.Blob, secret, 0, secret.Length);
            Equal("wizard-test", credential.UserName, "with its user name");
            return secret;
        }
        finally
        {
            CredFree(pointer);
        }
    }

    /// <summary>An install with everything of the player's, as a move finds it.</summary>
    private static void PlayedInstall(string root, string outside)
    {
        FakeInstall(root, outside);
        Directory.CreateDirectory(Path.Combine(root, "Login"));
        File.WriteAllText(Path.Combine(root, "Login", "lobby.json"), "{}");
        Directory.CreateDirectory(Path.Combine(root, "Mods", "Compass"));
        File.WriteAllText(Path.Combine(root, "Mods", "Compass", "mod.json"), "{}");
        string patches = Path.Combine(PlayerLayout.CacheDirectory(root), "dat-overlay", "play.example.test_9000");
        Directory.CreateDirectory(patches);
        File.WriteAllText(Path.Combine(patches, "client_portal.ovl"), "patch");
        File.WriteAllText(Path.Combine(root, "notes.txt"), "the player's own file");
    }

    // The old copy stays whole until the move is finished, then goes, but for what is not Mattekar's and what the
    // player changed there since.
    private static Task FinishedMoveRemovesTheEarlierCopy()
    {
        using TestDirectory outside = new();
        using TestDirectory from = new();
        using TestDirectory to = new();
        using TestRegistry registry = new();
        PlayedInstall(from.Path, outside.Path);
        registry.Entry.Write(from.Path, NewVersion, "setup.exe", 1);
        string[] before = Everything(from.Path);
        byte[] secret = SaveTestCredential(from.Path, "account-1");
        try
        {
            string played = Path.Combine(to.Path, InstallMove.PlayedFileName);
            File.WriteAllText(played, "");
            InstallMove.Begin(from.Path, to.Path);
            False(File.Exists(played), "an earlier move's note of a played game goes");
            Equal(null, InstallMove.Problem(from.Path, to.Path), "a stopped move is taken up again");
            Equal(false, InstallMove.Finish(to.Path, registry.Entry, registry.Shortcut, _ => { }), "nothing goes before the move is complete");
            InstallMove.CopyPlayerState(from.Path, to.Path, _ => { });
            foreach (string file in new[] { @"Saved\Config\Game.ini", @"Login\lobby.json", @"Mods\Compass\mod.json", "MattekarHost.cfg",
                                            @"cache\dat-overlay\play.example.test_9000\client_portal.ovl" })
            {
                SequenceEqual(File.ReadAllBytes(Path.Combine(from.Path, file)), File.ReadAllBytes(Path.Combine(to.Path, file)), file);
            }
            SequenceEqual(secret, ReadTestCredential(to.Path, "account-1") ?? [], "the saved password is under the new folder's name");
            SequenceEqual(secret, ReadTestCredential(from.Path, "account-1") ?? [], "and still under the old one's");
            Equal(false, InstallMove.Finish(to.Path, registry.Entry, registry.Shortcut, _ => { }), "nor before the new folder is an install");
            Equal(string.Join("|", before), string.Join("|", Everything(from.Path)), "the old copy is untouched so far");

            TinyInstall(to.Path, "beta", NewVersion);
            File.WriteAllText(Path.Combine(from.Path, "Saved", "Config", "Late.ini"), "played from the old copy since");
            File.SetCreationTimeUtc(Path.Combine(from.Path, "Saved", "Config", "Late.ini"), DateTime.UtcNow.AddMinutes(1));
            List<string> log = [];
            File.WriteAllText(played, "");
            using (File.Open(Path.Combine(PlayerLayout.VersionDirectory(from.Path, NewVersion), "game", "install.lock"),
                             FileMode.Open, FileAccess.Read, FileShare.Read))
            {
                Equal(false, InstallMove.Finish(to.Path, registry.Entry, registry.Shortcut, log.Add), "nor while the old copy is in use");
                Equal(NewVersion, PlayerLayout.CurrentVersion(from.Path), "which still starts");
                True(File.Exists(played), "and the next close tries again");
            }
            Equal(true, InstallMove.Finish(to.Path, registry.Entry, registry.Shortcut, log.Add),
                  $"finished: {string.Join(" / ", log)}");
            Equal(string.Join("|", ["notes.txt", "Saved", @"Saved\Config", @"Saved\Config\Late.ini"]), string.Join("|", Everything(from.Path)),
                  "only the player's own file and the changed setting stay");
            False(File.Exists(played), "the note goes with the move's record");
            Equal(null, registry.Entry.Read(from.Path, "DisplayVersion"), "the old entry is gone");
            Equal(null, ReadTestCredential(from.Path, "account-1"), "and so is the old name's password");
            SequenceEqual(secret, ReadTestCredential(to.Path, "account-1") ?? [], "the new one's stays");
            True(File.Exists(Path.Combine(to.Path, "Saved", "Config", "Game.ini")), "with the settings");
            Equal(true, InstallMove.Finish(to.Path, registry.Entry, registry.Shortcut, _ => { }), "nothing is left to finish");
        }
        finally
        {
            CredDeleteW(LoginCredentials.PrefixFor(from.Path) + "account-1", 1, 0);
            CredDeleteW(LoginCredentials.PrefixFor(to.Path) + "account-1", 1, 0);
        }
        return Task.CompletedTask;
    }

    private static Task MoveRefusals()
    {
        using TestDirectory scratch = new();
        string from = TinyInstall(Directory.CreateDirectory(Path.Combine(scratch.Path, "from")).FullName, "beta");
        string to = Directory.CreateDirectory(Path.Combine(scratch.Path, "to")).FullName;
        Contains("already in", InstallMove.Problem(from, from + "\\") ?? "", "the same folder");
        Contains("outside", InstallMove.Problem(from, Path.Combine(from, "inner")) ?? "", "a folder inside the install");
        Contains("outside", InstallMove.Problem(from, scratch.Path) ?? "", "a folder around it");
        Equal(null, InstallMove.Problem(from, to), "an empty folder");
        Directory.CreateDirectory(Path.Combine(to, "Saved"));
        Contains("already has", InstallMove.Problem(from, to) ?? "", "somebody's settings are not overwritten");
        TinyInstall(to, "beta");
        Contains("already has", InstallMove.Problem(from, to) ?? "", "nor is an install");
        return Task.CompletedTask;
    }

    // A whole move through Setup: one that fails leaves the old install as it was, and trying again finishes it.
    private static async Task SetupMovesAnInstallAsync()
    {
        using TestDirectory scratch = new();
        using TestRegistry registry = new();
        string? previousRegistry = Environment.GetEnvironmentVariable(UninstallEntry.ParentVariable);
        try
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, registry.Parent);
            string from = Path.Combine(scratch.Path, "from");
            string to = Path.Combine(scratch.Path, "to");
            string dat = GameFolder(scratch.Path, "dats");
            string failMarker = Path.Combine(scratch.Path, "fail");
            string processor = $$"""
                import sys
                from pathlib import Path
                if Path({{JsonSerializer.Serialize(failMarker)}}).exists():
                    sys.exit(1)
                print("[cookless] Local DAT source: 2072-982-994-" + "a" * 64, flush=True)
                """;
            SyntheticRelease release = new(new Dictionary<string, byte[]>
            {
                ["setup/Mattekar.exe"] = PatternBytes(256, 81),
                ["game/MattekarHost.exe"] = PatternBytes(256, 82),
                ["tools/rendition/cookless_content_pack_v1.py"] = Encoding.UTF8.GetBytes(processor),
                ["tools/rendition/dat_source_v1.py"] = Encoding.ASCII.GetBytes("# keyed\n"),
            }, NewVersion);
            string keyPath = Path.Combine(scratch.Path, "key.b64");
            File.WriteAllText(keyPath, Convert.ToBase64String(release.PublicKey));
            await using HostedReleaseLoopbackServer server = new(release.Hosted);
            StartOptions options = new()
            {
                Root = from, DatDir = dat, Auto = true,
                ChannelUrl = server.BaseUrl + "channels/stable.json", TrustKeyPath = keyPath,
            };
            Task<int> Run(string? target) => OnUiThreadAsync(async () =>
            {
                MainWindow window = new(options);
                if (target is not null)
                {
                    window.PrepareMove(from, target);
                }
                return await window.InstallAsync(CancellationToken.None);
            });
            // Neither a named folder nor a move's may be somebody else's, whatever its files are called.
            string foreign = Directory.CreateDirectory(Path.Combine(scratch.Path, "foreign")).FullName;
            Directory.CreateDirectory(Path.Combine(foreign, "versions"));
            File.WriteAllText(Path.Combine(foreign, PlayerLayout.CurrentFileName), "{}");
            File.WriteAllText(Path.Combine(foreign, PlayerLayout.UpdateFileName), "{}");
            string[] theirs = Everything(foreign);
            options.Root = foreign;
            Equal(2, await Run(null), "--root refuses another program's folder");
            options.Root = from;
            Equal(0, await Run(null), "installed in the first folder");
            Equal(2, await Run(foreign), "and so does a move");
            Equal(string.Join("|", theirs), string.Join("|", Everything(foreign)), "nothing was written there");
            Equal("{}", File.ReadAllText(Path.Combine(foreign, PlayerLayout.UpdateFileName)), "nor changed");
            Directory.CreateDirectory(Path.Combine(from, "Saved"));
            File.WriteAllText(Path.Combine(from, "Saved", "Game.ini"), "[settings]");
            string[] installed = Everything(from);

            File.WriteAllText(failMarker, "");
            True(await Run(to) != 0, "the content step fails");
            Equal(null, PlayerLayout.CurrentVersion(to), "the new folder is not an install");
            Equal(string.Join("|", installed), string.Join("|", Everything(from)), "the old one is as it was");
            File.Delete(failMarker);
            int fetched = server.ObjectRequests;
            Equal(0, await Run(to), "trying again finishes the move");
            Equal(NewVersion, PlayerLayout.CurrentVersion(to), "the new folder is the install");
            Equal("[settings]", File.ReadAllText(Path.Combine(to, "Saved", "Game.ini")), "with the player's settings");
            Equal(NewVersion, PlayerLayout.CurrentVersion(from), "the old one still starts");
            Equal(fetched, server.ObjectRequests,
                  "no release file is downloaded again");

            Task<int> finish;
            using (PlayerLayout.Lock(to))
            {
                Equal(1, InstallMove.RunFinish(to, TimeSpan.Zero), "nothing goes while another setup works on the install");
                True(Directory.Exists(from), "the old copy stays for the next close");
                finish = Task.Run(() => InstallMove.RunFinish(to, TimeSpan.FromMinutes(1)));
                await Task.Delay(300);
                False(finish.IsCompleted, "the background updater's lock is waited for");
            }
            Equal(0, await finish, "after the first game from the new folder");
            False(Directory.Exists(from), "the old copy is gone");
            False(File.Exists(Path.Combine(to, InstallMove.FileName)), "and the move is over");
            Equal(NewVersion, registry.Entry.Read(to, "DisplayVersion"), "Apps & Features lists the new folder");
            Equal(null, registry.Entry.Read(from, "DisplayVersion"), "and not the old one");
        }
        finally
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, previousRegistry);
        }
    }

    // Only the process that was found is ended, not another with its id.
    private static Task LauncherIsTheOneThatWaited()
    {
        using System.Diagnostics.Process self = System.Diagnostics.Process.GetCurrentProcess();
        Launchers.Ancestor found = new(self.Id, Environment.ProcessPath, self.StartTime);
        True(Launchers.IsSame(self, found), "the same process");
        False(Launchers.IsSame(self, found with { Started = found.Started.AddSeconds(-1) }), "a later one with its id");
        False(Launchers.IsSame(self, found with { Image = @"C:\other\Mattekar.exe" }), "another program");
        return Task.CompletedTask;
    }

    // What Setup's pages say an install needs is what a refusal says.
    private static Task RoomIsOneFigure()
    {
        NotEnoughSpaceException refused = Throws<NotEnoughSpaceException>(
            () => { DiskSpace.Require(Path.GetTempPath(), 1L << 60, 1L << 61); return null; });
        Equal(1L << 61, refused.Needed, "the stated figure");
        Contains($"{1L << 31} GB free", refused.Message, "in the message");
        DiskSpace.Require(Path.GetTempPath(), 1, 1L << 61);   // and it never refuses what fits
        return Task.CompletedTask;
    }

    // The folder page takes a good folder, says what is wrong with a bad one, and both ways in name it back.
    private static Task FolderPageChoosesTheFolder() => OnUiThread(() =>
    {
        using TestDirectory root = new();
        string standard = Path.Combine(root.Path, "standard");
        MainWindow window = new(new StartOptions { Root = standard });
        Equal(standard, window.PlaceText.Text, "the welcome page names the folder");
        window.ShowFolderPage(standard);
        window.FolderBox.Text = @"\\server\share\Mattekar";
        False(window.NextBtn.IsEnabled, "a share cannot be used");
        Contains("on a network", window.FolderStatus.Text, "and the page says why");

        TinyInstall(standard, "beta");
        MainWindow installed = new(new StartOptions { Root = standard });
        Equal("Move to another folder", installed.ChangeFolderLink.Content as string, "an install is moved, not re-chosen");
        Equal(System.Windows.Visibility.Collapsed, installed.NeedsList.Visibility, "whose player has what it needs");
        installed.ShowMovePage(standard, standard);
        False(installed.NextBtn.IsEnabled, "not to where it is");
        Contains("already in", installed.FolderStatus.Text, "which it says");
        Equal("Move", installed.NextBtn.Content as string, "the page's action");
        installed.FinishOutOfRoom(new("no room", "drive C", 10L << 30, 16L << 30));
        Equal("Move Mattekar to another drive", installed.OtherFolderBtn.Content as string, "an update without room offers the move");
        Equal(System.Windows.Visibility.Visible, installed.OtherFolderBtn.Visibility, "as the page's button");
    });

    /// <summary>The install folder's pages and messages, with the drives a player's PC would have.</summary>
    private static IEnumerable<(string Name, System.Windows.Window Window)> FolderScreens(string root)
    {
        InstallDrive small = new("drive C", DriveType.Fixed, "NTFS", true, 10L << 30);
        InstallDrive roomy = new("drive C", DriveType.Fixed, "NTFS", true, 96L << 30);
        InstallDrive big = new("drive D", DriveType.Fixed, "NTFS", true, 412L << 30);
        const string standard = @"C:\Users\Player\AppData\Local\Mattekar-beta";
        string installed = TinyInstall(Directory.CreateDirectory(Path.Combine(root, "played")).FullName, "beta");
        // The pictures name the folder a player would have, not this test's.
        MainWindow Named(MainWindow window)
        {
            foreach (System.Windows.Controls.TextBlock text in new[]
                     { window.PlaceText, window.FolderIntro, window.DoneText, window.DoneNote, window.UpdatesPlaceText })
            {
                text.Text = text.Text.Replace(installed, standard);
            }
            return window;
        }
        MainWindow Page(string folder = standard, InstallDrive? drive = null)
        {
            MainWindow window = new(new StartOptions { Root = folder }) { DriveOf = letter => drive ?? (letter == @"D:\" ? big : roomy) };
            window.ShowInstallPlace();
            return window;
        }

        yield return ("01b-welcome-too-little-room", Page(drive: small));
        yield return ("01c-welcome-other-drive", Page(@"D:\Mattekar-beta"));
        yield return ("01d-welcome-installed", Named(Page(installed)));
        MainWindow folder = Page();
        folder.ShowFolderPage(@"D:\Mattekar-beta");
        yield return ("01e-install-folder", folder);
        MainWindow noRoom = Page(drive: small);
        noRoom.ShowFolderPage(standard);
        yield return ("01f-install-folder-too-little-room", noRoom);
        MainWindow share = Page();
        share.ShowFolderPage(@"\\nas\games\Mattekar");
        yield return ("01g-install-folder-network", share);

        MainWindow move = Page(installed);
        move.ShowMovePage(standard, @"D:\Mattekar-beta");
        yield return ("20-move", move);
        MainWindow moving = Page(installed);
        moving.PrepareMove(installed, @"D:\Mattekar-beta");
        moving.ShowMoving();
        moving.PhaseText.Text = "Step 3 of 5: reading the game's models and textures";
        moving.Bar.Value = 42;
        moving.EtaText.Text = "Very rough time remaining: about 3 min";
        yield return ("21-moving", moving);
        foreach ((string name, int code) in new[] { ("22-moved", 0), ("23-move-stopped", -1), ("24-move-failed", 1) })
        {
            MainWindow done = Page(installed);
            done.PrepareMove(installed, @"D:\Mattekar-beta");
            done.FinishRun(code);
            yield return (name, Named(done));
        }
        NotEnoughSpaceException TooLittle(long needed) =>
            new(DiskSpace.Problem("drive C", 10L << 30, needed << 30)!, "drive C", 10L << 30, needed << 30);
        MainWindow refused = Page(drive: small);
        refused.FinishOutOfRoom(TooLittle(DiskSpace.InstallGigabytes));
        yield return ("25-install-too-little-room", refused);
        NotEnoughSpaceException room = TooLittle(DiskSpace.UpdateGigabytes);
        yield return ("26-update-too-little-room", MainWindow.NoRoomForUpdateDialog("2026.12.29.2", "2026.12.27.2", room, canMove: true));
        yield return ("27-update-too-little-room-no-other-drive",
                      MainWindow.NoRoomForUpdateDialog("2026.12.29.2", "2026.12.27.2", room, canMove: false));
        MainWindow updates = Page(installed);
        updates.ShowUpdates();
        yield return ("28-update-settings", Named(updates));
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct TestCredential
    {
        public uint Flags;
        public uint Type;
        public string TargetName;
        public string? Comment;
        public long LastWritten;
        public uint BlobSize;
        public IntPtr Blob;
        public uint Persist;
        public uint AttributeCount;
        public IntPtr Attributes;
        public string? TargetAlias;
        public string UserName;
    }

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CredWriteW(ref TestCredential credential, uint flags);

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CredReadW(string target, uint type, uint flags, out IntPtr credential);

    [DllImport("advapi32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CredDeleteW(string target, uint type, uint flags);

    [DllImport("advapi32.dll")]
    private static extern void CredFree(IntPtr buffer);
}
