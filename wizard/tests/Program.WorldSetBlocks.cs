using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using ACSetupWizard;

internal static partial class Program
{
    private const string RetailWorld = "2072-982-994";
    private const string ServerWorld = "2101-1203-994";
    private const string CoverageFile = "BiomeCoverage/acbc_0000_17.acbc";
    private const string DressingFile = "BiomeFamilyDressing/acbk_0000_17.acbk";

    /// <summary>A tier file laid out as the bake writes it: header (with the recipe the test gives), the
    /// dressing's species table, one entry per block, then the blocks.</summary>
    private static byte[] BlockFile(bool coverage, byte recipe, byte[][] blocks)
    {
        int header = coverage ? 176 : 242;
        int table = coverage ? 0 : 40;
        byte[] head = new byte[header + table + blocks.Length * 64];
        void U32(int at, long value) => BinaryPrimitives.WriteUInt32LittleEndian(head.AsSpan(at), (uint)value);
        Encoding.ASCII.GetBytes(coverage ? "ACBC" : "ACBK").CopyTo(head, 0);
        U32(4, coverage ? 3 : 1);
        U32(8, header);
        BinaryPrimitives.WriteInt64LittleEndian(head.AsSpan(12), head.Length + blocks.Sum(block => (long)block.Length));
        U32(coverage ? 28 : 26, blocks.Length);
        U32(coverage ? 36 : 30, 64);
        if (!coverage)
        {
            U32(34, header);
            U32(38, table);
        }
        BinaryPrimitives.WriteInt64LittleEndian(head.AsSpan(coverage ? 40 : 42), head.Length);
        head[header - 1] = recipe;
        int offset = 0;
        for (int index = 0; index < blocks.Length; index++)
        {
            int at = header + table + index * 64;
            U32(at, index);
            U32(at + 4, 100 + index);
            U32(at + 8, blocks[index].Length / 2);
            U32(at + 12, offset);
            U32(at + 16, coverage ? offset + 100 : blocks[index].Length);
            U32(at + 20, coverage ? blocks[index].Length - 100 : 1);
            SHA256.HashData([.. head[at..(at + 12)], .. blocks[index]]).CopyTo(head, at + 24);
            offset += blocks[index].Length;
        }
        return [.. head, .. blocks.SelectMany(block => block)];
    }

    private static byte[][] LandBlocks(int seed, params int[] changed) =>
        [.. Enumerable.Range(0, 12).Select(index =>
            RandomBytes(1000 + index * 10, seed + index + (changed.Contains(index) ? 5000 : 0)))];

    private sealed class WorldSetHost
    {
        public const string Prefix = "world-components/";
        public Dictionary<string, byte[]> Hosted { get; } = new(StringComparer.Ordinal);
        public static Uri Base => new(FixtureUrl);

        public string Host(byte[] bytes)
        {
            string hash = PlayerRelease.Sha256Hex(bytes);
            Hosted[$"{Prefix}objects/{hash}"] = bytes;
            return hash;
        }

        // The record list of a set whose server patched nothing: its magic, version and three zero counts.
        private const string NoLandRecords = "TUtPUAEAAAAAAAAAAAAAAAAAAAA=";

        public WorldComponentEntry Set(char idDigit, string source, byte[] coverage, byte[] dressing, string? patchedSource = null,
            string landRecords = NoLandRecords)
        {
            var tiers = new Dictionary<string, object>(StringComparer.Ordinal);
            foreach ((string path, byte[] bytes) in new[] { (CoverageFile, coverage), (DressingFile, dressing),
                         ("BiomeGroundFields/fields.acbg", new byte[] { 1 }), ("BiomeTownWear/wear.acbw", [2]) })
            {
                string tier = path.Split('/')[0];
                tiers.Add(tier, new
                {
                    directory = tier,
                    entries = new[] { new { name = path.Split('/')[1], bytes = bytes.Length, sha256 = Host(bytes) } },
                });
            }
            var manifest = new Dictionary<string, object>
            {
                ["schema"] = "mattekar.world-set.v1", ["source_identity"] = source, ["set_id"] = new string(idDigit, 64),
                ["runtime_min"] = 1, ["runtime_max"] = 1, ["tiers"] = tiers,
            };
            if (patchedSource is not null)
            {
                manifest["overlay"] = new { base_source_identity = patchedSource, land_records = landRecords };
            }
            return new("world-set", source, Host(JsonSerializer.SerializeToUtf8Bytes(manifest)));
        }
    }

