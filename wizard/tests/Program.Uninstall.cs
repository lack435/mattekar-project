using System.Diagnostics;
using System.Security.AccessControl;
using System.Security.Principal;
using ACSetupWizard;
using Microsoft.Win32;

internal static partial class Program
{
    private const string OldVersion = "2026.09.28.1";
    private const string NewVersion = "2026.09.29.1";

    /// <summary>An installed root as setup leaves it: two versions whose Local sets hardlink a
    /// sealed file from cache\, a read-only file, a junction out of the install, the front door (and a
    /// set-aside one), current.json, update.json, the logs, and the player's Saved\ and
    /// MattekarHost.cfg.</summary>
    private static void FakeInstall(string root, string outside)
    {
        string cached = Path.Combine(PlayerLayout.CacheDirectory(root), "AcAssets", "corpus", "a.bin");
        Directory.CreateDirectory(Path.GetDirectoryName(cached)!);
        File.WriteAllBytes(cached, [1, 2, 3]);
        foreach (string version in new[] { OldVersion, NewVersion })
        {
            string versionDir = PlayerLayout.VersionDirectory(root, version);
            string local = Path.Combine(versionDir, "game", "Mattekar", "Content", "Mattekar", "Rendition", "Local", "Sets", "s");
            Directory.CreateDirectory(local);
            ChannelInstaller.LinkOrCopy(cached, Path.Combine(local, "a.bin"));
            Directory.CreateDirectory(Path.Combine(versionDir, "setup"));
            File.WriteAllBytes(Path.Combine(versionDir, "setup", "MattekarSetup.exe"), [4]);
            File.WriteAllBytes(Path.Combine(versionDir, "game", "install.lock"), []);
            PlayerLayout.WriteReleaseManifest(root, version, [5]);
        }
        True(LinkCount(cached) == 3, "the cache file and both Local sets are one file");
        Seal(cached);
        string readOnly = Path.Combine(PlayerLayout.VersionDirectory(root, NewVersion), "game", "read-only.txt");
        File.WriteAllBytes(readOnly, [6]);
        File.SetAttributes(readOnly, FileAttributes.ReadOnly);
        Junction(Path.Combine(PlayerLayout.VersionDirectory(root, NewVersion), "game", "linked"), outside);

        File.WriteAllBytes(Path.Combine(root, PlayerLayout.FrontDoorName), [7]);
        File.WriteAllBytes(Path.Combine(root, PlayerLayout.FrontDoorName + ".old-0123"), [7]);
        PlayerLayout.WriteCurrent(root, "beta", NewVersion, OldVersion);
        PlayerLayout.RecordChannel(root, new Uri("https://cdn.example.test/player/"), "beta", null, root);
        File.WriteAllText(Path.Combine(root, PlayerLayout.LogFileName), "log");
        File.WriteAllText(Path.Combine(root, PlayerLayout.PreviousLogFileName), "previous log");
        File.WriteAllText(Path.Combine(root, "update-check.log"), "log");
        File.WriteAllText(Path.Combine(root, "frontdoor.log"), "log");
        File.WriteAllText(Path.Combine(root, SystemCheck.CacheFileName), "{}");   // #10397
        Directory.CreateDirectory(Path.Combine(root, "Saved", "Config"));
        File.WriteAllText(Path.Combine(root, "Saved", "Config", "Game.ini"), "[settings]");
        File.WriteAllText(Path.Combine(root, PlayerLayout.HostConfigName), "hide=1\n");
    }

    /// <summary>Seal a file as Local-set activation does (tools/rendition/activation_v1.py): an
    /// Everyone entry that denies write and append data, through every name of the file.</summary>
    private static void Seal(string path)
    {
        FileInfo file = new(path);
        FileSecurity security = file.GetAccessControl();
        security.AddAccessRule(new FileSystemAccessRule(new SecurityIdentifier(WellKnownSidType.WorldSid, null),
                                                        FileSystemRights.WriteData | FileSystemRights.AppendData,
                                                        AccessControlType.Deny));
        file.SetAccessControl(security);
        Throws<UnauthorizedAccessException>(() => File.OpenWrite(path).Dispose());
    }

