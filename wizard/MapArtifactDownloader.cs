using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace ACSetupWizard;

public sealed class MapArtifactManifest
{
    [JsonPropertyName("schema")] public string Schema { get; set; } = "";
    [JsonPropertyName("assetId")] public string AssetId { get; set; } = "";
    [JsonPropertyName("sourceIdentitySha256")] public string SourceIdentitySha256 { get; set; } = "";
    [JsonPropertyName("minimumMapFormat")] public int MinimumMapFormat { get; set; }
    [JsonPropertyName("maximumMapFormat")] public int MaximumMapFormat { get; set; }
    [JsonPropertyName("pack")] public MapArtifactFile Pack { get; set; } = new();
    [JsonPropertyName("identity")] public MapArtifactFile Identity { get; set; } = new();
}

public sealed class MapArtifactFile
{
    [JsonPropertyName("bytes")] public long Bytes { get; set; }
    [JsonPropertyName("sha256")] public string Sha256 { get; set; } = "";
    [JsonPropertyName("volumes")] public List<MapArtifactVolume> Volumes { get; set; } = new();
}

public sealed class MapArtifactVolume
{
    [JsonPropertyName("url")] public string Url { get; set; } = "";
    [JsonPropertyName("bytes")] public long Bytes { get; set; }
    [JsonPropertyName("sha256")] public string Sha256 { get; set; } = "";
}

public sealed record MapArtifactStage(string PackPath, string IdentityPath);

/// <summary>
/// The single structural-trust boundary for a staged ACMP/identity pair. Download,
/// offline import, repair, and later activation must all enter through this call.
/// The implementation invokes the P1A deep validator; a transport hash is not a
/// substitute for this boundary.
/// </summary>
public interface IMapPairValidator
{
    /// <summary>Throw InvalidDataException only for confirmed structural invalidity.
    /// Cancellation, process, and transient I/O failures must retain a previously
    /// verified ready pair so a later repair can reuse it.</summary>
    Task ValidateAsync(string packPath, string identityPath, CancellationToken cancellationToken);
}

/// <summary>
/// Downloads or imports the ADR 0026 world-map pair into fixed, content-addressed
/// staging paths. It never writes the active pair; paired activation and rollback
/// remain a separate P1 slice.
/// </summary>
public sealed class MapArtifactDownloader
{
    public const string ManifestSchema = "mattekar.map-artifact-manifest.v1";
    public const string AssetId = "world-map";
    public const int MinimumCompiledMapFormat = 2;
    public const int MaximumCompiledMapFormat = 2;
    public const int MaximumManifestBytes = 1 << 20;
    public const int MaximumVolumeCount = 1024;
    public const long MaximumVolumeBytes = 512L << 20;
    public const long MaximumPackBytes = 1536L << 20;
    public const long MaximumIdentityBytes = 4L << 20;
    public const int MaximumUrlCharacters = 2048;
    public const int MaximumDownloadAttempts = 3;

    public const string MapRootDirectoryName = "map";
    public const string ActiveDirectoryName = "active";
    public const string StagingDirectoryName = "staging";
    public const string PackFileName = "mattekar.acmap";
    public const string IdentityFileName = "mattekar.identity.json";
    public const string OfflineManifestFileName = "map-artifact-manifest.json";

    // The ready identity is the longest retail map path the Python validator opens.
    internal static readonly string LongestValidatorRelativePath =
        Path.Combine(ReadyStagePath("", new string('0', 64)), IdentityFileName);

    private const int BufferBytes = 1 << 20;
    private const int MaximumResumeStateBytes = 4096;
    private readonly HttpClient _http;
    private readonly Func<string, long> _availableFreeSpace;

    public MapArtifactDownloader(HttpClient http, Func<string, long>? availableFreeSpace = null)
    {
        _http = http;
        _availableFreeSpace = availableFreeSpace ?? AvailableFreeSpace;
    }

    /// <summary>(bytesDone, bytesTotal, label) -- throttled per transfer chunk.</summary>
    public event Action<long, long, string>? Progress;

    public static string ActivePackPath(string installRoot) =>
        Path.Combine(installRoot, MapRootDirectoryName, ActiveDirectoryName, PackFileName);

    public static string ActiveIdentityPath(string installRoot) =>
        Path.Combine(installRoot, MapRootDirectoryName, ActiveDirectoryName, IdentityFileName);

    public static async Task<MapArtifactManifest> LoadManifestAsync(
        string pathOrUrl, HttpClient http, CancellationToken cancellationToken)
    {
        byte[] bytes;
        if (Uri.TryCreate(pathOrUrl, UriKind.Absolute, out Uri? uri)
            && (uri.Scheme == Uri.UriSchemeHttp || uri.Scheme == Uri.UriSchemeHttps))
        {
            RequireTrustworthyUrl(uri, "map manifest");
            using HttpResponseMessage response = await http.GetAsync(
                uri, HttpCompletionOption.ResponseHeadersRead, cancellationToken);
            response.EnsureSuccessStatusCode();
            RequireTrustworthyResponseUrl(response, uri, "map manifest");
            bytes = await ReadBoundedAsync(
                await response.Content.ReadAsStreamAsync(cancellationToken),
                MaximumManifestBytes, "map manifest", cancellationToken);
        }
        else
        {
            await using FileStream stream = File.OpenRead(pathOrUrl);
            bytes = await ReadBoundedAsync(
                stream, MaximumManifestBytes, "map manifest", cancellationToken);
        }

        JsonSerializerOptions options = new()
        {
            PropertyNameCaseInsensitive = false,
            UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
            MaxDepth = 32,
        };
        MapArtifactManifest manifest;
        try
        {
            manifest = JsonSerializer.Deserialize<MapArtifactManifest>(bytes, options)
                ?? throw new InvalidDataException("empty map artifact manifest");
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException("map artifact manifest JSON is invalid", exception);
        }
        ValidateManifest(manifest);
        return manifest;
    }

