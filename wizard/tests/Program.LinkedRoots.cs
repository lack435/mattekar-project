using ACSetupWizard;

internal static partial class Program
{
    // #7803: under Proton, Wine reports Z:\ and every mount point as a reparse point, and a Steam
    // library or a symlinked games folder can make the player's install root itself one. The
    // launch-time update must work there; only links beneath the root are refused.
    private static async Task LaunchUpdateWorksUnderALinkedInstallRoot()
    {
        using TestDirectory scratch = new();
        string mounted = Path.Combine(scratch.Path, "mounted");
        Directory.CreateDirectory(mounted);
        string mountPoint = Path.Combine(scratch.Path, "games");
        Junction(mountPoint, mounted);
        string linkedRootTarget = Path.Combine(scratch.Path, "elsewhere");
        Directory.CreateDirectory(linkedRootTarget);
        string linkedRoot = Path.Combine(scratch.Path, "Mattekar");
        Junction(linkedRoot, linkedRootTarget);
        try
        {
            // An install whose ancestor is a mount point, and one whose root is itself a link.
            foreach (string root in new[] { Path.Combine(mountPoint, "Mattekar"), linkedRoot })
            {
                await StageHandoffUnder(root);
                string game = Path.Combine(PlayerLayout.VersionDirectory(root, "2026.10.30.1"), "game");
                MapArtifactDownloader.EnsureNoReparsePoints(game,
                    Path.Combine(game, MapArtifactDownloader.MapRootDirectoryName, "active.json"));
            }

            // A link beneath the root is still never written through.
            string root2 = Path.Combine(mountPoint, "Other");
            Directory.CreateDirectory(root2);
            string outside = Path.Combine(scratch.Path, "outside");
            Directory.CreateDirectory(outside);
            Junction(UpdateHandoff.StagingRoot(root2), outside);
            Contains("junction or link", (await ThrowsAsync<InvalidDataException>(() => StageHandoffUnder(root2))).Message,
                     "a junctioned updater\\ is refused");
            Equal(0, Directory.EnumerateFileSystemEntries(outside).Count(), "nothing written through the junction");
            Directory.Delete(UpdateHandoff.StagingRoot(root2));
        }
        finally
        {
            // The links themselves, never their targets.
            Directory.Delete(linkedRoot);
            Directory.Delete(mountPoint);
        }
    }

    private static async Task StageHandoffUnder(string root)
    {
        SyntheticRelease installed = new(new Dictionary<string, byte[]>
        {
            ["game/MattekarHost.exe"] = PatternBytes(300, 41), ["setup/MattekarSetup.exe"] = PatternBytes(300, 42),
        }, "2026.10.30.1", updaterSchema: PlayerRelease.UpdaterSchema);
        SyntheticRelease offered = new(new Dictionary<string, byte[]>
        {
            ["game/MattekarHost.exe"] = PatternBytes(300, 43), ["setup/MattekarSetup.exe"] = PatternBytes(300, 44),
        }, "2026.11.01.1", updaterSchema: PlayerRelease.UpdaterSchema);
        if (!Directory.Exists(PlayerLayout.VersionDirectory(root, "2026.10.30.1")))
        {
            ReleasePlan current = await InstallAsync(root, installed, seed: null);
            PlayerLayout.WriteReleaseManifest(root, current.Pointer.Version, current.ReleaseBytes);
        }
        using HttpClient http = new(new FixtureHandler(offered.Hosted, "/player/"));
        ChannelInstaller installer = new(http);
        (Uri baseUri, ChannelPointer pointer) = await installer.FetchPointerAsync(
            HandoffChannel, offered.PublicKey, CancellationToken.None);
        (string entry, _) = await UpdateHandoff.StageAsync(installer, baseUri, pointer, root,
            ChannelInstaller.LoadSeed(root, "2026.10.30.1"), CancellationToken.None);
        True(File.Exists(entry), $"the offered setup is staged under {root}");
    }

    // #7802: a Local-set file reports read-only under Proton once activation seals it, and
    // Windows refuses to rename over a read-only name the same way. A release file is replaced
    // anyway, and the file's other name keeps its bytes.
    private static Task ReplacingAReadOnlyLinkedFileKeepsItsOtherName()
    {
        using TestDirectory scratch = new();
        string cached = Path.Combine(scratch.Path, "cached.bin");
        string installed = Path.Combine(scratch.Path, "installed.bin");
        string fresh = Path.Combine(scratch.Path, "fresh.bin");
        File.WriteAllBytes(cached, [1, 2, 3]);
        ChannelInstaller.LinkOrCopy(cached, installed);
        True(LinkCount(installed) >= 2, "the two names share one file");
        File.SetAttributes(cached, FileAttributes.ReadOnly);
        True(File.GetAttributes(installed).HasFlag(FileAttributes.ReadOnly), "the attribute is the file's");
        File.WriteAllBytes(fresh, [9]);
        Throws<UnauthorizedAccessException>(() => File.Move(fresh, installed, overwrite: true));

        ChannelInstaller.LinkOrCopy(fresh, installed);
        SequenceEqual(new byte[] { 9 }, File.ReadAllBytes(installed), "the name holds the new file");
        SequenceEqual(new byte[] { 1, 2, 3 }, File.ReadAllBytes(cached), "the other name keeps its bytes");
        File.SetAttributes(cached, FileAttributes.Normal);
        return Task.CompletedTask;
    }
}