    private static void Junction(string link, string target)
    {
        using Process junction = Process.Start(new ProcessStartInfo("cmd.exe", ["/c", "mklink", "/J", link, target])
        {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true,
        })!;
        junction.WaitForExit();
        Equal(0, junction.ExitCode, "junction created");
    }

    /// <summary>An uninstall entry under a scratch HKCU key, never the real Apps &amp; Features list,
    /// and a Start-menu shortcut in a scratch folder, never the real Start menu.</summary>
    private sealed class TestRegistry : IDisposable
    {
        private readonly TestDirectory _programs = new();

        private const string ScratchKeys = @"Software\Mattekar\WizardTests";

        public string Parent { get; } = $@"{ScratchKeys}\{Environment.ProcessId}-{Guid.NewGuid():N}";
        public UninstallEntry Entry => new(Parent);
        public StartMenuShortcut Shortcut => new(_programs.Path);

        public void Dispose()
        {
            _programs.Dispose();
            Registry.CurrentUser.DeleteSubKeyTree(Parent, throwOnMissingSubKey: false);
            DeleteIfEmpty(ScratchKeys);
        }

        /// <summary>The entries of runs that were cut short: in the scratch keys, and in Windows' own list, where
        /// runs from before #10399 wrote them.</summary>
        public static void RemoveDead()
        {
            RemoveDead(UninstallEntry.WindowsParent);
            using RegistryKey? tests = Registry.CurrentUser.OpenSubKey(ScratchKeys);
            foreach (string name in tests?.GetSubKeyNames() ?? [])
            {
                // Another run's entries can be between two steps of a test.
                if (!int.TryParse(name.Split('-')[0], out int owner) || !IsRunning(owner))
                {
                    RemoveDead($@"{ScratchKeys}\{name}");
                    DeleteIfEmpty($@"{ScratchKeys}\{name}");
                }
            }
        }

        /// <summary>Only an entry whose install was inside the tests' own folder and is gone: never a player's.</summary>
        public static void RemoveDead(string parent)
        {
            UninstallEntry entries = new(parent);
            string tests = Path.GetFullPath(TestDirectory.Root) + Path.DirectorySeparatorChar;
            foreach (string root in entries.InstallLocations())
            {
                if (Path.GetFullPath(root).StartsWith(tests, StringComparison.OrdinalIgnoreCase) && !Directory.Exists(root))
                {
                    entries.Remove(root);
                }
            }
        }

        private static bool IsRunning(int id)
        {
            try
            {
                using System.Diagnostics.Process process = System.Diagnostics.Process.GetProcessById(id);
                return true;
            }
            catch (ArgumentException)
            {
                return false;
            }
        }

        private static void DeleteIfEmpty(string path)
        {
            using RegistryKey? key = Registry.CurrentUser.OpenSubKey(path);
            if (key is not null && key.SubKeyCount == 0 && key.ValueCount == 0)
            {
                Registry.CurrentUser.DeleteSubKey(path, throwOnMissingSubKey: false);
            }
        }
    }

    private static string[] Everything(string root) =>
        Directory.EnumerateFileSystemEntries(root, "*", new EnumerationOptions
        {
            RecurseSubdirectories = true, AttributesToSkip = FileAttributes.ReparsePoint,
        }).Select(path => Path.GetRelativePath(root, path)).Order(StringComparer.OrdinalIgnoreCase).ToArray();