    /// <summary>Install a DAT source's world set into a game folder from a real release host, with Setup's own
    /// client: for proving a change to world set downloads against a local signed catalog.</summary>
    private static async Task<int> InstallWorldSetForReal(string baseUrl, string channel, string keyBase64,
        string source, string game)
    {
        Uri releaseBase = new(baseUrl);
        using HttpClient http = ChannelInstaller.CreateHttpClient();
        ChannelInstaller installer = new(http);
        installer.Note += Console.WriteLine;
        installer.Progress += progress => Console.WriteLine($"progress: {progress.Describe()}");
        WorldComponentEntry entry = (await installer.FetchWorldComponentsAsync(releaseBase, channel,
            Convert.FromBase64String(keyBase64), CancellationToken.None))
            .Single(entry => entry.Kind == "world-set" && entry.SourceIdentity == source);
        var clock = System.Diagnostics.Stopwatch.StartNew();
        long pending = await installer.PendingWorldComponentBytesAsync(releaseBase, entry, game, CancellationToken.None);
        Console.WriteLine($"prompt size {pending:N0} bytes, known after {clock.Elapsed.TotalSeconds:N1} s");
        clock.Restart();
        await installer.StageWorldSetAsync(releaseBase, entry, game, null, CancellationToken.None);
        Console.WriteLine($"installed in {clock.Elapsed.TotalSeconds:N1} s");
        return 0;
    }

    private static string WorldSetFile(string game, char idDigit, string file) => Path.Combine(game, "Mattekar", "Content",
        "Mattekar", "Rendition", "WorldSets", new string(idDigit, 64), file.Replace('/', Path.DirectorySeparatorChar));

    private static async Task WorldSetFilesAreBuiltFromInstalledBlocks()
    {
        using TestDirectory game = new();
        WorldSetHost host = new();
        byte[] retailCoverage = BlockFile(true, 1, LandBlocks(1));
        // Blocks 3 and 4 are neighbours and share a request; 9 needs its own. The dressing changes only
        // its recipe, which is in the header.
        byte[] coverage = BlockFile(true, 1, LandBlocks(1, 3, 4, 9));
        byte[] dressing = BlockFile(false, 2, LandBlocks(100));
        WorldComponentEntry retail = host.Set('a', RetailWorld, retailCoverage, BlockFile(false, 1, LandBlocks(100)));
        WorldComponentEntry server = host.Set('b', ServerWorld, coverage, dressing);
        FixtureHandler handler = new(host.Hosted, "/player/");
        using HttpClient http = new(handler);
        ChannelInstaller installer = new(http);
        await installer.StageWorldSetAsync(WorldSetHost.Base, retail, game.Path, null, CancellationToken.None);
        Equal(0L, handler.BoundedRangeBytes, "with nothing installed every file is downloaded whole");

        long pending = await installer.PendingWorldComponentBytesAsync(WorldSetHost.Base, server, game.Path,
            CancellationToken.None);
        handler.BoundedRangeBytes = 0;
        handler.Ranges.Clear();
        List<DownloadProgress> progress = [];
        installer.Progress += progress.Add;
        await installer.StageWorldSetAsync(WorldSetHost.Base, server, game.Path, null, CancellationToken.None);
        SequenceEqual(coverage, File.ReadAllBytes(WorldSetFile(game.Path, 'b', CoverageFile)), "the coverage file is exact");
        SequenceEqual(dressing, File.ReadAllBytes(WorldSetFile(game.Path, 'b', DressingFile)), "the dressing file is exact");
        SequenceEqual(retailCoverage, File.ReadAllBytes(WorldSetFile(game.Path, 'a', CoverageFile)),
            "the installed set is untouched");
        Equal(3, handler.Ranges.Count(range => range.Sha == PlayerRelease.Sha256Hex(coverage)),
            "the block list, the two neighbours and the single block are one request each");
        Equal(1, handler.Ranges.Count(range => range.Sha == PlayerRelease.Sha256Hex(dressing)),
            "a changed recipe costs only the block list");
        Equal(handler.BoundedRangeBytes, pending, "the prompt's size is what the update downloads");
        True(pending < coverage.Length / 2, "far less than the whole files");
        True(progress.All(report => report.Download == pending), "the progress counts to the prompt's size");
        Equal(pending, progress[^1].Received, "and ends there");
        Equal(progress[^1].Total, progress[^1].Done, "with every file done");
        Equal("62 of 104 MB (391 of 456 files)", new DownloadProgress(820L << 20, 1312L << 20, "391 of 456 files",
            62L << 20, 108_974_701).Describe(), "the text shows the download, not the files' size");
        Equal("456 of 456 files", new DownloadProgress(5, 5, "456 of 456 files", 0, 0).Describe(), "no size when nothing is fetched");
        Equal("1 of 3 MB (8 of 9 files)", new DownloadProgress((2 << 20) - 1, 3 << 20, "8 of 9 files").Describe(),
            "a release counts its files, and a megabyte once it is whole");
    }