    public async Task<MapArtifactStage> StageDownloadAsync(
        MapArtifactManifest manifest, string installRoot, IMapPairValidator validator,
        CancellationToken cancellationToken)
    {
        ValidateManifest(manifest);
        string stagingRoot = StagingRoot(installRoot, manifest.Pack.Sha256);
        EnsureNoReparsePoints(installRoot, stagingRoot);
        Directory.CreateDirectory(stagingRoot);
        EnsureNoReparsePoints(installRoot, stagingRoot);
        await using FileStream stagingLock = AcquireStagingLock(stagingRoot);
        if (await TryUseReadyStageAsync(
                manifest, installRoot, validator, cancellationToken) is MapArtifactStage ready)
        {
            return ready;
        }
        string volumeRoot = Path.Combine(stagingRoot, "volumes");
        RejectReparsePoint(volumeRoot, "map artifact volume directory");
        Directory.CreateDirectory(volumeRoot);
        EnsureNoReparsePoints(installRoot, volumeRoot);
        await ReserveDiskAsync(stagingRoot, volumeRoot, manifest, cancellationToken);

        List<string> packVolumes = await DownloadVolumesAsync(
            "pack", manifest.Pack, volumeRoot, cancellationToken);
        List<string> identityVolumes = await DownloadVolumesAsync(
            "identity", manifest.Identity, volumeRoot, cancellationToken);
        return await BuildAndValidateStageAsync(
            manifest, installRoot, packVolumes, identityVolumes, validator, cancellationToken);
    }

    public async Task<MapArtifactStage> StageOfflineImportAsync(
        MapArtifactManifest manifest, string importRoot, string installRoot,
        IMapPairValidator validator, CancellationToken cancellationToken)
    {
        ValidateManifest(manifest);
        string stagingRoot = StagingRoot(installRoot, manifest.Pack.Sha256);
        EnsureNoReparsePoints(installRoot, stagingRoot);
        Directory.CreateDirectory(stagingRoot);
        EnsureNoReparsePoints(installRoot, stagingRoot);
        await using FileStream stagingLock = AcquireStagingLock(stagingRoot);
        if (await TryUseReadyStageAsync(
                manifest, installRoot, validator, cancellationToken) is MapArtifactStage ready)
        {
            return ready;
        }
        string volumeRoot = Path.Combine(stagingRoot, "volumes");
        RejectReparsePoint(volumeRoot, "map artifact volume directory");
        Directory.CreateDirectory(volumeRoot);
        EnsureNoReparsePoints(installRoot, volumeRoot);
        await ReserveDiskAsync(stagingRoot, volumeRoot, manifest, cancellationToken);

        List<string> packVolumes = await ImportVolumesAsync(
            "pack", manifest.Pack, importRoot, volumeRoot, cancellationToken);
        List<string> identityVolumes = await ImportVolumesAsync(
            "identity", manifest.Identity, importRoot, volumeRoot, cancellationToken);
        return await BuildAndValidateStageAsync(
            manifest, installRoot, packVolumes, identityVolumes, validator, cancellationToken);
    }

    public static string OfflineVolumeFileName(string role, int index)
    {
        if (role is not ("pack" or "identity") || index < 0 || index >= MaximumVolumeCount)
        {
            throw new ArgumentOutOfRangeException(nameof(role), "invalid map artifact volume role or index");
        }
        return $"{role}.volume.{index:D6}";
    }

    public static void ValidateManifest(MapArtifactManifest manifest)
    {
        try
        {
            ValidateManifestCore(manifest);
        }
        catch (OverflowException exception)
        {
            throw new InvalidDataException("map artifact manifest arithmetic overflow", exception);
        }
    }

