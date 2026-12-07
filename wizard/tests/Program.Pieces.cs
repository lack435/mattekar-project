using System.Text;
using System.Text.Json.Nodes;
using ACSetupWizard;

internal static partial class Program
{
    private static byte[] RandomBytes(int count, int seed)
    {
        byte[] bytes = new byte[count];
        new Random(seed).NextBytes(bytes);
        return bytes;
    }

    // Release format v2 (#3510): a pieced file installs from its pieces, an update copies the
    // pieces the installed version already has and downloads only the rest.
    private static async Task PiecedFileInstallsAndUpdatesFromTheInstalledPieces()
    {
        int[] sizes = [9000, 7000, 11000, 5000];
        byte[] oldContainer = RandomBytes(sizes.Sum(), 11);
        byte[] newContainer = (byte[])oldContainer.Clone();
        RandomBytes(7000, 12).CopyTo(newContainer, 9000);   // the second piece changes
        byte[] small = RandomBytes(300, 13);
        Dictionary<string, int[]> pieced = new() { ["game/Paks/Mattekar-Windows.ucas"] = sizes };
        SyntheticRelease first = new(new Dictionary<string, byte[]>
        {
            ["game/Paks/Mattekar-Windows.ucas"] = oldContainer, ["setup/Mattekar.exe"] = small,
        }, "2026.09.26.1", pieced);
        SyntheticRelease second = new(new Dictionary<string, byte[]>
        {
            ["game/Paks/Mattekar-Windows.ucas"] = newContainer, ["setup/Mattekar.exe"] = small,
        }, "2026.09.26.2", pieced);

        using TestDirectory root = new();
        ReleasePlan firstPlan = await InstallAsync(root.Path, first, seed: null);
        True(firstPlan.Release.Files.Single(file => file.Path.EndsWith(".ucas")).Pieced, "listed as pieces");
        string firstDir = PlayerLayout.VersionDirectory(root.Path, firstPlan.Pointer.Version);
        string oldUcas = ChannelInstaller.TargetPath(firstDir, "game/Paks/Mattekar-Windows.ucas");
        SequenceEqual(oldContainer, File.ReadAllBytes(oldUcas), "assembled from its pieces");
        PlayerLayout.WriteReleaseManifest(root.Path, firstPlan.Pointer.Version, firstPlan.ReleaseBytes);
        InstallSeed seed = ChannelInstaller.LoadSeed(root.Path, firstPlan.Pointer.Version)
            ?? throw new InvalidOperationException("no seed from the installed version");
        Equal(4, seed.PieceBySha256!.Count, "the seed knows where its pieces are");

        FixtureHandler handler = new(second.Hosted, "/player/");
        using HttpClient http = new(handler);
        ChannelInstaller installer = new(http);
        ReleasePlan plan = await installer.FetchAsync("https://cdn.example.test/player/channels/stable.json",
                                                      second.PublicKey, CancellationToken.None);
        string versionDir = PlayerLayout.VersionDirectory(root.Path, plan.Pointer.Version);
        DownloadSummary summary = await installer.DownloadAsync(plan, versionDir, 2, CancellationToken.None, seed);
        Equal(1, summary.Fetched, "only the changed piece is downloaded");
        Equal(1, handler.ObjectRequests, "one object request");
        Equal(3, summary.PiecesReused, "the other pieces come from the installed version");
        SequenceEqual(newContainer, File.ReadAllBytes(ChannelInstaller.TargetPath(versionDir,
                          "game/Paks/Mattekar-Windows.ucas")), "the new container is exact");
        SequenceEqual(oldContainer, File.ReadAllBytes(oldUcas), "the installed version is untouched");
        False(Directory.EnumerateFiles(versionDir, "*.partial", SearchOption.AllDirectories).Any(),
              "no partial files left");

        // A damaged range in the installed file is downloaded, never trusted.
        using TestDirectory other = new();
        File.WriteAllBytes(oldUcas, [.. oldContainer[..20000], .. new byte[oldContainer.Length - 20000]]);
        handler.ObjectRequests = 0;
        string fresh = PlayerLayout.VersionDirectory(other.Path, plan.Pointer.Version);
        DownloadSummary repaired = await installer.DownloadAsync(plan, fresh, 2, CancellationToken.None, seed);
        // Bytes 20000 on are zeroed: of the three pieces the update could copy (0-9000, 16000-27000,
        // 27000-32000), only the first is still intact.
        Equal(1, repaired.PiecesReused, "the intact piece is copied");
        Equal(3, repaired.Fetched, "the changed piece and the two damaged ones are downloaded");
        SequenceEqual(newContainer, File.ReadAllBytes(ChannelInstaller.TargetPath(fresh,
                          "game/Paks/Mattekar-Windows.ucas")), "still exact");
    }