    private static async Task WorldSetBlockProblemsFetchTheWholeFile()
    {
        byte[] retailCoverage = BlockFile(true, 1, LandBlocks(1));
        byte[] coverage = BlockFile(true, 1, LandBlocks(1, 3, 4, 9));
        byte[] dressing = BlockFile(false, 1, LandBlocks(100));
        byte[] unknown = (byte[])coverage.Clone();
        unknown[4] = 9;   // a later format version

        async Task Check(string problem, byte[] published, int wholeDownloads, bool ignoreRange = false,
            string? fault = null, Action<string>? damage = null, int? listRequests = null)
        {
            using TestDirectory game = new();
            WorldSetHost host = new();
            FixtureHandler handler = new(host.Hosted, "/player/") { IgnoreRange = ignoreRange, BoundedRangeFault = fault };
            using HttpClient http = new(handler);
            ChannelInstaller installer = new(http);
            await installer.StageWorldSetAsync(WorldSetHost.Base, host.Set('a', RetailWorld, retailCoverage, dressing),
                game.Path, null, CancellationToken.None);
            damage?.Invoke(WorldSetFile(game.Path, 'a', CoverageFile));
            handler.Ranges.Clear();
            await installer.StageWorldSetAsync(WorldSetHost.Base, host.Set('b', ServerWorld, published, dressing),
                game.Path, null, CancellationToken.None);
            SequenceEqual(published, File.ReadAllBytes(WorldSetFile(game.Path, 'b', CoverageFile)), $"{problem}: the file is exact");
            Equal(wholeDownloads, handler.Ranges.Count(range =>
                range.Sha == PlayerRelease.Sha256Hex(published) && range.From is null), $"{problem}: whole downloads");
            int listed = handler.Ranges.Count(range => range.Sha == PlayerRelease.Sha256Hex(published) && range.From == 0);
            Equal(listRequests ?? listed, listed, $"{problem}: block list requests");
            False(Directory.EnumerateFiles(game.Path, "*.partial", SearchOption.AllDirectories).Any(),
                $"{problem}: no partial file left");
        }

        await Check("no problem", coverage, 0);
        await Check("a host that ignores ranges", coverage, 1, ignoreRange: true);
        await Check("damaged ranges", coverage, 1, fault: "flip");
        await Check("a wrong range", coverage, 1, fault: "short");
        await Check("failing ranges", coverage, 1, fault: "fail");
        // Sizing the download found it unusable, so installing does not ask again.
        await Check("a list from a later format", unknown, 1, listRequests: 1);
        await Check("a mostly new file", BlockFile(true, 1, LandBlocks(1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9)), 1);
        await Check("an unreadable installed list", coverage, 1, damage: path => File.WriteAllBytes(path, [1, 2, 3]));
        await Check("a damaged installed block", coverage, 1, damage: path =>
        {
            byte[] bytes = File.ReadAllBytes(path);
            bytes[^1] ^= 0xff;
            File.WriteAllBytes(path, bytes);
        });
    }