    private static void ValidateManifestCore(MapArtifactManifest? manifest)
    {
        if (manifest is null)
        {
            throw new InvalidDataException("map artifact manifest is null");
        }
        if (manifest.Schema != ManifestSchema)
        {
            throw new InvalidDataException($"unsupported map artifact manifest schema: {manifest.Schema}");
        }
        if (manifest.AssetId != AssetId)
        {
            throw new InvalidDataException($"unsupported map artifact id: {manifest.AssetId}");
        }
        RequireSha256(manifest.SourceIdentitySha256, "source identity");
        if (manifest.MinimumMapFormat > manifest.MaximumMapFormat
            || manifest.MinimumMapFormat < MinimumCompiledMapFormat
            || manifest.MaximumMapFormat > MaximumCompiledMapFormat)
        {
            throw new InvalidDataException(
                $"map manifest format range {manifest.MinimumMapFormat}..{manifest.MaximumMapFormat} "
                + $"is outside the compiled range {MinimumCompiledMapFormat}..{MaximumCompiledMapFormat}");
        }

        ValidateFile(manifest.Pack, "pack", MaximumPackBytes);
        ValidateFile(manifest.Identity, "identity", MaximumIdentityBytes);
        int volumeCount = checked(manifest.Pack.Volumes.Count + manifest.Identity.Volumes.Count);
        if (volumeCount == 0 || volumeCount > MaximumVolumeCount)
        {
            throw new InvalidDataException(
                $"map artifact volume count {volumeCount} is outside 1..{MaximumVolumeCount}");
        }
    }

    private static void ValidateFile(MapArtifactFile? file, string role, long maximumBytes)
    {
        if (file is null)
        {
            throw new InvalidDataException($"map {role} descriptor is null");
        }
        if (file.Bytes <= 0 || file.Bytes > maximumBytes)
        {
            throw new InvalidDataException(
                $"map {role} byte length {file.Bytes} is outside 1..{maximumBytes}");
        }
        RequireSha256(file.Sha256, $"map {role}");
        if (file.Volumes is null || file.Volumes.Count == 0)
        {
            throw new InvalidDataException($"map {role} lists no volumes");
        }

        long sum = 0;
        foreach (MapArtifactVolume? volume in file.Volumes)
        {
            if (volume is null)
            {
                throw new InvalidDataException($"map {role} volume descriptor is null");
            }
            if (volume.Bytes <= 0 || volume.Bytes > MaximumVolumeBytes)
            {
                throw new InvalidDataException(
                    $"map {role} volume byte length {volume.Bytes} is outside 1..{MaximumVolumeBytes}");
            }
            sum = checked(sum + volume.Bytes);
            RequireSha256(volume.Sha256, $"map {role} volume");
            if (string.IsNullOrEmpty(volume.Url) || volume.Url.Length > MaximumUrlCharacters
                || !Uri.TryCreate(volume.Url, UriKind.Absolute, out Uri? uri))
            {
                throw new InvalidDataException($"map {role} volume URL is invalid");
            }
            RequireTrustworthyUrl(uri, $"map {role} volume");
        }
        if (sum != file.Bytes)
        {
            throw new InvalidDataException(
                $"map {role} volumes total {sum} bytes but the file declares {file.Bytes}");
        }
    }

    private async Task<List<string>> DownloadVolumesAsync(
        string role, MapArtifactFile file, string volumeRoot, CancellationToken cancellationToken)
    {
        List<string> paths = new(file.Volumes.Count);
        for (int index = 0; index < file.Volumes.Count; index++)
        {
            MapArtifactVolume volume = file.Volumes[index];
            string completePath = Path.Combine(volumeRoot, OfflineVolumeFileName(role, index));
            RejectReparsePoint(completePath, $"cached map {role} volume");
            paths.Add(completePath);
            if (await FileMatchesAsync(
                    completePath, volume.Bytes, volume.Sha256, cancellationToken))
            {
                Progress?.Invoke(volume.Bytes, volume.Bytes,
                    $"{role} volume {index + 1} of {file.Volumes.Count} (already downloaded)");
                continue;
            }
            DeleteFileIfPresent(completePath);
            await DownloadVolumeAsync(
                role, index, file.Volumes.Count, volume, completePath, cancellationToken);
        }
        return paths;
    }

    private async Task DownloadVolumeAsync(
        string role, int index, int count, MapArtifactVolume volume, string completePath,
        CancellationToken cancellationToken)
    {
        string partialPath = completePath + ".partial";
        string statePath = completePath + ".resume.json";
        RejectReparsePoint(partialPath, $"partial map {role} volume");
        RejectReparsePoint(statePath, $"resume state for map {role} volume");
        for (int attempt = 1; attempt <= MaximumDownloadAttempts; attempt++)
        {
            try
            {
                await DownloadVolumeAttemptAsync(
                    role, index, count, volume, partialPath, statePath, cancellationToken);
                if (!await FileMatchesAsync(
                        partialPath, volume.Bytes, volume.Sha256, cancellationToken))
                {
                    DeleteFileIfPresent(partialPath);
                    DeleteFileIfPresent(statePath);
                    throw new InvalidDataException(
                        $"map {role} volume {index + 1} failed its length or SHA-256 check");
                }
                File.Move(partialPath, completePath, overwrite: true);
                DeleteFileIfPresent(statePath);
                return;
            }
            catch (OperationCanceledException) when (
                !cancellationToken.IsCancellationRequested && attempt < MaximumDownloadAttempts)
            {
            }
            catch (OperationCanceledException)
            {
                if (!File.Exists(statePath))
                {
                    DeleteFileIfPresent(partialPath);
                }
                throw;
            }
            catch (InvalidDataException)
            {
                DeleteFileIfPresent(partialPath);
                DeleteFileIfPresent(statePath);
                throw;
            }
            catch (HttpRequestException) when (attempt < MaximumDownloadAttempts)
            {
            }
            catch (IOException) when (attempt < MaximumDownloadAttempts)
            {
            }
            catch (ResumeRestartException) when (attempt < MaximumDownloadAttempts)
            {
            }
        }
        throw new IOException(
            $"map {role} volume {index + 1} failed after {MaximumDownloadAttempts} attempts");
    }

