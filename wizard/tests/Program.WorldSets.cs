using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using ACSetupWizard;

internal static partial class Program
{
    private static async Task WorldSetActivationReusesVerifiedFiles()
    {
        using TestDirectory root = new();
        const string schema = "mattekar.world-components.v1";
        const string source = "2072-1500-994";
        const string prefix = "world-components/";
        Uri baseUri = new(FixtureUrl);
        using ECDsa key = ECDsa.Create(ECCurve.NamedCurves.nistP256);
        SyntheticRelease release = new(new Dictionary<string, byte[]> { ["setup/Mattekar.exe"] = [1] },
                                       channel: "test", signingKey: key);
        Dictionary<string, byte[]> hosted = release.Hosted;
        FixtureHandler handler = new(hosted, "/player/");
        using HttpClient http = new(handler);
        byte[] publicKey = release.PublicKey;
        ChannelInstaller installer = new(http);
        string versionDirectory = PlayerLayout.VersionDirectory(root.Path, release.Version);
        string firstGame = Path.Combine(versionDirectory, "game");
        string secondGame = Path.Combine(root.Path, "second", "game");
        Directory.CreateDirectory(firstGame);
        Directory.CreateDirectory(secondGame);
        PlayerLayout.RecordChannel(root.Path, baseUri, "test", publicKey, root.Path);
        PlayerLayout.WriteCurrent(root.Path, "test", release.Version);

        Task<UpdateCheckResult> Check(string iterations = source, HttpClient? client = null,
            TimeSpan? budget = null, bool stallSource = false) => UpdateCheck.CheckAsync(root.Path, client ?? http,
                budget ?? UpdateCheck.Budget, CancellationToken.None, async (tools, dat, overlay, ct) =>
                {
                    Equal(Path.Combine(versionDirectory, "tools"), tools, "check uses the installed version's datpipe");
                    Equal(root.Path, dat, "check observes the recorded DAT directory");
                    if (stallSource)
                    {
                        await Task.Delay(Timeout.InfiniteTimeSpan, ct);
                    }
                    return iterations;
                });

        string HostObject(byte[] bytes)
        {
            string hash = PlayerRelease.Sha256Hex(bytes);
            hosted[$"{prefix}objects/{hash}"] = bytes;
            return hash;
        }

        WorldComponentEntry HostSet(char idDigit, string coverage, string iterations = source)
        {
            var tiers = new Dictionary<string, object>(StringComparer.Ordinal);
            foreach (string tier in new[] { "BiomeCoverage", "BiomeFamilyDressing", "BiomeGroundFields", "BiomeTownWear" })
            {
                byte[] content = Encoding.ASCII.GetBytes(tier == "BiomeCoverage" ? coverage : tier);
                tiers.Add(tier, new
                {
                    directory = tier,
                    entries = new[] { new { name = "chunk.bin", bytes = content.Length, sha256 = HostObject(content) } },
                });
            }
            string manifest = HostObject(JsonSerializer.SerializeToUtf8Bytes(new
            {
                schema = "mattekar.world-set.v1", source_identity = iterations, set_id = new string(idDigit, 64),
                runtime_min = 1, runtime_max = 1, tiers,
            }));
            string pointer = JsonSerializer.Serialize(new
            {
                schema, channel = "test", entries = new[]
                {
                    new { kind = "world-set", source_identity = iterations, manifest_sha256 = manifest },
                },
            });
            hosted[$"{prefix}channels/test.json"] = JsonSerializer.SerializeToUtf8Bytes(new
            {
                schema, pointer, key_id = PlayerRelease.KeyId(publicKey),
                signature = Convert.ToBase64String(key.SignData(Encoding.ASCII.GetBytes(pointer),
                    HashAlgorithmName.SHA256, DSASignatureFormat.Rfc3279DerSequence)),
            });
            return new WorldComponentEntry("world-set", iterations, manifest);
        }

        WorldComponentEntry first = HostSet('a', "coverage one");
        IReadOnlyList<WorldComponentEntry> catalog = await installer.FetchWorldComponentsAsync(
            baseUri, "test", publicKey, CancellationToken.None);
        Equal(first, catalog.Single(), "signed channel selects the matching world set");
        await installer.StageWorldSetAsync(baseUri, first, firstGame, null, CancellationToken.None);
        Equal(5, handler.ObjectRequests, "initial install fetches the manifest and four tier files");
        Equal(null, (await Check()).ComponentOffer, "the installed world generation is already current");
        handler.ObjectRequests = 0;

        WorldComponentEntry second = HostSet('b', "coverage two");
        UpdateCheckResult checkedUpdate = await Check();
        Equal(null, checkedUpdate.Offer, "a component publish needs no game release offer");
        WorldComponentOffer offered = checkedUpdate.ComponentOffer
            ?? throw new InvalidOperationException("the same-version world update was not offered");
        Equal(second, offered.Candidates.Single().Entries.Single(), "only the changed world generation is offered");
        Equal(release.Version, offered.Version, "the offer targets the installed game version");
        Equal(0, handler.ObjectRequests, "launch discovery does not fetch any component payloads");
        Equal(null, (await Check("2072-1501-994")).ComponentOffer, "a different source gets no offer");
        using (HttpClient offline = new(new FailingHandler()))
        {
            Equal(null, (await Check(client: offline)).ComponentOffer, "offline launch gets no component offer");
        }
        UpdateCheckResult timedOut = await Check(budget: TimeSpan.FromMilliseconds(300), stallSource: true);
        Equal(null, timedOut.ComponentOffer, "source observation shares the launch budget");
        Contains("did not answer", timedOut.Reason, "a slow source observation returns the timeout decision");

        await installer.StageWorldSetAsync(baseUri, second, secondGame, firstGame, CancellationToken.None);
        Equal(2, handler.ObjectRequests, "next generation only transfers its manifest and changed tier file");
        await installer.StageWorldSetAsync(offered.BaseUri, offered.Candidates.Single().Entries.Single(),
            firstGame, null, CancellationToken.None);
        Equal(null, (await Check()).ComponentOffer, "activation clears the same-version offer");
        Equal(release.Version, PlayerLayout.CurrentVersion(root.Path), "world updates preserve the game version");
        string active = Path.Combine(secondGame, "Mattekar", "Content", "Mattekar", "Rendition", "WorldSets",
            $"active-{source}.json");
        string before = File.ReadAllText(active);
        Contains(second.ManifestSha256, before, "new generation is active");

        WorldComponentEntry failed = HostSet('c', "coverage three");
        hosted.Remove($"{prefix}objects/{PlayerRelease.Sha256Hex(Encoding.ASCII.GetBytes("coverage three"))}");
        try
        {
            await installer.StageWorldSetAsync(baseUri, failed, secondGame, firstGame, CancellationToken.None);
            throw new InvalidOperationException("the incomplete world set was activated");
        }
        catch (IOException)
        {
            Equal(before, File.ReadAllText(active), "the previous pointer survives an incomplete download");
        }
        False(await installer.RetainWorldSetAsync(baseUri, "2072-982-994", secondGame, firstGame, CancellationToken.None),
            "a previous install cannot supply a mismatched world");
        WorldComponentEntry retail = HostSet('d', "retail coverage", "2072-982-994");
        await installer.StageWorldSetAsync(baseUri, retail, secondGame, null, CancellationToken.None);
        Equal(before, File.ReadAllText(active), "installing another world retains the first world's active set");
    }
}