    private static async Task InterruptedWorldSetUpdateResumes()
    {
        using TestDirectory game = new();
        WorldSetHost host = new();
        byte[] coverage = BlockFile(true, 1, LandBlocks(1, 3));
        byte[] dressing = BlockFile(false, 1, LandBlocks(100, 5));
        FixtureHandler handler = new(host.Hosted, "/player/");
        using HttpClient http = new(handler);
        ChannelInstaller installer = new(http);
        await installer.StageWorldSetAsync(WorldSetHost.Base, host.Set('a', RetailWorld, BlockFile(true, 1, LandBlocks(1)),
            BlockFile(false, 1, LandBlocks(100))), game.Path, null, CancellationToken.None);
        WorldComponentEntry server = host.Set('b', ServerWorld, coverage, dressing);

        using HttpClient broken = new(new FixtureHandler(host.Hosted, "/player/")
            { FailObject = PlayerRelease.Sha256Hex(dressing) });
        await ThrowsAsync<IOException>(() => new ChannelInstaller(broken).StageWorldSetAsync(WorldSetHost.Base, server,
            game.Path, null, CancellationToken.None));
        Equal(null, ChannelInstaller.ReadActiveWorldComponentDigest(game.Path, server), "an incomplete set is not active");
        // The failure can stop the pass before the coverage file: put it there as a longer run would have.
        File.WriteAllBytes(WorldSetFile(game.Path, 'b', CoverageFile), coverage);

        handler.Ranges.Clear();
        await installer.StageWorldSetAsync(WorldSetHost.Base, server, game.Path, null, CancellationToken.None);
        Equal(0, handler.Ranges.Count(range => range.Sha == PlayerRelease.Sha256Hex(coverage)), "a finished file is kept");
        SequenceEqual(dressing, File.ReadAllBytes(WorldSetFile(game.Path, 'b', DressingFile)), "the rest is built");
        Equal(server.ManifestSha256, ChannelInstaller.ReadActiveWorldComponentDigest(game.Path, server), "and the set is active");
    }

    private static async Task UnusedWorldSetsAreRemoved()
    {
        using TestDirectory game = new();
        WorldSetHost host = new();
        byte[] coverage = BlockFile(true, 1, LandBlocks(1));
        byte[] dressing = BlockFile(false, 1, LandBlocks(100));
        using HttpClient http = new(new FixtureHandler(host.Hosted, "/player/"));
        ChannelInstaller installer = new(http);
        foreach (WorldComponentEntry entry in new[]
                 {
                     host.Set('a', RetailWorld, coverage, dressing), host.Set('b', ServerWorld, coverage, dressing),
                     host.Set('c', "2101-1204-994", coverage, dressing), host.Set('d', "2101-1204-994", coverage, dressing),
                 })
        {
            await installer.StageWorldSetAsync(WorldSetHost.Base, entry, game.Path, null, CancellationToken.None);
        }
        bool Present(char id) => File.Exists(WorldSetFile(game.Path, id, CoverageFile));
        // Retail is not among the player's game files here, and still stays: overlay sets are built from it.
        HashSet<string> inUse = ["2101-1204-994"];

        string gameLock = Path.Combine(game.Path, "install.lock");
        using (new FileStream(gameLock, FileMode.Create, FileAccess.ReadWrite, FileShare.None))
        {
            ChannelInstaller.RemoveUnusedWorldSets(game.Path, inUse);
            True(Present('b') && Present('c'), "nothing is removed while the game runs");
        }
        ChannelInstaller.RemoveUnusedWorldSets(game.Path, inUse);
        False(Present('b'), "the set of a source no game files use is removed");
        False(Present('c'), "a replaced generation is removed");
        True(Present('d'), "the set in use stays");
        True(Present('a'), "retail's set stays");
        SequenceEqual(coverage, File.ReadAllBytes(WorldSetFile(game.Path, 'a', CoverageFile)),
            "a file the removed sets shared stays whole");
    }