    private async Task DownloadVolumeAttemptAsync(
        string role, int index, int count, MapArtifactVolume volume,
        string partialPath, string statePath, CancellationToken cancellationToken)
    {
        ResumeState? state = ReadResumeState(statePath);
        long offset = File.Exists(partialPath) ? new FileInfo(partialPath).Length : 0;
        bool canResume = state is not null
            && state.Url == volume.Url
            && state.Bytes == volume.Bytes
            && IsStrongEtag(state.StrongEtag)
            && offset > 0
            && offset < volume.Bytes;
        if (!canResume)
        {
            offset = 0;
            DeleteFileIfPresent(partialPath);
            DeleteFileIfPresent(statePath);
            state = null;
        }
        else
        {
            await DetachPartialFileAsync(partialPath, offset, cancellationToken);
        }

        using HttpRequestMessage request = new(HttpMethod.Get, volume.Url);
        if (canResume)
        {
            request.Headers.Range = new RangeHeaderValue(offset, null);
            request.Headers.IfRange = new RangeConditionHeaderValue(state!.StrongEtag);
        }
        using HttpResponseMessage response = await _http.SendAsync(
            request, HttpCompletionOption.ResponseHeadersRead, cancellationToken);
        Uri declaredUri = new(volume.Url, UriKind.Absolute);
        RequireTrustworthyResponseUrl(response, declaredUri, $"map {role} volume");

        if (canResume && response.StatusCode is HttpStatusCode.PreconditionFailed
                or HttpStatusCode.RequestedRangeNotSatisfiable)
        {
            DeleteFileIfPresent(partialPath);
            DeleteFileIfPresent(statePath);
            throw new ResumeRestartException(
                $"map {role} volume {index + 1} resume was refused; restarting");
        }

        bool append;
        if (canResume && response.StatusCode == HttpStatusCode.PartialContent)
        {
            ValidatePartialResponse(response, offset, volume.Bytes, state!.StrongEtag);
            append = true;
        }
        else if (response.StatusCode == HttpStatusCode.OK)
        {
            append = false;
            offset = 0;
            DeleteFileIfPresent(partialPath);
            DeleteFileIfPresent(statePath);
        }
        else
        {
            response.EnsureSuccessStatusCode();
            throw new InvalidDataException(
                $"map {role} volume {index + 1} returned unexpected HTTP {(int)response.StatusCode}");
        }

        long expectedResponseBytes = volume.Bytes - offset;
        if (response.Content.Headers.ContentLength is long contentLength
            && contentLength != expectedResponseBytes)
        {
            throw new InvalidDataException(
                $"map {role} volume {index + 1} response length {contentLength} "
                + $"does not match expected {expectedResponseBytes}");
        }

        FileMode mode = append ? FileMode.Append : FileMode.Create;
        await using FileStream destination = new(
            partialPath, mode, FileAccess.Write, FileShare.None, BufferBytes,
            FileOptions.Asynchronous | FileOptions.SequentialScan);
        string? strongEtag = StrongEtag(response.Headers.ETag);
        if (strongEtag is not null)
        {
            WriteResumeState(statePath, new ResumeState(volume.Url, volume.Bytes, strongEtag));
        }
        else
        {
            DeleteFileIfPresent(statePath);
        }
        await using Stream source = await response.Content.ReadAsStreamAsync(cancellationToken);
        byte[] buffer = new byte[BufferBytes];
        long total = offset;
        long sinceReport = 0;
        long sinceDurableFlush = 0;
        while (true)
        {
            int read = await source.ReadAsync(buffer, cancellationToken);
            if (read == 0)
            {
                break;
            }
            total = checked(total + read);
            if (total > volume.Bytes)
            {
                throw new InvalidDataException(
                    $"map {role} volume {index + 1} exceeded its declared length");
            }
            await destination.WriteAsync(buffer.AsMemory(0, read), cancellationToken);
            sinceReport += read;
            sinceDurableFlush += read;
            if (sinceDurableFlush >= BufferBytes)
            {
                await destination.FlushAsync(cancellationToken);
                sinceDurableFlush = 0;
            }
            if (sinceReport >= 8L << 20 || total == volume.Bytes)
            {
                sinceReport = 0;
                Progress?.Invoke(total, volume.Bytes,
                    $"downloading {role} volume {index + 1} of {count}");
            }
        }
        if (total != volume.Bytes)
        {
            throw new IOException(
                $"map {role} volume {index + 1} ended at {total} of {volume.Bytes} bytes");
        }
    }

    private static void ValidatePartialResponse(
        HttpResponseMessage response, long offset, long totalBytes, string expectedEtag)
    {
        ContentRangeHeaderValue? range = response.Content.Headers.ContentRange;
        string? etag = StrongEtag(response.Headers.ETag);
        if (range is null || range.Unit != "bytes" || range.From != offset
            || range.To != totalBytes - 1 || range.Length != totalBytes
            || etag != expectedEtag)
        {
            throw new InvalidDataException("map volume resume response did not match its range and strong ETag");
        }
    }

