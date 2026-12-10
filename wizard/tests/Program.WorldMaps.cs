using System.Security.Cryptography;
using System.Text.Json;
using ACSetupWizard;

internal static partial class Program
{
    private static async Task ServerMapSelectsAndActivatesOneWorldAsync()
    {
        const string firstSource = "2072-1500-994";
        const string secondSource = "2072-1501-994";
        const string prefix = "world-components/";
        const string schema = "mattekar.world-components.v1";
        var terrain = (Terrain: new string('a', 64), Control: new string('b', 64));
        var otherTerrain = (Terrain: new string('c', 64), Control: terrain.Control);
        using TestDirectory root = new();
        using TestDirectory nextGame = new();
        using ECDsa key = ECDsa.Create(ECCurve.NamedCurves.nistP256);
        SyntheticRelease release = new(new Dictionary<string, byte[]> { ["setup/Mattekar.exe"] = [1] },
                                       channel: "test", signingKey: key);
        Dictionary<string, byte[]> hosted = release.Hosted;
        using HttpClient http = new(new FixtureHandler(hosted, "/player/"));
        byte[] publicKey = release.PublicKey;
        ChannelInstaller installer = new(http);
        Uri releaseBase = new(FixtureUrl);
        RecordingValidator validator = new();
        string game = Path.Combine(PlayerLayout.VersionDirectory(root.Path, release.Version), "game");
        Directory.CreateDirectory(game);
        PlayerLayout.RecordChannel(root.Path, releaseBase, "test", publicKey, root.Path);
        PlayerLayout.WriteCurrent(root.Path, "test", release.Version);

        Task<UpdateCheckResult> CheckAsync() => UpdateCheck.CheckAsync(root.Path, http, UpdateCheck.Budget,
            CancellationToken.None, (_, _, _, _) => Task.FromResult(firstSource));

        object HostFile(byte[] bytes)
        {
            string sha256 = PlayerRelease.Sha256Hex(bytes);
            hosted[$"{prefix}objects/{sha256}"] = bytes;
            return new { bytes = bytes.Length, sha256 };
        }

        WorldComponentEntry HostMap(string source, string terrainSha, byte packByte, bool includePoi = true)
        {
            byte[] pack = [packByte];
            string packHash = PlayerRelease.Sha256Hex(pack);
            string fullSource = new('d', 64);
            byte[] identity = JsonSerializer.SerializeToUtf8Bytes(new
            {
                schema = "mattekar.map-pack-identity.v1",
                pack = new { bytes = pack.Length, sha256 = packHash },
                runtime = new { minimum_map_format = 2, maximum_map_format = 2 },
                source_identity = new { sha256 = fullSource },
            });
            var manifest = new Dictionary<string, object>
            {
                ["schema"] = "mattekar.world-map-component.v1",
                ["source_identity"] = source,
                ["full_source_sha256"] = fullSource,
                ["terrain_sha256"] = terrainSha,
                ["control_sha256"] = terrain.Control,
                ["map_format"] = 2,
                ["pack"] = HostFile(pack),
                ["identity"] = HostFile(identity),
            };
            if (includePoi)
            {
                manifest["poi"] = HostFile("{\"schema\":1,\"records\":[]}"u8.ToArray());
            }
            byte[] bytes = JsonSerializer.SerializeToUtf8Bytes(manifest);
            HostFile(bytes);
            return new WorldComponentEntry("world-map", source, PlayerRelease.Sha256Hex(bytes));
        }

        WorldComponentEntry first = HostMap(firstSource, terrain.Terrain, 1);
        WorldComponentEntry second = HostMap(secondSource, otherTerrain.Terrain, 2, includePoi: false);
        string pointer = JsonSerializer.Serialize(new
        {
            schema, channel = "test",
            entries = new[] { first, second }.Select(entry =>
                new { kind = entry.Kind, source_identity = entry.SourceIdentity, manifest_sha256 = entry.ManifestSha256 }),
        });
        hosted[$"{prefix}channels/test.json"] = JsonSerializer.SerializeToUtf8Bytes(new
        {
            schema, pointer, key_id = PlayerRelease.KeyId(publicKey),
            signature = Convert.ToBase64String(key.SignData(System.Text.Encoding.UTF8.GetBytes(pointer),
                HashAlgorithmName.SHA256, DSASignatureFormat.Rfc3279DerSequence)),
        });
        IReadOnlyList<WorldComponentEntry> catalog = await installer.FetchWorldComponentsAsync(
            releaseBase, "test", publicKey, CancellationToken.None);
        Equal(first, catalog.Single(entry => entry.SourceIdentity == firstSource), "signed map matches its DAT iterations");
        True(catalog.All(entry => entry.SourceIdentity != "2072-1502-994"), "unknown worlds have no match");
        WorldComponentOffer offer = (await CheckAsync()).ComponentOffer
            ?? throw new InvalidOperationException("the signed map pack was not offered at launch");
        Equal(first, offer.Candidates.Single().Entries.Single(), "only the matching server map is offered at launch");
        string firstRoot = ChannelInstaller.WorldMapRoot(game, firstSource);
        string firstPointer = Path.Combine(firstRoot, "active.json");

        await ThrowsAsync<InvalidDataException>(() => installer.StageWorldMapAsync(releaseBase, first,
            game, null, otherTerrain, validator, CancellationToken.None));
        False(File.Exists(firstPointer), "mismatched terrain is refused before activation");
        Equal(0, validator.Calls, "mismatched terrain is refused before structure checks");
        await installer.StageWorldMapAsync(offer.BaseUri, offer.Candidates.Single().Entries.Single(), game, null, terrain,
            validator, CancellationToken.None);
        Contains(first.ManifestSha256, File.ReadAllText(firstPointer), "activation points to the verified generation");
        True(File.Exists(Path.Combine(firstRoot, first.ManifestSha256, WorldMapManifest.PoiName)), "server POI is in the same generation");
        Equal(null, (await CheckAsync()).ComponentOffer, "activated map is not offered again");
        string secondFolder = Path.Combine(root.Path, "custom-dat");
        string local = Path.Combine(game, "Mattekar", "Content", "Mattekar", "Rendition", "Local");
        Directory.CreateDirectory(local);
        File.WriteAllText(Path.Combine(local, "sources.json"), "{\"slots\":[]}");
        PlayerLayout.UpdateSettings settings = PlayerLayout.ReadUpdateSettings(root.Path)!;
        PlayerLayout.WriteUpdateSettings(root.Path, settings with
        {
            DatFolders = [new("retail", "Retail", root.Path), new("custom", "Custom", secondFolder)],
        });
        UpdateCheckResult multi = await UpdateCheck.CheckAsync(root.Path, http, UpdateCheck.Budget, CancellationToken.None,
            (_, dat, _, _) => Task.FromResult(dat == secondFolder ? secondSource : firstSource));
        WorldComponentCandidate extra = multi.ComponentOffer!.Candidates.Single();
        Equal(secondFolder, extra.Input.DatDirectory, "the other configured folder is checked too");
        Equal(second, extra.Entries.Single(), "only the missing custom map is offered");
        await installer.StageWorldMapAsync(releaseBase, extra.Entries.Single(), game, null, otherTerrain,
            validator, CancellationToken.None);
        Contains(first.ManifestSha256, File.ReadAllText(firstPointer), "installing another source preserves the first map");
        string secondRoot = ChannelInstaller.WorldMapRoot(game, secondSource);
        False(File.Exists(Path.Combine(secondRoot, second.ManifestSha256, WorldMapManifest.PoiName)), "server POI is optional");

        WorldComponentEntry failed = HostMap(firstSource, terrain.Terrain, 3);
        hosted.Remove($"{prefix}objects/{PlayerRelease.Sha256Hex(new byte[] { 3 })}");
        await ThrowsAsync<IOException>(() => installer.StageWorldMapAsync(releaseBase, failed,
            game, null, terrain, validator, CancellationToken.None));
        Contains(first.ManifestSha256, File.ReadAllText(firstPointer), "an incomplete update retains its previous generation");
        True(await installer.RetainWorldMapAsync(releaseBase, nextGame.Path, game, firstSource,
            () => Task.FromResult(terrain), validator, CancellationToken.None), "a Base update keeps the matching map");
        string nextPointer = Path.Combine(ChannelInstaller.WorldMapRoot(nextGame.Path, firstSource), "active.json");
        Contains(first.ManifestSha256, File.ReadAllText(nextPointer), "retention publishes the previous verified map");
        False(await installer.RetainWorldMapAsync(releaseBase, nextGame.Path, game, firstSource,
            () => Task.FromResult(otherTerrain), validator, CancellationToken.None),
            "neither version has a map for the other terrain at the same iterations");
        Contains(first.ManifestSha256, File.ReadAllText(nextPointer), "the map for the first folder remains active");

        string firstPoi = Path.Combine(firstRoot, first.ManifestSha256, WorldMapManifest.PoiName);
        File.Delete(firstPoi);
        False(await installer.RetainWorldMapAsync(releaseBase, game, null, firstSource,
            () => Task.FromResult(terrain), validator, CancellationToken.None), "a generation missing its POI cannot be retained");
        Equal("{}", File.ReadAllText(firstPointer), "a damaged generation is no longer active");
        True(await installer.RetainWorldMapAsync(releaseBase, game, nextGame.Path, firstSource,
            () => Task.FromResult(terrain), validator, CancellationToken.None), "a complete previous copy can restore the map");
        True(File.Exists(firstPoi), "restoring the map restores its matching POI");
    }
}