    /// <summary>A server updated and its new set is not published yet: the game falls back to the older one.</summary>
    private static async Task OlderServerSetStaysUntilTheNewOneIsInstalled()
    {
        using TestDirectory game = new();
        using TestDirectory nextGame = new();
        WorldSetHost host = new();
        byte[] coverage = BlockFile(true, 1, LandBlocks(1));
        byte[] dressing = BlockFile(false, 1, LandBlocks(100));
        const string Updated = "2101-1204-994";
        WorldComponentEntry older = host.Set('b', ServerWorld, coverage, dressing, RetailWorld);
        WorldComponentEntry custom = host.Set('c', "5000-5000-994", coverage, dressing);
        WorldComponentEntry newer = host.Set('d', Updated, coverage, dressing, RetailWorld);
        WorldComponentEntry overOther = host.Set('e', Updated, coverage, dressing, "5000-5000-994");
        using HttpClient http = new(new FixtureHandler(host.Hosted, "/player/"));
        ChannelInstaller installer = new(http);
        foreach (WorldComponentEntry entry in new[] { older, custom })
        {
            await installer.StageWorldSetAsync(WorldSetHost.Base, entry, game.Path, null, CancellationToken.None);
        }
        HashSet<string> inUse = [Updated];
        ChannelInstaller.RemoveUnusedWorldSets(game.Path, inUse);
        True(File.Exists(WorldSetFile(game.Path, 'b', CoverageFile)), "the older set stays while the updated server has none");
        False(File.Exists(WorldSetFile(game.Path, 'c', CoverageFile)), "an unused DAT folder's own set does not");

        False(await installer.RetainWorldSetAsync(WorldSetHost.Base, Updated, nextGame.Path, game.Path, CancellationToken.None),
            "the updated server still has no set of its own in the next version");
        True(File.Exists(WorldSetFile(nextGame.Path, 'b', CoverageFile)), "the older set comes along to it");

        WorldComponentEntry damaged = host.Set('f', Updated, coverage, dressing, RetailWorld, "TUtPUAEAAAAB");
        foreach ((WorldComponentEntry refused, string why) in new[] { (overOther, "over other DATs"), (damaged, "with a damaged record list") })
        {
            using TestDirectory laterGame = new();
            await installer.StageWorldSetAsync(WorldSetHost.Base, refused, laterGame.Path, nextGame.Path, CancellationToken.None);
            ChannelInstaller.RemoveUnusedWorldSets(laterGame.Path, inUse);
            True(File.Exists(WorldSetFile(laterGame.Path, 'b', CoverageFile)),
                $"the older set comes along and stays beside a new one {why}, which the game refuses");
        }

        await installer.StageWorldSetAsync(WorldSetHost.Base, newer, nextGame.Path, null, CancellationToken.None);
        string manifest = WorldSetFile(nextGame.Path, 'd', WorldSetManifest.FileName);
        byte[] bytes = File.ReadAllBytes(manifest);
        File.WriteAllText(manifest, "{}");
        ChannelInstaller.RemoveUnusedWorldSets(nextGame.Path, inUse);
        True(File.Exists(WorldSetFile(nextGame.Path, 'b', CoverageFile)), "the older set stays beside a damaged new one");
        File.WriteAllBytes(manifest, bytes);
        ChannelInstaller.RemoveUnusedWorldSets(nextGame.Path, inUse);
        False(File.Exists(WorldSetFile(nextGame.Path, 'b', CoverageFile)), "the older set goes once the new one is installed");
        True(File.Exists(WorldSetFile(nextGame.Path, 'd', CoverageFile)), "which stays");
    }
}