    private static async Task<List<string>> ImportVolumesAsync(
        string role, MapArtifactFile file, string importRoot, string volumeRoot,
        CancellationToken cancellationToken)
    {
        List<string> paths = new(file.Volumes.Count);
        for (int index = 0; index < file.Volumes.Count; index++)
        {
            MapArtifactVolume volume = file.Volumes[index];
            string fileName = OfflineVolumeFileName(role, index);
            string sourcePath = Path.Combine(importRoot, fileName);
            if (!await FileMatchesAsync(
                    sourcePath, volume.Bytes, volume.Sha256, cancellationToken))
            {
                throw new InvalidDataException(
                    $"offline map {role} volume {index + 1} failed its length or SHA-256 check");
            }
            string destinationPath = Path.Combine(volumeRoot, fileName);
            string temporaryPath = destinationPath + ".importing";
            RejectReparsePoint(destinationPath, $"imported map {role} volume");
            RejectReparsePoint(temporaryPath, $"temporary imported map {role} volume");
            if (await FileMatchesAsync(
                    destinationPath, volume.Bytes, volume.Sha256, cancellationToken))
            {
                paths.Add(destinationPath);
                continue;
            }
            DeleteFileIfPresent(temporaryPath);
            try
            {
                await using (FileStream source = new(
                    sourcePath, FileMode.Open, FileAccess.Read, FileShare.Read, BufferBytes,
                    FileOptions.Asynchronous | FileOptions.SequentialScan))
                await using (FileStream destination = new(
                    temporaryPath, FileMode.CreateNew, FileAccess.Write, FileShare.None,
                    BufferBytes, FileOptions.Asynchronous | FileOptions.SequentialScan))
                {
                    await source.CopyToAsync(destination, BufferBytes, cancellationToken);
                    await destination.FlushAsync(cancellationToken);
                }
                if (!await FileMatchesAsync(
                        temporaryPath, volume.Bytes, volume.Sha256, cancellationToken))
                {
                    throw new InvalidDataException(
                        $"offline map {role} volume {index + 1} changed while being imported");
                }
                File.Move(temporaryPath, destinationPath, overwrite: true);
                paths.Add(destinationPath);
            }
            finally
            {
                DeleteFileIfPresent(temporaryPath);
            }
        }
        return paths;
    }

    private static async Task<MapArtifactStage?> TryUseReadyStageAsync(
        MapArtifactManifest manifest, string installRoot, IMapPairValidator validator,
        CancellationToken cancellationToken)
    {
        string readyPath = ReadyStagePath(installRoot, manifest.Pack.Sha256);
        EnsureNoReparsePoints(installRoot, readyPath);
        if (!Directory.Exists(readyPath))
        {
            return null;
        }

        string packPath = Path.Combine(readyPath, PackFileName);
        string identityPath = Path.Combine(readyPath, IdentityFileName);
        RejectReparsePoint(packPath, "ready map pack");
        RejectReparsePoint(identityPath, "ready map identity");
        if (!await FileMatchesAsync(
                packPath, manifest.Pack.Bytes, manifest.Pack.Sha256, cancellationToken)
            || !await FileMatchesAsync(
                identityPath, manifest.Identity.Bytes, manifest.Identity.Sha256,
                cancellationToken))
        {
            TryDeleteDirectory(readyPath);
            return null;
        }

        try
        {
            await ValidateIdentityBindingAsync(manifest, identityPath, cancellationToken);
            await validator.ValidateAsync(packPath, identityPath, cancellationToken);
            return new MapArtifactStage(packPath, identityPath);
        }
        catch (InvalidDataException)
        {
            TryDeleteDirectory(readyPath);
            throw;
        }
    }