    private static Task DeadTestEntriesAreRemoved()
    {
        using TestRegistry registry = new();
        using TestDirectory there = new();
        string gone = Path.Combine(TestDirectory.Root, "gone", "install");
        string players = Path.Combine(Path.GetTempPath(), "Games", "Mattekar");   // gone too, but not a test's
        string sibling = TestDirectory.Root + "-mine";
        foreach (string root in new[] { gone, there.Path, players, sibling })
        {
            registry.Entry.Write(root, NewVersion, Path.Combine(root, "MattekarSetup.exe"), 0);
        }
        TestRegistry.RemoveDead(registry.Parent);
        Equal(string.Join("|", new[] { there.Path, players, sibling }.Order()),
              string.Join("|", registry.Entry.InstallLocations().Order()), "only the entry whose test folder is gone is removed");
        return Task.CompletedTask;
    }

    private static Task ChannelShellEntriesStaySeparate() => OnUiThread(() =>
    {
        using TestDirectory test = new();
        using TestDirectory beta = new();
        using TestRegistry registry = new();
        string testFrontDoor = Path.Combine(test.Path, PlayerLayout.FrontDoorName);
        string betaFrontDoor = Path.Combine(beta.Path, PlayerLayout.FrontDoorName);
        File.WriteAllBytes(testFrontDoor, [1]);
        File.WriteAllBytes(betaFrontDoor, [2]);
        PlayerLayout.WriteCurrent(test.Path, "test", OldVersion);
        PlayerLayout.WriteCurrent(beta.Path, "beta", NewVersion);
        StartMenuShortcut testLink = registry.Shortcut.ForChannel("test");
        StartMenuShortcut betaLink = registry.Shortcut.ForChannel("beta");
        testLink.Write(test.Path);
        betaLink.Write(beta.Path);
        Equal(testFrontDoor, testLink.Target(), "Test shortcut starts Test");
        Equal(betaFrontDoor, betaLink.Target(), "Beta shortcut starts Beta");
        Equal(null, testLink.TryWriteSetup(test.Path), "wrote Test Setup shortcut");
        Equal(null, betaLink.TryWriteSetup(beta.Path), "wrote Beta Setup shortcut");
        Equal("Mattekar (Test) - Setup.lnk", Path.GetFileName(testLink.SetupLinkPath), "Setup shortcut name");
        Equal(testFrontDoor, testLink.SetupLink()?.Target, "Test Setup starts the stable front door");
        Equal("--setup", testLink.SetupLink()?.Arguments, "Test Setup uses maintenance mode");
        foreach ((string root, string version) in new[] { (test.Path, OldVersion), (test.Path, NewVersion), (beta.Path, NewVersion) })
        {
            string setup = Path.Combine(PlayerLayout.VersionDirectory(root, version), "setup");
            Directory.CreateDirectory(setup);
            File.WriteAllBytes(Path.Combine(setup, "MattekarSetup.exe"), [3]);
        }
        Equal(null, testLink.TryWriteSupport(test.Path, OldVersion), "wrote Test support shortcut");
        Equal(null, betaLink.TryWriteSupport(beta.Path, NewVersion), "wrote Beta support shortcut");
        byte[] betaSupport = File.ReadAllBytes(betaLink.SupportLinkPath);
        UninstallEntry entry = registry.Entry;
        Equal(null, entry.TryRegister(test.Path, OldVersion, 1), "registered Test");
        Equal(null, entry.TryRegister(beta.Path, NewVersion, 1), "registered Beta");
        Contains("Mattekar (Test)", (string)entry.Read(test.Path, "DisplayName")!, "Test display name");
        Contains("Mattekar (Beta)", (string)entry.Read(beta.Path, "DisplayName")!, "Beta display name");
        PlayerLayout.WriteCurrent(test.Path, "test", NewVersion, OldVersion);
        Equal(null, testLink.TryWriteSetup(test.Path), "refreshed Test Setup on update");
        Equal(testFrontDoor, testLink.SetupLink()?.Target, "the update keeps the version-independent target");

        True(Uninstaller.Remove(test.Path, false, entry, registry.Shortcut, null, _ => { }).Complete,
             "Test uninstall completes");
        Equal(null, testLink.Target(), "Test shortcut is removed");
        False(File.Exists(testLink.SetupLinkPath), "Test Setup shortcut is removed");
        False(File.Exists(testLink.SupportLinkPath), "Test support shortcut is removed");
        Equal(null, entry.Read(test.Path, "InstallLocation"), "Test uninstall entry is removed");
        Equal(betaFrontDoor, betaLink.Target(), "Beta shortcut is unchanged");
        Equal(betaFrontDoor, betaLink.SetupLink()?.Target, "Beta Setup shortcut is unchanged");
        True(File.ReadAllBytes(betaLink.SupportLinkPath).SequenceEqual(betaSupport), "Beta support shortcut is unchanged");
        Equal(beta.Path, entry.Read(beta.Path, "InstallLocation"), "Beta uninstall entry is unchanged");
        Equal(NewVersion, PlayerLayout.CurrentVersion(beta.Path), "Beta version is unchanged");
    });

