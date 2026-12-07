using System.Collections.Concurrent;
using System.Diagnostics;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using ACSetupWizard;

internal static partial class Program
{
    private static Task ReleaseMapSourcePrecedence()
    {
        const string releaseSource =
            "https://maps.example.test/map-artifact-manifest.json";
        using TestDirectory empty = new();
        StartOptions fallback = new();
        True(MapArtifactSelector.CanUseReleaseManifestFallback(fallback, empty.Path),
            "empty packaged layout accepts the release map");
        True(MapArtifactSelector.ApplyReleaseManifestFallback(
            fallback, empty.Path, releaseSource), "release map applies");
        Equal(releaseSource, fallback.MapManifestPathOrUrl, "release map source");

        StartOptions explicitSource = new() { MapManifestPathOrUrl = "explicit.json" };
        False(MapArtifactSelector.ApplyReleaseManifestFallback(
            explicitSource, empty.Path, releaseSource), "explicit source wins");
        Equal("explicit.json", explicitSource.MapManifestPathOrUrl, "explicit source retained");

        using TestDirectory catalog = new();
        File.WriteAllText(System.IO.Path.Combine(
            catalog.Path, MapArtifactSelector.CatalogFileName), "{}");
        False(MapArtifactSelector.ApplyReleaseManifestFallback(
            new StartOptions(), catalog.Path, releaseSource), "packaged catalog wins");

        using TestDirectory manifest = new();
        File.WriteAllText(System.IO.Path.Combine(
            manifest.Path, MapArtifactDownloader.OfflineManifestFileName), "{}");
        False(MapArtifactSelector.ApplyReleaseManifestFallback(
            new StartOptions(), manifest.Path, releaseSource), "packaged manifest wins");
        return Task.CompletedTask;
    }