    private static async Task BadPiecesNeverProduceAFile()
    {
        int[] sizes = [4000, 4000, 4000];
        byte[] container = RandomBytes(sizes.Sum(), 21);
        Dictionary<string, int[]> pieced = new() { ["game/big.bin"] = sizes };

        // Pieces damaged in transit: retried, then the pass fails with nothing kept.
        SyntheticRelease release = new(new Dictionary<string, byte[]> { ["game/big.bin"] = container },
                                       pieces: pieced);
        foreach (string damage in new[] { "flip", "extra" })
        {
            using TestDirectory root = new();
            using HttpClient http = new(new FixtureHandler(release.Hosted, "/player/") { Damage = damage });
            ChannelInstaller installer = new(http);
            ReleasePlan plan = await installer.FetchAsync("https://cdn.example.test/player/channels/stable.json",
                                                          release.PublicKey, CancellationToken.None);
            string versionDir = PlayerLayout.VersionDirectory(root.Path, plan.Pointer.Version);
            IOException failure = await ThrowsAsync<IOException>(() =>
                installer.DownloadAsync(plan, versionDir, 1, CancellationToken.None));
            Contains("after 3 attempts", failure.Message, $"{damage}: retried, then failed");
            False(File.Exists(ChannelInstaller.TargetPath(versionDir, "game/big.bin")), $"{damage}: no file");
            False(Directory.EnumerateFiles(versionDir, "*.partial", SearchOption.AllDirectories).Any(),
                  $"{damage}: no partial left");
        }

        // Pieces that are each right but do not join to the listed file hash.
        SyntheticRelease lying = new(new Dictionary<string, byte[]> { ["game/big.bin"] = container },
                                     pieces: pieced, wholeSha: new Dictionary<string, string>
                                     {
                                         ["game/big.bin"] = PlayerRelease.Sha256Hex(Encoding.ASCII.GetBytes("other")),
                                     });
        using TestDirectory lyingRoot = new();
        using HttpClient lyingHttp = new(new FixtureHandler(lying.Hosted, "/player/"));
        ChannelInstaller lyingInstaller = new(lyingHttp);
        ReleasePlan lyingPlan = await lyingInstaller.FetchAsync("https://cdn.example.test/player/channels/stable.json",
                                                                lying.PublicKey, CancellationToken.None);
        string lyingDir = PlayerLayout.VersionDirectory(lyingRoot.Path, lyingPlan.Pointer.Version);
        await ThrowsAsync<InvalidDataException>(() =>
            lyingInstaller.DownloadAsync(lyingPlan, lyingDir, 1, CancellationToken.None));
        False(File.Exists(ChannelInstaller.TargetPath(lyingDir, "game/big.bin")), "no file from a bad join");

        // Pieces belong to v2 only.
        SyntheticRelease v1 = new(new Dictionary<string, byte[]> { ["game/big.bin"] = container },
                                  pieces: pieced, schema: PlayerRelease.ReleaseSchemaV1);
        using HttpClient v1Http = new(new FixtureHandler(v1.Hosted, "/player/"));
        await ThrowsAsync<InvalidDataException>(() => new ChannelInstaller(v1Http).FetchAsync(
            "https://cdn.example.test/player/channels/stable.json", v1.PublicKey, CancellationToken.None));
    }
}