    private static async Task<MapArtifactStage> BuildAndValidateStageAsync(
        MapArtifactManifest manifest, string installRoot, IReadOnlyList<string> packVolumes,
        IReadOnlyList<string> identityVolumes, IMapPairValidator validator,
        CancellationToken cancellationToken)
    {
        string readyPath = ReadyStagePath(installRoot, manifest.Pack.Sha256);
        EnsureNoReparsePoints(installRoot, readyPath);
        if (Directory.Exists(readyPath))
        {
            string existingPack = Path.Combine(readyPath, PackFileName);
            string existingIdentity = Path.Combine(readyPath, IdentityFileName);
            if (await FileMatchesAsync(
                    existingPack, manifest.Pack.Bytes, manifest.Pack.Sha256, cancellationToken)
                && await FileMatchesAsync(
                    existingIdentity, manifest.Identity.Bytes, manifest.Identity.Sha256,
                    cancellationToken))
            {
                try
                {
                    await ValidateIdentityBindingAsync(
                        manifest, existingIdentity, cancellationToken);
                    await validator.ValidateAsync(existingPack, existingIdentity, cancellationToken);
                    return new MapArtifactStage(existingPack, existingIdentity);
                }
                catch (InvalidDataException)
                {
                    TryDeleteDirectory(readyPath);
                    throw;
                }
            }
        }

        // Keep the incoming pair on the same volume for the atomic rename, while
        // avoiding a full digest and a transaction ID in paths passed to Python.
        string incomingRoot = Path.Combine(StagingDirectory(installRoot), $"incoming-{Guid.NewGuid():N}");
        EnsureNoReparsePoints(installRoot, incomingRoot);
        Directory.CreateDirectory(incomingRoot);
        string incomingPack = Path.Combine(incomingRoot, PackFileName);
        string incomingIdentity = Path.Combine(incomingRoot, IdentityFileName);
        try
        {
            await AssembleFileAsync(
                packVolumes, incomingPack, manifest.Pack.Bytes, manifest.Pack.Sha256,
                cancellationToken);
            await AssembleFileAsync(
                identityVolumes, incomingIdentity, manifest.Identity.Bytes,
                manifest.Identity.Sha256, cancellationToken);
            await ValidateIdentityBindingAsync(manifest, incomingIdentity, cancellationToken);
            await validator.ValidateAsync(incomingPack, incomingIdentity, cancellationToken);

            if (Directory.Exists(readyPath))
            {
                string oldPath = Path.Combine(StagingRoot(installRoot, manifest.Pack.Sha256),
                    $"replaced-{Guid.NewGuid():N}");
                Directory.Move(readyPath, oldPath);
                try
                {
                    Directory.Move(incomingRoot, readyPath);
                }
                catch
                {
                    if (!Directory.Exists(readyPath) && Directory.Exists(oldPath))
                    {
                        Directory.Move(oldPath, readyPath);
                    }
                    throw;
                }
                TryDeleteDirectory(oldPath);
            }
            else
            {
                Directory.Move(incomingRoot, readyPath);
            }
            return new MapArtifactStage(
                Path.Combine(readyPath, PackFileName), Path.Combine(readyPath, IdentityFileName));
        }
        finally
        {
            if (Directory.Exists(incomingRoot))
            {
                TryDeleteDirectory(incomingRoot);
            }
        }
    }

    private static async Task AssembleFileAsync(
        IReadOnlyList<string> volumes, string outputPath, long expectedBytes,
        string expectedSha256, CancellationToken cancellationToken)
    {
        await using (FileStream output = new(
            outputPath, FileMode.CreateNew, FileAccess.Write, FileShare.None, BufferBytes,
            FileOptions.Asynchronous | FileOptions.SequentialScan))
        {
            foreach (string volume in volumes)
            {
                await using FileStream input = new(
                    volume, FileMode.Open, FileAccess.Read, FileShare.Read, BufferBytes,
                    FileOptions.Asynchronous | FileOptions.SequentialScan);
                await input.CopyToAsync(output, BufferBytes, cancellationToken);
            }
        }
        if (!await FileMatchesAsync(outputPath, expectedBytes, expectedSha256, cancellationToken))
        {
            throw new InvalidDataException("assembled map artifact failed its length or SHA-256 check");
        }
    }

    internal static async Task ValidateIdentityBindingAsync(
        MapArtifactManifest manifest, string identityPath,
        CancellationToken cancellationToken)
    {
        byte[] bytes;
        await using (FileStream stream = File.OpenRead(identityPath))
        {
            bytes = await ReadBoundedAsync(
                stream, checked((int)MaximumIdentityBytes), "map identity document",
                cancellationToken);
        }

        try
        {
            using JsonDocument document = JsonDocument.Parse(bytes, new JsonDocumentOptions
            {
                AllowTrailingCommas = false,
                CommentHandling = JsonCommentHandling.Disallow,
                MaxDepth = 64,
            });
            JsonElement root = RequireObject(document.RootElement, "map identity document");
            RequireString(root, "schema", "map identity document", "mattekar.map-pack-identity.v1");

            JsonElement pack = RequireObjectProperty(root, "pack", "map identity document");
            RequireInt64(pack, "bytes", "map identity pack", manifest.Pack.Bytes);
            RequireString(pack, "sha256", "map identity pack", manifest.Pack.Sha256);

            JsonElement runtime = RequireObjectProperty(root, "runtime", "map identity document");
            long identityMinimum = RequireInt64(runtime, "minimum_map_format", "map identity runtime");
            long identityMaximum = RequireInt64(runtime, "maximum_map_format", "map identity runtime");
            if (manifest.MinimumMapFormat < identityMinimum
                || manifest.MaximumMapFormat > identityMaximum)
            {
                throw new InvalidDataException(
                    "map artifact manifest format range is not contained by the identity document");
            }

            JsonElement source = RequireObjectProperty(
                root, "source_identity", "map identity document");
            RequireString(source, "sha256", "map identity source",
                manifest.SourceIdentitySha256);
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException("map identity document JSON is invalid", exception);
        }
        catch (InvalidOperationException exception)
        {
            throw new InvalidDataException("map identity document has an invalid value type", exception);
        }
        catch (FormatException exception)
        {
            throw new InvalidDataException("map identity document has an invalid numeric value", exception);
        }
    }

    private static JsonElement RequireObject(JsonElement value, string label)
    {
        if (value.ValueKind != JsonValueKind.Object)
        {
            throw new InvalidDataException($"{label} must be a JSON object");
        }
        return value;
    }