    private static async Task StrongEtagResumeAsync()
    {
        byte[] pack = PatternBytes(8192, 17);
        byte[] identity = IdentityBytes(pack);
        const int split = 2300;
        await using ScriptedHttpServer server = new(
        [
            async (request, stream) =>
            {
                Equal(null, request.Header("Range"), "initial request must not carry Range");
                await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-v1\"");
                await stream.WriteAsync(pack.AsMemory(0, split));
            },
            async (request, stream) =>
            {
                Equal($"bytes={split}-", request.Header("Range"), "resume range");
                Equal("\"pack-v1\"", request.Header("If-Range"), "resume validator");
                await WriteHeadersAsync(stream, "206 Partial Content", pack.Length - split,
                    "\"pack-v1\"", $"bytes {split}-{pack.Length - 1}/{pack.Length}");
                await stream.WriteAsync(pack.AsMemory(split));
            },
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", identity.Length, "\"identity-v1\"");
                await stream.WriteAsync(identity);
            },
        ]);

        using TestDirectory install = new();
        MapArtifactManifest manifest = Manifest(server.BaseUrl, pack, identity);
        RecordingValidator validator = new();
        using HttpClient http = new() { Timeout = TimeSpan.FromSeconds(10) };
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        MapArtifactStage stage = await downloader.StageDownloadAsync(
            manifest, install.Path, validator, CancellationToken.None);
        await server.Completion;

        SequenceEqual(pack, await File.ReadAllBytesAsync(stage.PackPath), "resumed pack");
        SequenceEqual(identity, await File.ReadAllBytesAsync(stage.IdentityPath), "identity");
        Equal(1, validator.Calls, "validator call count");
    }

    private static async Task ChangedEtagRestartsAsync()
    {
        byte[] pack = PatternBytes(3 * 1024 * 1024, 41);
        byte[] identity = IdentityBytes(pack);
        const int split = 1536 * 1024;
        TaskCompletionSource sentPartial = NewSignal();
        TaskCompletionSource releaseServer = NewSignal();
        await using ScriptedHttpServer server = new(
        [
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-old\"");
                await stream.WriteAsync(pack.AsMemory(0, split));
                await stream.FlushAsync();
                sentPartial.SetResult();
                await releaseServer.Task;
            },
            async (request, stream) =>
            {
                True(request.Header("Range")?.StartsWith("bytes=", StringComparison.Ordinal) == true,
                    "changed ETag request must carry a range");
                Equal("\"pack-old\"", request.Header("If-Range"), "changed ETag If-Range");
                await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-new\"");
                await stream.WriteAsync(pack);
            },
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", identity.Length, "\"identity-v1\"");
                await stream.WriteAsync(identity);
            },
        ]);

        using TestDirectory install = new();
        MapArtifactManifest manifest = Manifest(server.BaseUrl, pack, identity);
        RecordingValidator validator = new();
        using HttpClient http = new() { Timeout = TimeSpan.FromSeconds(10) };
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        using CancellationTokenSource cancellation = new();
        Task<MapArtifactStage> first = downloader.StageDownloadAsync(
            manifest, install.Path, validator, cancellation.Token);
        await sentPartial.Task;
        await Task.Delay(100);
        cancellation.Cancel();
        await ThrowsAsync<OperationCanceledException>(async () => await first);
        releaseServer.SetResult();

        MapArtifactStage stage = await downloader.StageDownloadAsync(
            manifest, install.Path, validator, CancellationToken.None);
        await server.Completion;
        SequenceEqual(pack, await File.ReadAllBytesAsync(stage.PackPath), "restarted pack");
        Equal(1, validator.Calls, "validator call count after cancellation");
    }

    private static async Task RangeRefusalRestartsAsync()
    {
        byte[] pack = PatternBytes(3 * 1024 * 1024, 53);
        byte[] identity = IdentityBytes(pack);
        const int split = 1536 * 1024;
        TaskCompletionSource sentPartial = NewSignal();
        TaskCompletionSource releaseServer = NewSignal();
        await using ScriptedHttpServer server = new(
        [
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-v1\"");
                await stream.WriteAsync(pack.AsMemory(0, split));
                await stream.FlushAsync();
                sentPartial.SetResult();
                await releaseServer.Task;
            },
            async (request, stream) =>
            {
                True(request.Header("Range")?.StartsWith("bytes=", StringComparison.Ordinal) == true,
                    "refused request must carry a range");
                Equal("\"pack-v1\"", request.Header("If-Range"), "refused range validator");
                await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-v1\"");
                await stream.WriteAsync(pack);
            },
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", identity.Length, "\"identity-v1\"");
                await stream.WriteAsync(identity);
            },
        ]);

        using TestDirectory install = new();
        MapArtifactManifest manifest = Manifest(server.BaseUrl, pack, identity);
        RecordingValidator validator = new();
        using HttpClient http = new() { Timeout = TimeSpan.FromSeconds(10) };
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        using CancellationTokenSource cancellation = new();
        Task<MapArtifactStage> first = downloader.StageDownloadAsync(
            manifest, install.Path, validator, cancellation.Token);
        await sentPartial.Task;
        await Task.Delay(100);
        cancellation.Cancel();
        await ThrowsAsync<OperationCanceledException>(async () => await first);
        releaseServer.SetResult();

        MapArtifactStage stage = await downloader.StageDownloadAsync(
            manifest, install.Path, validator, CancellationToken.None);
        await server.Completion;
        SequenceEqual(pack, await File.ReadAllBytesAsync(stage.PackPath), "range-refused pack");
    }

    private static async Task RangeNotSatisfiableRestartsAsync()
    {
        byte[] pack = PatternBytes(3 * 1024 * 1024, 127);
        byte[] identity = IdentityBytes(pack);
        const int split = 1536 * 1024;
        TaskCompletionSource sentPartial = NewSignal();
        TaskCompletionSource releaseServer = NewSignal();
        await using ScriptedHttpServer server = new(
        [
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-v1\"");
                await stream.WriteAsync(pack.AsMemory(0, split));
                await stream.FlushAsync();
                sentPartial.SetResult();
                await releaseServer.Task;
            },
            async (request, stream) =>
            {
                True(request.Header("Range")?.StartsWith("bytes=", StringComparison.Ordinal) == true,
                    "416 request must carry a range");
                await WriteHeadersAsync(stream, "416 Range Not Satisfiable", 0, "\"pack-v1\"");
            },
            async (request, stream) =>
            {
                Equal(null, request.Header("Range"), "restart after 416 must be a full request");
                await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-v1\"");
                await stream.WriteAsync(pack);
            },
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", identity.Length, "\"identity-v1\"");
                await stream.WriteAsync(identity);
            },
        ]);

        using TestDirectory install = new();
        MapArtifactManifest manifest = Manifest(server.BaseUrl, pack, identity);
        RecordingValidator validator = new();
        using HttpClient http = new() { Timeout = TimeSpan.FromSeconds(10) };
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        using CancellationTokenSource cancellation = new();
        Task<MapArtifactStage> first = downloader.StageDownloadAsync(
            manifest, install.Path, validator, cancellation.Token);
        await sentPartial.Task;
        await Task.Delay(100);
        cancellation.Cancel();
        await ThrowsAsync<OperationCanceledException>(async () => await first);
        releaseServer.SetResult();

        MapArtifactStage stage = await downloader.StageDownloadAsync(
            manifest, install.Path, validator, CancellationToken.None);
        await server.Completion;
        SequenceEqual(pack, await File.ReadAllBytesAsync(stage.PackPath), "416-restarted pack");
    }

    private static async Task InvalidPartialResponseIsRejectedAsync()
    {
        byte[] pack = PatternBytes(8192, 149);
        byte[] identity = IdentityBytes(pack);
        const int split = 2100;
        await using ScriptedHttpServer server = new(
        [
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", pack.Length, "\"pack-v1\"");
                await stream.WriteAsync(pack.AsMemory(0, split));
            },
            async (request, stream) =>
            {
                Equal($"bytes={split}-", request.Header("Range"), "invalid 206 request range");
                await WriteHeadersAsync(stream, "206 Partial Content", pack.Length - split,
                    "\"pack-v1\"", $"bytes {split + 1}-{pack.Length - 1}/{pack.Length}");
                await stream.WriteAsync(pack.AsMemory(split));
            },
        ]);

        using TestDirectory install = new();
        MapArtifactManifest manifest = Manifest(server.BaseUrl, pack, identity);
        using HttpClient http = new() { Timeout = TimeSpan.FromSeconds(10) };
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        await ThrowsAsync<InvalidDataException>(() => downloader.StageDownloadAsync(
            manifest, install.Path, new RecordingValidator(), CancellationToken.None));
        await server.Completion;
        False(Directory.Exists(ReadyPath(install.Path, manifest)),
            "invalid 206 response must not become ready");
    }

    private static async Task HashMismatchPreservesActiveAsync()
    {
        byte[] expectedPack = PatternBytes(3072, 61);
        byte[] corruptPack = (byte[])expectedPack.Clone();
        corruptPack[100] ^= 0x7f;
        byte[] identity = IdentityBytes(expectedPack);
        await using ScriptedHttpServer server = new(
        [
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", corruptPack.Length, "\"pack-bad\"");
                await stream.WriteAsync(corruptPack);
            },
        ]);

        using TestDirectory install = new();
        string activePack = MapArtifactDownloader.ActivePackPath(install.Path);
        string activeIdentity = MapArtifactDownloader.ActiveIdentityPath(install.Path);
        Directory.CreateDirectory(System.IO.Path.GetDirectoryName(activePack)!);
        byte[] activePackBytes = PatternBytes(71, 73);
        byte[] activeIdentityBytes = PatternBytes(79, 79);
        await File.WriteAllBytesAsync(activePack, activePackBytes);
        await File.WriteAllBytesAsync(activeIdentity, activeIdentityBytes);

        MapArtifactManifest manifest = Manifest(server.BaseUrl, expectedPack, identity);
        using HttpClient http = new() { Timeout = Timeout.InfiniteTimeSpan };
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        await ThrowsAsync<InvalidDataException>(() => downloader.StageDownloadAsync(
            manifest, install.Path, new RecordingValidator(), CancellationToken.None));
        await server.Completion;

        SequenceEqual(activePackBytes, await File.ReadAllBytesAsync(activePack), "active pack");
        SequenceEqual(activeIdentityBytes, await File.ReadAllBytesAsync(activeIdentity), "active identity");
        False(Directory.Exists(ReadyPath(install.Path, manifest)), "bad download must not become ready");
    }

    private static async Task OfflineImportSharesValidationAsync()
    {
        byte[] pack = PatternBytes(6144, 83);
        byte[] identity = IdentityBytes(pack);
        using TestDirectory install = new();
        using TestDirectory import = new();
        MapArtifactManifest manifest = Manifest("http://127.0.0.1:1/", pack, identity);
        int split = pack.Length / 2;
        manifest.Pack.Volumes =
        [
            Volume(manifest.Pack.Volumes[0].Url, pack[..split]),
            Volume(manifest.Pack.Volumes[0].Url + ".1", pack[split..]),
        ];
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(import.Path, MapArtifactDownloader.OfflineVolumeFileName("pack", 0)),
            pack[..split]);
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(import.Path, MapArtifactDownloader.OfflineVolumeFileName("pack", 1)),
            pack[split..]);
        await File.WriteAllBytesAsync(
            System.IO.Path.Combine(import.Path, MapArtifactDownloader.OfflineVolumeFileName("identity", 0)),
            identity);

        string activePack = MapArtifactDownloader.ActivePackPath(install.Path);
        Directory.CreateDirectory(System.IO.Path.GetDirectoryName(activePack)!);
        byte[] active = PatternBytes(37, 97);
        await File.WriteAllBytesAsync(activePack, active);

        using HttpClient http = new();
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        string selectedSourceIdentity = manifest.SourceIdentitySha256;
        manifest.SourceIdentitySha256 = Sha256(PatternBytes(64, 131));
        RecordingValidator bindingValidator = new();
        await ThrowsAsync<InvalidDataException>(() => downloader.StageOfflineImportAsync(
            manifest, import.Path, install.Path, bindingValidator, CancellationToken.None));
        Equal(0, bindingValidator.Calls, "source mismatch must fail before the deep validator");
        False(Directory.Exists(ReadyPath(install.Path, manifest)),
            "source-mismatched import must not become ready");
        manifest.SourceIdentitySha256 = selectedSourceIdentity;

        RecordingValidator rejecting = new((_, _) =>
            throw new InvalidDataException("synthetic structural rejection"));
        await ThrowsAsync<InvalidDataException>(() => downloader.StageOfflineImportAsync(
            manifest, import.Path, install.Path, rejecting, CancellationToken.None));
        False(Directory.Exists(ReadyPath(install.Path, manifest)), "rejected import must not become ready");
        SequenceEqual(active, await File.ReadAllBytesAsync(activePack), "active pair after rejected import");

        RecordingValidator accepting = new();
        MapArtifactStage stage = await downloader.StageOfflineImportAsync(
            manifest, import.Path, install.Path, accepting, CancellationToken.None);
        SequenceEqual(pack, await File.ReadAllBytesAsync(stage.PackPath), "offline pack");
        SequenceEqual(identity, await File.ReadAllBytesAsync(stage.IdentityPath), "offline identity");
        Equal(1, rejecting.Calls, "rejecting validator calls");
        Equal(1, accepting.Calls, "accepting validator calls");

        MapArtifactDownloader noSpaceDownloader = new(http, _ => 0);
        RecordingValidator transientValidator = new((_, _) =>
            throw new IOException("synthetic transient validator failure"));
        await ThrowsAsync<IOException>(() => noSpaceDownloader.StageOfflineImportAsync(
            manifest, import.Path, install.Path, transientValidator, CancellationToken.None));
        True(Directory.Exists(ReadyPath(install.Path, manifest)),
            "transient validator failure must retain the ready pair");

        RecordingValidator reuseValidator = new();
        MapArtifactStage reused = await noSpaceDownloader.StageOfflineImportAsync(
            manifest, import.Path, install.Path, reuseValidator, CancellationToken.None);
        Equal(stage.PackPath, reused.PackPath, "ready pair reuse path");
        Equal(1, reuseValidator.Calls, "ready pair reuse validator calls");

        Directory.Delete(ReadyPath(install.Path, manifest), recursive: true);
        long assemblyBytes = manifest.Pack.Bytes + manifest.Identity.Bytes;
        MapArtifactDownloader cachedVolumeDownloader = new(http, _ => assemblyBytes);
        MapArtifactStage rebuilt = await cachedVolumeDownloader.StageOfflineImportAsync(
            manifest, import.Path, install.Path, new RecordingValidator(),
            CancellationToken.None);
        SequenceEqual(pack, await File.ReadAllBytesAsync(rebuilt.PackPath),
            "cached-volume rebuilt pack");
    }

    private static async Task BoundsFailBeforeTransferAsync()
    {
        byte[] pack = PatternBytes(128, 101);
        byte[] identity = IdentityBytes(pack);
        MapArtifactManifest manifest = Manifest("http://127.0.0.1:1/", pack, identity);
        manifest.MaximumMapFormat = MapArtifactDownloader.MaximumCompiledMapFormat + 1;
        Throws<InvalidDataException>(() => MapArtifactDownloader.ValidateManifest(manifest));

        manifest.MaximumMapFormat = MapArtifactDownloader.MaximumCompiledMapFormat;
        using TestDirectory install = new();
        using HttpClient http = new();
        MapArtifactDownloader downloader = new(http, _ => 1);
        await ThrowsAsync<IOException>(() => downloader.StageDownloadAsync(
            manifest, install.Path, new RecordingValidator(), CancellationToken.None));
    }

    private static async Task ManifestLoadingIsBoundedAsync()
    {
        byte[] pack = PatternBytes(128, 109);
        byte[] identity = IdentityBytes(pack);
        MapArtifactManifest manifest = Manifest("http://127.0.0.1:1/", pack, identity);
        byte[] validJson = JsonSerializer.SerializeToUtf8Bytes(manifest);
        string validText = Encoding.UTF8.GetString(validJson);
        byte[] unknownJson = Encoding.UTF8.GetBytes(validText[..^1] + ",\"unexpected\":true}");
        await using ScriptedHttpServer server = new(
        [
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", validJson.Length, "\"manifest-v1\"");
                await stream.WriteAsync(validJson);
            },
            async (_, stream) =>
            {
                await WriteHeadersAsync(stream, "200 OK", unknownJson.Length, "\"manifest-v1\"");
                await stream.WriteAsync(unknownJson);
            },
        ]);
        using HttpClient http = new() { Timeout = TimeSpan.FromSeconds(10) };
        MapArtifactManifest loaded = await MapArtifactDownloader.LoadManifestAsync(
            server.BaseUrl + "valid", http, CancellationToken.None);
        Equal(manifest.Pack.Sha256, loaded.Pack.Sha256, "loaded manifest pack hash");
        await ThrowsAsync<InvalidDataException>(() => MapArtifactDownloader.LoadManifestAsync(
            server.BaseUrl + "unknown", http, CancellationToken.None));
        await server.Completion;

        using TestDirectory files = new();
        string oversized = System.IO.Path.Combine(files.Path, "oversized.json");
        await File.WriteAllBytesAsync(
            oversized, new byte[MapArtifactDownloader.MaximumManifestBytes + 1]);
        await ThrowsAsync<InvalidDataException>(() => MapArtifactDownloader.LoadManifestAsync(
            oversized, http, CancellationToken.None));

        string nullFields = "{\"schema\":\"mattekar.map-artifact-manifest.v1\","
            + "\"assetId\":\"world-map\",\"sourceIdentitySha256\":null,"
            + $"\"minimumMapFormat\":{MapArtifactDownloader.MinimumCompiledMapFormat},\"maximumMapFormat\":{MapArtifactDownloader.MaximumCompiledMapFormat},"
            + "\"pack\":null,\"identity\":null}";
        string nullPath = System.IO.Path.Combine(files.Path, "null-fields.json");
        await File.WriteAllTextAsync(nullPath, nullFields, Encoding.ASCII);
        await ThrowsAsync<InvalidDataException>(() => MapArtifactDownloader.LoadManifestAsync(
            nullPath, http, CancellationToken.None));

        using HttpClient redirected = new(new RedirectedResponseHandler(validJson));
        await ThrowsAsync<InvalidDataException>(() => MapArtifactDownloader.LoadManifestAsync(
            "https://example.invalid/map-manifest.json", redirected, CancellationToken.None));
    }

    private static async Task StagingReparsePointIsRejectedAsync()
    {
        byte[] pack = PatternBytes(128, 137);
        byte[] identity = IdentityBytes(pack);
        MapArtifactManifest manifest = Manifest("http://127.0.0.1:1/", pack, identity);
        using TestDirectory install = new();
        using TestDirectory import = new();
        string stagingRoot = System.IO.Path.Combine(
            install.Path, MapArtifactDownloader.MapRootDirectoryName,
            MapArtifactDownloader.StagingDirectoryName, manifest.Pack.Sha256);
        string activeRoot = System.IO.Path.Combine(
            install.Path, MapArtifactDownloader.MapRootDirectoryName,
            MapArtifactDownloader.ActiveDirectoryName);
        Directory.CreateDirectory(stagingRoot);
        Directory.CreateDirectory(activeRoot);
        string volumeRoot = System.IO.Path.Combine(stagingRoot, "volumes");
        try
        {
            Directory.CreateSymbolicLink(volumeRoot, activeRoot);
        }
        catch (IOException)
        {
            ProcessStartInfo start = new()
            {
                FileName = "cmd.exe",
                UseShellExecute = false,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
                CreateNoWindow = true,
            };
            start.ArgumentList.Add("/d");
            start.ArgumentList.Add("/c");
            start.ArgumentList.Add("mklink");
            start.ArgumentList.Add("/J");
            start.ArgumentList.Add(volumeRoot);
            start.ArgumentList.Add(activeRoot);
            using Process process = Process.Start(start)
                ?? throw new InvalidOperationException("could not launch mklink test helper");
            await process.WaitForExitAsync();
            if (process.ExitCode != 0)
            {
                throw new InvalidOperationException(
                    $"could not create test junction: {await process.StandardError.ReadToEndAsync()}");
            }
        }

        using HttpClient http = new();
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        try
        {
            await ThrowsAsync<InvalidDataException>(() => downloader.StageOfflineImportAsync(
                manifest, import.Path, install.Path, new RecordingValidator(),
                CancellationToken.None));
            False(File.Exists(System.IO.Path.Combine(activeRoot, "pack.volume.000000")),
                "reparse target must remain untouched");
        }
        finally
        {
            if (Directory.Exists(volumeRoot))
            {
                Directory.Delete(volumeRoot);
            }
        }
    }

    private static async Task TransportTimeoutIsRetriedAsync()
    {
        byte[] pack = PatternBytes(2048, 139);
        byte[] identity = IdentityBytes(pack);
        MapArtifactManifest manifest = Manifest("https://example.invalid/", pack, identity);
        using TestDirectory install = new();
        using HttpClient http = new(new TimeoutThenSuccessHandler(pack, identity));
        MapArtifactDownloader downloader = new(http, _ => long.MaxValue);
        MapArtifactStage stage = await downloader.StageDownloadAsync(
            manifest, install.Path, new RecordingValidator(), CancellationToken.None);
        SequenceEqual(pack, await File.ReadAllBytesAsync(stage.PackPath), "timeout-retried pack");
    }

}