    // The Apps & Features entry: written for the committed version, refreshed by an update, removed
    // by the uninstaller; a redirected parent keeps rehearsals out of the real list.
    private static Task UninstallEntryIsWrittenUpdatedAndRemoved()
    {
        using TestDirectory root = new();
        using TestRegistry registry = new();
        UninstallEntry entry = registry.Entry;
        Directory.CreateDirectory(PlayerLayout.CacheDirectory(root.Path));
        File.WriteAllBytes(Path.Combine(PlayerLayout.CacheDirectory(root.Path), "x.bin"), new byte[4096]);
        using (RegistryKey oldEntry = Registry.CurrentUser.CreateSubKey($@"{registry.Parent}\{UninstallEntry.KeyName(root.Path)}"))
        {
            oldEntry.SetValue("NoModify", 1, RegistryValueKind.DWord);
        }

        // Another folder's cache links the default folder's archive (SharedArchives): one file on the disk.
        string archive = Path.Combine(PlayerLayout.CacheDirectory(root.Path), "a.accontent");
        File.WriteAllBytes(archive, new byte[8192]);
        ChannelInstaller.LinkOrCopy(archive, Path.Combine(PlayerLayout.CacheDirectory(root.Path), "b.accontent"));

        Equal(null, entry.TryRegister(root.Path, OldVersion, 1 << 20), "registered");
        string setup = Path.Combine(PlayerLayout.VersionDirectory(root.Path, OldVersion), "setup", "MattekarSetup.exe");
        Equal($"\"{setup}\" --uninstall --root \"{root.Path}\"", entry.Read(root.Path, "UninstallString"),
              "the uninstaller is the version's own setup");
        Equal($"\"{setup}\" --uninstall --root \"{root.Path}\" --quiet", entry.Read(root.Path, "QuietUninstallString"),
              "the quiet uninstaller");
        Equal(OldVersion, entry.Read(root.Path, "DisplayVersion"), "version");
        Equal(root.Path, entry.Read(root.Path, "InstallLocation"), "install location");
        Equal(Path.Combine(root.Path, PlayerLayout.FrontDoorName), entry.Read(root.Path, "DisplayIcon"), "the front door's icon");
        Equal(((1 << 20) + 4096 + 8192) / 1024, entry.Read(root.Path, "EstimatedSize"), "release plus cache, in KiB");
        string modify = $"\"{Path.Combine(root.Path, PlayerLayout.FrontDoorName)}\" --setup";
        Equal(modify, entry.Read(root.Path, "ModifyPath"), "Modify starts the front door in Setup mode");
        Equal(null, entry.Read(root.Path, "NoModify"), "the old Modify suppression is cleared");
        Contains("Mattekar (", (string)entry.Read(root.Path, "DisplayName")!, "a non-default root names itself");
        object? installed = entry.Read(root.Path, "InstallDate");

        Equal(null, entry.TryRegister(root.Path, NewVersion, 2 << 20), "an update registers again");
        Equal(NewVersion, entry.Read(root.Path, "DisplayVersion"), "the version follows the update");
        Contains(NewVersion, (string)entry.Read(root.Path, "UninstallString")!, "and the uninstaller");
        Equal(modify, entry.Read(root.Path, "ModifyPath"), "the Modify command stays stable after an update");
        Equal(installed, entry.Read(root.Path, "InstallDate"), "the install date stays");

        Equal("Mattekar", UninstallEntry.KeyName(PlayerLayout.DefaultRoot), "the default root's key");
        Equal("Mattekar", UninstallEntry.KeyName(PlayerLayout.DefaultRoot + "\\"), "however it is spelled");
        string other = UninstallEntry.KeyName(root.Path);
        True(other.StartsWith("Mattekar-", StringComparison.Ordinal) && other.Length == 17, "another root's key");
        Equal(other, UninstallEntry.KeyName(root.Path.ToUpperInvariant()), "stable for the same root");
        using (RegistryKey? key = Registry.CurrentUser.OpenSubKey($@"{registry.Parent}\{other}"))
        {
            True(key is not null, "written under the given parent");
        }

        string? previous = Environment.GetEnvironmentVariable(UninstallEntry.ParentVariable);
        try
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, registry.Parent);
            Equal(NewVersion, UninstallEntry.ForThisUser().Read(root.Path, "DisplayVersion"), "the variable redirects");
        }
        finally
        {
            Environment.SetEnvironmentVariable(UninstallEntry.ParentVariable, previous);
        }
        Throws<ArgumentException>(() => new UninstallEntry(@"HKEY_LOCAL_MACHINE\Software"));

        entry.Remove(root.Path);
        Equal(null, entry.Read(root.Path, "DisplayVersion"), "removed");
        entry.Remove(root.Path);   // twice is fine
        return Task.CompletedTask;
    }

    // Nothing is removed while setup, a program from the install, or an open lease holds it.
    private static Task UninstallRefusesWhileInUse()
    {
        using TestDirectory root = new();
        using TestDirectory outside = new();
        using TestRegistry registry = new();
        FakeInstall(root.Path, outside.Path);
        registry.Entry.Write(root.Path, NewVersion, "setup.exe", 1);
        string[] before = Everything(root.Path);
        List<string> log = new();

        using (FileStream setupRunning = PlayerLayout.Lock(root.Path))
        {
            UninstallResult result = Uninstaller.Remove(root.Path, true, registry.Entry, registry.Shortcut, null, log.Add);
            Contains("setup is running", result.Refusal ?? "", "a running setup");
        }
        // The runtime's shared install lease in the previous version (a game still running from it).
        string lease = Path.Combine(PlayerLayout.VersionDirectory(root.Path, OldVersion), "game", "install.lock");
        using (FileStream running = new(lease, FileMode.Open, FileAccess.ReadWrite, FileShare.ReadWrite))
        {
            UninstallResult result = Uninstaller.Remove(root.Path, true, registry.Entry, registry.Shortcut, null, log.Add);
            Contains($"Mattekar {OldVersion} is in use", result.Refusal ?? "", "an open lease");
        }
        // A program running from the install (here a copy of ping standing in for the host).
        string host = Path.Combine(PlayerLayout.VersionDirectory(root.Path, NewVersion), "game", PlayerLayout.HostName);
        File.Copy(Path.Combine(Environment.SystemDirectory, "PING.EXE"), host);
        using (Process process = Process.Start(new ProcessStartInfo(host, ["-n", "60", "127.0.0.1"])
               { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true })!)
        {
            try
            {
                string why = Uninstaller.WhyNot(root.Path) ?? "";
                Contains($"{PlayerLayout.HostName} (process {process.Id})", why, "names what runs");
                Contains("Close it first", Uninstaller.Remove(root.Path, true, registry.Entry, registry.Shortcut, null,
                                                              log.Add).Refusal ?? "", "refused");
            }
            finally
            {
                process.Kill();
                process.WaitForExit();
            }
        }
        File.Delete(host);
        Equal(string.Join("|", before), string.Join("|", Everything(root.Path)), "nothing was removed or moved");
        Equal(NewVersion, registry.Entry.Read(root.Path, "DisplayVersion"), "the entry stays");
        Contains("no Mattekar install", Uninstaller.WhyNot(outside.Path) ?? "", "a folder that is not an install");
        // A folder that happens to have versions\ and cache\ of its own (a home folder) is not one either.
        Directory.CreateDirectory(Path.Combine(outside.Path, "versions", "notes"));
        Directory.CreateDirectory(Path.Combine(outside.Path, "cache"));
        Contains("no Mattekar install", Uninstaller.Remove(outside.Path, true, registry.Entry, registry.Shortcut, null,
                                                           log.Add).Refusal ?? "", "refused");
        True(Directory.Exists(Path.Combine(outside.Path, "versions", "notes"))
             && Directory.Exists(Path.Combine(outside.Path, "cache")), "and untouched");

        True(Uninstaller.Remove(root.Path, true, registry.Entry, registry.Shortcut, null, log.Add).Complete, "removed once nothing runs");
        return Task.CompletedTask;
    }

    // Everything Mattekar put there goes -- sealed, hardlinked, read-only files included, and a
    // junction without its target -- while the player's settings stay unless asked, and what is not
    // Mattekar's is never touched.
    private static Task UninstallRemovesTheInstall()
    {
        using TestDirectory outside = new();
        File.WriteAllText(Path.Combine(outside.Path, "sentinel.txt"), "not Mattekar's");

        using (TestDirectory root = new())
        using (TestRegistry registry = new())
        {
            FakeInstall(root.Path, outside.Path);
            File.WriteAllText(Path.Combine(root.Path, "notes.txt"), "the player's own file");
            registry.Entry.Write(root.Path, NewVersion, "setup.exe", 1);
            UninstallResult kept = Uninstaller.Remove(root.Path, false, registry.Entry, registry.Shortcut, null, _ => { });
            True(kept.Complete, $"removed: {string.Join(", ", kept.Left)}");
            True(kept.SettingsKept, "settings kept");
            Equal(string.Join("|", ["MattekarHost.cfg", "notes.txt", "Saved", @"Saved\Config", @"Saved\Config\Game.ini"]),
                  string.Join("|", Everything(root.Path)), "only the settings and the player's own file stay");
            Equal(Path.Combine(root.Path, "notes.txt"), string.Join("|", kept.Foreign), "the foreign file is reported");
            Equal(null, registry.Entry.Read(root.Path, "DisplayVersion"), "the entry is gone");
        }
        True(File.Exists(Path.Combine(outside.Path, "sentinel.txt")), "the junction was removed, not followed");

        using (TestDirectory root = new())
        using (TestRegistry registry = new())
        {
            FakeInstall(root.Path, outside.Path);
            // Saved\ as a junction out of the install (a player who moved it): the link goes, not its target.
            Directory.Delete(Path.Combine(root.Path, "Saved"), recursive: true);
            Junction(Path.Combine(root.Path, "Saved"), outside.Path);
            UninstallResult all = Uninstaller.Remove(root.Path, true, registry.Entry, registry.Shortcut, null, _ => { });
            True(all.Complete && !all.SettingsKept, "everything removed");
            False(Directory.Exists(root.Path), "the root itself is gone");
        }
        True(File.Exists(Path.Combine(outside.Path, "sentinel.txt")), "still not followed");
        return Task.CompletedTask;
    }

    // #10468: the passwords Windows keeps for this install stay with the settings, and the player is told; they go
    // with the settings when asked, and another install's never do.
    private static Task UninstallSettlesTheSavedPasswords()
    {
        using TestDirectory outside = new();
        using TestDirectory root = new();
        using TestDirectory other = new();
        using TestRegistry registry = new();
        const string account = "tester";
        try
        {
            byte[] secret = SaveTestCredential(root.Path, account);
            byte[] others = SaveTestCredential(other.Path, account);
            FakeInstall(root.Path, outside.Path);
            UninstallResult kept = Uninstaller.Remove(root.Path, false, registry.Entry, registry.Shortcut, null, _ => { });
            True(kept.Complete && kept.PasswordsKept, "the uninstall says the password is kept");
            True(ReadTestCredential(root.Path, account)?.SequenceEqual(secret) == true, "and it is");

            FakeInstall(root.Path, outside.Path);
            UninstallResult all = Uninstaller.Remove(root.Path, true, registry.Entry, registry.Shortcut, null, _ => { });
            True(all.Complete && !all.PasswordsKept, "removed with the settings");
            Equal(null, ReadTestCredential(root.Path, account), "the password is gone");
            True(ReadTestCredential(other.Path, account)?.SequenceEqual(others) == true, "another install's stays");
        }
        finally
        {
            CredDeleteW(LoginCredentials.PrefixFor(root.Path) + account, 1, 0);
            CredDeleteW(LoginCredentials.PrefixFor(other.Path) + account, 1, 0);
        }
        return Task.CompletedTask;
    }

    // The Start-menu shortcut (ADR 0054) starts the install's front door and goes with the install;
    // one the player pointed somewhere else stays.
    private static Task UninstallRemovesOnlyItsOwnShortcut()
    {
        using TestDirectory outside = new();
        using (TestDirectory root = new())
        using (TestRegistry registry = new())
        {
            FakeInstall(root.Path, outside.Path);
            registry.Shortcut.Write(root.Path);
            Equal(Path.Combine(root.Path, PlayerLayout.FrontDoorName), registry.Shortcut.Target(), "starts the front door");
            Equal(null, registry.Shortcut.TryWriteSupport(root.Path, OldVersion), "support shortcut is written");
            Equal(null, registry.Shortcut.TryWriteSetup(root.Path), "legacy Setup shortcut is written");
            True(File.Exists(registry.Shortcut.SupportLinkPath), "support shortcut is in Programs");
            byte[] oldSupport = File.ReadAllBytes(registry.Shortcut.SupportLinkPath);
            Equal(null, registry.Shortcut.TryWriteSupport(root.Path, NewVersion, onlyIfOwned: true),
                  "support shortcut can be refreshed");
            False(oldSupport.SequenceEqual(File.ReadAllBytes(registry.Shortcut.SupportLinkPath)),
                  "the legacy link was updated before the old setup is retired");
            True(Uninstaller.Remove(root.Path, true, registry.Entry, registry.Shortcut, null, _ => { }).Complete, "removed");
            False(File.Exists(registry.Shortcut.LinkPath), "the shortcut went with the install");
            False(File.Exists(registry.Shortcut.SupportLinkPath), "the support shortcut went with the install");
            False(File.Exists(registry.Shortcut.SetupLinkPath), "the legacy Setup shortcut went with the install");
        }
        using (TestDirectory root = new())
        using (TestRegistry registry = new())
        {
            FakeInstall(root.Path, outside.Path);
            registry.Shortcut.Write(outside.Path);   // the player repointed it
            Equal(null, registry.Shortcut.TryWriteSupport(outside.Path, NewVersion), "another install's support shortcut");
            Equal(null, registry.Shortcut.TryWriteSetup(outside.Path), "another install's Setup shortcut");
            byte[] otherSupport = File.ReadAllBytes(registry.Shortcut.SupportLinkPath);
            Equal(null, registry.Shortcut.TryWriteSupport(root.Path, NewVersion, onlyIfOwned: true),
                  "no refresh needed for a shortcut to another install");
            True(otherSupport.SequenceEqual(File.ReadAllBytes(registry.Shortcut.SupportLinkPath)),
                 "the other install's support shortcut is untouched");
            True(Uninstaller.Remove(root.Path, true, registry.Entry, registry.Shortcut, null, _ => { }).Complete, "removed");
            Equal(Path.Combine(outside.Path, PlayerLayout.FrontDoorName), registry.Shortcut.Target(), "the repointed shortcut stays");
            True(File.Exists(registry.Shortcut.SupportLinkPath), "support shortcut for another install stays");
            Equal(Path.Combine(outside.Path, PlayerLayout.FrontDoorName), registry.Shortcut.SetupLink()?.Target,
                  "Setup shortcut for another install stays");
        }
        return Task.CompletedTask;
    }

    // Run from a version's own setup (as Apps & Features does), the uninstaller removes everything
    // but its own folder, which a hidden cmd removes once it exits -- then versions\ and the root,
    // each only if empty.
    private static async Task UninstallRemovesItsOwnFolderAfterExit()
    {
        using TestDirectory outside = new();
        using TestDirectory root = new();
        using TestRegistry registry = new();
        FakeInstall(root.Path, outside.Path);
        string setup = Path.Combine(PlayerLayout.VersionDirectory(root.Path, NewVersion), "setup");
        UninstallResult result;
        Process? cleanup;
        // The running setup's image: open, so it cannot be removed until "setup exits".
        using (FileStream running = new(Path.Combine(setup, "MattekarSetup.exe"), FileMode.Open, FileAccess.Read,
                                        FileShare.Read))
        {
            result = Uninstaller.Remove(root.Path, false, registry.Entry, registry.Shortcut, setup, _ => { });
            True(result.Complete, $"removed: {string.Join(", ", result.Left)}");
            Equal(setup, result.Pending, "its own folder is pending");
            Equal(string.Join("|", ["MattekarHost.cfg", "Saved", @"Saved\Config", @"Saved\Config\Game.ini", "versions",
                                     $@"versions\{NewVersion}", $@"versions\{NewVersion}\setup",
                                     $@"versions\{NewVersion}\setup\MattekarSetup.exe"]),
                  string.Join("|", Everything(root.Path)), "only its own folder and the settings are left");
            // The removal gives up after a minute, so it starts only when the player has closed the last window.
            List<string> order = new();
            ProcessStartInfo? removal = null;
            Equal(UninstallCommand.Removed, UninstallCommand.Finish(result, root.Path, left => order.Add($"window, {left.Count} left"),
                  start => { order.Add("removal"); removal = start; }, _ => { }), "everything is removed");
            Equal("window, 0 left|removal", string.Join("|", order), "the last window comes before the removal");
            order.Clear();
            Equal(UninstallCommand.PartlyRemoved, UninstallCommand.Finish(result, root.Path,
                  left => order.Add($"window, {left.Count} left"), _ => throw new System.ComponentModel.Win32Exception(5),
                  _ => { }), "a removal that cannot start leaves the folder");
            Equal("window, 0 left|window, 1 left", string.Join("|", order), "and the player is told");
            cleanup = Process.Start(removal!);
            await Task.Delay(TimeSpan.FromSeconds(2));
            True(File.Exists(Path.Combine(setup, "MattekarSetup.exe")), "not while it runs");
        }
        using (cleanup)
        {
            True(cleanup!.WaitForExit(TimeSpan.FromSeconds(90)), "the cleanup finishes");
        }
        Equal(string.Join("|", ["MattekarHost.cfg", "Saved", @"Saved\Config", @"Saved\Config\Game.ini"]),
              string.Join("|", Everything(root.Path)), "its folder and the empty versions\\ went; the settings stay");

        // With the settings gone too, the root goes with the last folder.
        File.Delete(Path.Combine(root.Path, PlayerLayout.HostConfigName));
        Directory.Delete(Path.Combine(root.Path, "Saved"), recursive: true);
        Directory.CreateDirectory(setup);
        File.WriteAllBytes(Path.Combine(setup, "MattekarSetup.exe"), [1]);
        using (Process last = Process.Start(Uninstaller.RemovalAfterExit(setup, root.Path)!)!)
        {
            True(last.WaitForExit(TimeSpan.FromSeconds(90)), "the cleanup finishes");
        }
        False(Directory.Exists(root.Path), "the root is gone");
        Equal(null, Uninstaller.RemovalAfterExit(Path.Combine(root.Path, "100%", "setup"), root.Path),
              "a path cmd would expand is left alone");
    }
}