    private static JsonElement RequireObjectProperty(
        JsonElement parent, string name, string label)
    {
        if (!parent.TryGetProperty(name, out JsonElement value))
        {
            throw new InvalidDataException($"{label} is missing {name}");
        }
        return RequireObject(value, $"{label}.{name}");
    }

    private static string RequireString(
        JsonElement parent, string name, string label, string expected)
    {
        if (!parent.TryGetProperty(name, out JsonElement value)
            || value.ValueKind != JsonValueKind.String
            || value.GetString() is not string actual)
        {
            throw new InvalidDataException($"{label}.{name} must be a string");
        }
        if (!actual.Equals(expected, StringComparison.Ordinal))
        {
            throw new InvalidDataException(
                $"{label}.{name} does not match the selected map artifact");
        }
        return actual;
    }

    private static long RequireInt64(JsonElement parent, string name, string label)
    {
        if (!parent.TryGetProperty(name, out JsonElement value)
            || value.ValueKind != JsonValueKind.Number
            || !value.TryGetInt64(out long actual))
        {
            throw new InvalidDataException($"{label}.{name} must be a signed 64-bit integer");
        }
        return actual;
    }

    private static void RequireInt64(
        JsonElement parent, string name, string label, long expected)
    {
        if (RequireInt64(parent, name, label) != expected)
        {
            throw new InvalidDataException(
                $"{label}.{name} does not match the selected map artifact");
        }
    }

    private async Task ReserveDiskAsync(
        string stagingRoot, string volumeRoot, MapArtifactManifest manifest,
        CancellationToken cancellationToken)
    {
        long downloadBytes = checked(
            await MissingVolumeBytesAsync("pack", manifest.Pack, volumeRoot, cancellationToken)
            + await MissingVolumeBytesAsync(
                "identity", manifest.Identity, volumeRoot, cancellationToken));
        long assembledBytes = checked(manifest.Pack.Bytes + manifest.Identity.Bytes);
        long required = checked(downloadBytes + assembledBytes);
        long available = _availableFreeSpace(stagingRoot);
        if (available < required)
        {
            throw new IOException(
                $"not enough free disk space for the map artifact: need {required} bytes, "
                + $"but only {available} bytes are available");
        }
    }

    private static async Task<long> MissingVolumeBytesAsync(
        string role, MapArtifactFile file, string volumeRoot,
        CancellationToken cancellationToken)
    {
        long missing = 0;
        for (int index = 0; index < file.Volumes.Count; index++)
        {
            MapArtifactVolume volume = file.Volumes[index];
            string path = Path.Combine(volumeRoot, OfflineVolumeFileName(role, index));
            RejectReparsePoint(path, $"cached map {role} volume");
            if (!await FileMatchesAsync(path, volume.Bytes, volume.Sha256, cancellationToken))
            {
                missing = checked(missing + volume.Bytes);
            }
        }
        return missing;
    }

    private static long AvailableFreeSpace(string path)
    {
        string fullPath = Path.GetFullPath(path);
        string root = Path.GetPathRoot(fullPath)
            ?? throw new IOException($"cannot determine the drive for {fullPath}");
        return new DriveInfo(root).AvailableFreeSpace;
    }

    private static string StagingDirectory(string installRoot) =>
        Path.Combine(installRoot, MapRootDirectoryName, StagingDirectoryName);

    private static string StagingRoot(string installRoot, string packSha256) =>
        Path.Combine(StagingDirectory(installRoot), packSha256.ToLowerInvariant());

    private static string ReadyStagePath(string installRoot, string packSha256) =>
        Path.Combine(StagingRoot(installRoot, packSha256), "ready");

    private static void RequireTrustworthyUrl(Uri uri, string label)
    {
        if (uri.Scheme == Uri.UriSchemeHttps)
        {
            return;
        }
        if (uri.Scheme == Uri.UriSchemeHttp && uri.IsLoopback)
        {
            return;
        }
        throw new InvalidDataException($"refusing non-https {label} URL: {uri}");
    }

    private static void RequireSha256(string? value, string label)
    {
        if (value is null || value.Length != 64 || value.Any(character =>
                character is not (>= '0' and <= '9') and not (>= 'a' and <= 'f')))
        {
            throw new InvalidDataException(
                $"{label} SHA-256 must contain exactly 64 lowercase ASCII hex digits");
        }
    }

    private static void RequireTrustworthyResponseUrl(
        HttpResponseMessage response, Uri declaredUri, string label)
    {
        Uri uri = response.RequestMessage?.RequestUri
            ?? throw new InvalidDataException($"{label} response has no final URL");
        if (declaredUri.Scheme == Uri.UriSchemeHttps && uri.Scheme != Uri.UriSchemeHttps)
        {
            throw new InvalidDataException($"{label} redirected from HTTPS to a non-HTTPS URL");
        }
        RequireTrustworthyUrl(uri, label);
    }

    private static string? StrongEtag(EntityTagHeaderValue? etag) =>
        etag is not null && !etag.IsWeak ? etag.ToString() : null;

    private static bool IsStrongEtag(string value)
    {
        return EntityTagHeaderValue.TryParse(value, out EntityTagHeaderValue? etag)
            && !etag.IsWeak;
    }

    private static ResumeState? ReadResumeState(string path)
    {
        try
        {
            if (!File.Exists(path) || new FileInfo(path).Length > MaximumResumeStateBytes)
            {
                return null;
            }
            return JsonSerializer.Deserialize<ResumeState>(File.ReadAllBytes(path));
        }
        catch (IOException)
        {
            return null;
        }
        catch (JsonException)
        {
            return null;
        }
    }

    private static void WriteResumeState(string path, ResumeState state)
    {
        string temporaryPath = path + $".tmp-{Guid.NewGuid():N}";
        try
        {
            File.WriteAllBytes(temporaryPath, JsonSerializer.SerializeToUtf8Bytes(state));
            File.Move(temporaryPath, path, overwrite: true);
        }
        finally
        {
            DeleteFileIfPresent(temporaryPath);
        }
    }

    internal static async Task<bool> FileMatchesAsync(
        string path, long expectedBytes, string expectedSha256,
        CancellationToken cancellationToken)
    {
        if (!File.Exists(path) || new FileInfo(path).Length != expectedBytes)
        {
            return false;
        }
        await using FileStream stream = File.OpenRead(path);
        string actual = Convert.ToHexString(
            await SHA256.HashDataAsync(stream, cancellationToken));
        return actual.Equals(expectedSha256, StringComparison.OrdinalIgnoreCase);
    }

    private static async Task<byte[]> ReadBoundedAsync(
        Stream stream, int maximumBytes, string label, CancellationToken cancellationToken)
    {
        using MemoryStream output = new();
        byte[] buffer = new byte[64 * 1024];
        while (true)
        {
            int read = await stream.ReadAsync(buffer, cancellationToken);
            if (read == 0)
            {
                return output.ToArray();
            }
            if (output.Length + read > maximumBytes)
            {
                throw new InvalidDataException($"{label} exceeds the {maximumBytes}-byte limit");
            }
            output.Write(buffer, 0, read);
        }
    }

    private static FileStream AcquireStagingLock(string stagingRoot)
    {
        string lockPath = Path.Combine(stagingRoot, ".map-artifact.lock");
        RejectReparsePoint(lockPath, "map artifact staging lock");
        return new FileStream(
            lockPath, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None,
            bufferSize: 1, FileOptions.None);
    }

    internal static void EnsureNoReparsePoints(string installRoot, string targetPath)
    {
        string root = Path.GetFullPath(installRoot);
        string target = Path.GetFullPath(targetPath);
        string relative = Path.GetRelativePath(root, target);
        if (Path.IsPathRooted(relative) || relative == ".."
            || relative.StartsWith($"..{Path.DirectorySeparatorChar}", StringComparison.Ordinal))
        {
            throw new InvalidDataException("map staging path escapes the install root");
        }

        RejectReparsePoint(root, "map install root");
        string current = root;
        foreach (string segment in relative.Split(
                     Path.DirectorySeparatorChar, StringSplitOptions.RemoveEmptyEntries))
        {
            current = Path.Combine(current, segment);
            RejectReparsePoint(current, "map staging path");
        }
    }

    internal static void RejectReparsePoint(string path, string label)
    {
        if ((File.Exists(path) || Directory.Exists(path))
            && (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0)
        {
            throw new InvalidDataException($"{label} must not be a symbolic link or reparse point");
        }
    }

    private static async Task DetachPartialFileAsync(
        string partialPath, long expectedBytes, CancellationToken cancellationToken)
    {
        RejectReparsePoint(partialPath, "partial map volume");
        string detachedPath = partialPath + $".detached-{Guid.NewGuid():N}";
        try
        {
            await using (FileStream source = new(
                partialPath, FileMode.Open, FileAccess.Read, FileShare.Read, BufferBytes,
                FileOptions.Asynchronous | FileOptions.SequentialScan))
            await using (FileStream destination = new(
                detachedPath, FileMode.CreateNew, FileAccess.Write, FileShare.None, BufferBytes,
                FileOptions.Asynchronous | FileOptions.SequentialScan))
            {
                await source.CopyToAsync(destination, BufferBytes, cancellationToken);
                await destination.FlushAsync(cancellationToken);
            }
            if (new FileInfo(detachedPath).Length != expectedBytes)
            {
                throw new IOException("partial map volume changed while detaching it for resume");
            }
            File.Move(detachedPath, partialPath, overwrite: true);
        }
        finally
        {
            DeleteFileIfPresent(detachedPath);
        }
    }

    private static void TryDeleteDirectory(string path)
    {
        try
        {
            Directory.Delete(path, recursive: true);
        }
        catch (DirectoryNotFoundException)
        {
        }
        catch (IOException)
        {
        }
        catch (UnauthorizedAccessException)
        {
        }
    }

    private static void DeleteFileIfPresent(string path)
    {
        try
        {
            File.Delete(path);
        }
        catch (DirectoryNotFoundException)
        {
        }
    }

    private sealed record ResumeState(string Url, long Bytes, string StrongEtag);

    private sealed class ResumeRestartException : Exception
    {
        public ResumeRestartException(string message) : base(message)
        {
        }
    }
}
