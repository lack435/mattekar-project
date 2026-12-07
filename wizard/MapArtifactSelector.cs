using System.Net;
using System.Net.Http;
using System.IO;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace ACSetupWizard;

[JsonUnmappedMemberHandling(JsonUnmappedMemberHandling.Disallow)]
public sealed class MapArtifactCatalog
{
    [JsonPropertyName("schema")] public string Schema { get; set; } = "";
    [JsonPropertyName("assetId")] public string AssetId { get; set; } = "";
    [JsonPropertyName("entries")] public List<MapArtifactCatalogEntry> Entries { get; set; } = new();
    [JsonIgnore] public string ResolvedSource { get; set; } = "";
}

[JsonUnmappedMemberHandling(JsonUnmappedMemberHandling.Disallow)]
public sealed class MapArtifactCatalogEntry
{
    [JsonPropertyName("sourceIdentitySha256")] public string SourceIdentitySha256 { get; set; } = "";
    [JsonPropertyName("manifest")] public string Manifest { get; set; } = "";
}

/// <summary>Selects one declared artifact manifest for an exact observed retail identity.</summary>
public static class MapArtifactSelector
{
    public const string CatalogSchema = "mattekar.map-artifact-catalog.v1";
    public const string CatalogFileName = "map-artifact-catalog.json";
    public const int MaximumCatalogBytes = 1 << 20;
    public const int MaximumCatalogEntries = 256;

    public static bool CanUseReleaseManifestFallback(
        StartOptions options, string baseDirectory)
    {
        if (options.MapCatalogPathOrUrl is not null
            || options.MapManifestPathOrUrl is not null
            || options.MapImportDir is not null)
        {
            return false;
        }
        return !File.Exists(Path.Combine(baseDirectory, CatalogFileName))
            && !File.Exists(Path.Combine(
                baseDirectory, MapArtifactDownloader.OfflineManifestFileName));
    }

    public static bool ApplyReleaseManifestFallback(
        StartOptions options, string baseDirectory, string? mapManifest)
    {
        if (!CanUseReleaseManifestFallback(options, baseDirectory)
            || string.IsNullOrWhiteSpace(mapManifest))
        {
            return false;
        }
        options.MapManifestPathOrUrl = mapManifest;
        return true;
    }

    public static string? ResolveCatalogSource(StartOptions options, string baseDirectory)
    {
        if (options.MapCatalogPathOrUrl is not null)
        {
            return options.MapCatalogPathOrUrl;
        }
        if (options.MapManifestPathOrUrl is not null || options.MapImportDir is not null)
        {
            return null;
        }
        string local = Path.Combine(baseDirectory, CatalogFileName);
        return File.Exists(local) ? local : null;
    }

    public static string? ResolveDirectManifestSource(
        StartOptions options, string baseDirectory, bool catalogConfigured)
    {
        if (options.MapManifestPathOrUrl is not null)
        {
            return options.MapManifestPathOrUrl;
        }
        if (options.MapImportDir is string importRoot)
        {
            if (catalogConfigured)
            {
                throw new InvalidDataException(
                    "offline map import cannot be combined with an explicit source catalog");
            }
            string imported = Path.Combine(importRoot, MapArtifactDownloader.OfflineManifestFileName);
            return File.Exists(imported) ? imported : null;
        }
        if (catalogConfigured)
        {
            return null;
        }
        string local = Path.Combine(baseDirectory, MapArtifactDownloader.OfflineManifestFileName);
        return File.Exists(local) ? local : null;
    }

    public static async Task<MapArtifactCatalog> LoadCatalogAsync(
        string pathOrUrl, HttpClient http, CancellationToken cancellationToken)
    {
        byte[] bytes;
        string resolvedSource;
        if (TryRemoteUri(pathOrUrl, out Uri uri))
        {
            RequireTrustworthyUri(uri);
            using HttpRequestMessage request = new(HttpMethod.Get, uri);
            using HttpResponseMessage response = await http.SendAsync(
                request, HttpCompletionOption.ResponseHeadersRead, cancellationToken);
            response.EnsureSuccessStatusCode();
            Uri finalUri = response.RequestMessage?.RequestUri
                ?? throw new InvalidDataException("map catalog response has no final URL");
            RequireTrustworthyResponse(uri, finalUri);
            resolvedSource = finalUri.AbsoluteUri;
            if (response.Content.Headers.ContentLength is long length
                && length > MaximumCatalogBytes)
            {
                throw new InvalidDataException("map artifact catalog exceeds 1 MiB");
            }
            await using Stream stream = await response.Content.ReadAsStreamAsync(cancellationToken);
            bytes = await ReadBoundedAsync(stream, MaximumCatalogBytes, cancellationToken);
        }
        else
        {
            resolvedSource = Path.GetFullPath(pathOrUrl);
            await using FileStream stream = new(
                resolvedSource, FileMode.Open, FileAccess.Read, FileShare.Read,
                1 << 16, FileOptions.Asynchronous | FileOptions.SequentialScan);
            if (stream.Length > MaximumCatalogBytes)
            {
                throw new InvalidDataException("map artifact catalog exceeds 1 MiB");
            }
            bytes = await ReadBoundedAsync(stream, MaximumCatalogBytes, cancellationToken);
        }

        MapArtifactCatalog catalog;
        try
        {
            catalog = JsonSerializer.Deserialize<MapArtifactCatalog>(
                bytes,
                new JsonSerializerOptions
                {
                    MaxDepth = 32,
                    UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
                }) ?? throw new InvalidDataException("map artifact catalog is null");
        }
        catch (JsonException exception)
        {
            throw new InvalidDataException("map artifact catalog JSON is invalid", exception);
        }
        ValidateCatalog(catalog);
        catalog.ResolvedSource = resolvedSource;
        return catalog;
    }

    public static string SelectManifestSource(
        MapArtifactCatalog catalog, string catalogSource, string observedSourceIdentity)
    {
        if (!MapSourceIdentityProcess.IsSha256(observedSourceIdentity))
        {
            throw new InvalidDataException("observed map source identity is invalid");
        }
        List<MapArtifactCatalogEntry> matches = catalog.Entries
            .Where(entry => entry.SourceIdentitySha256 == observedSourceIdentity)
            .ToList();
        if (matches.Count == 0)
        {
            string supported = string.Join(", ", catalog.Entries
                .Select(entry => entry.SourceIdentitySha256).Distinct().OrderBy(value => value));
            throw new InvalidDataException(
                $"unsupported map source identity: observed {observedSourceIdentity}; "
                + $"supported {supported}. Restore supported retail DATs or use an offline "
                + "artifact declared for this exact identity.");
        }
        if (matches.Count != 1)
        {
            throw new InvalidDataException(
                $"ambiguous map artifact catalog: {matches.Count} entries declare source "
                + observedSourceIdentity);
        }
        string effectiveCatalogSource = string.IsNullOrEmpty(catalog.ResolvedSource)
            ? catalogSource
            : catalog.ResolvedSource;
        return ResolveManifestSource(effectiveCatalogSource, matches[0].Manifest);
    }

    private static void ValidateCatalog(MapArtifactCatalog catalog)
    {
        if (catalog.Schema != CatalogSchema || catalog.AssetId != MapArtifactDownloader.AssetId)
        {
            throw new InvalidDataException("unsupported map artifact catalog schema or asset id");
        }
        if (catalog.Entries is null
            || catalog.Entries.Count == 0
            || catalog.Entries.Count > MaximumCatalogEntries)
        {
            throw new InvalidDataException("map artifact catalog entry count is outside bounds");
        }
        foreach (MapArtifactCatalogEntry entry in catalog.Entries)
        {
            if (entry is null
                || !MapSourceIdentityProcess.IsSha256(entry.SourceIdentitySha256)
                || string.IsNullOrWhiteSpace(entry.Manifest)
                || entry.Manifest.Length > MapArtifactDownloader.MaximumUrlCharacters)
            {
                throw new InvalidDataException("map artifact catalog entry is invalid");
            }
        }
    }

    private static string ResolveManifestSource(string catalogSource, string manifest)
    {
        if (TryRemoteUri(catalogSource, out Uri catalogUri))
        {
            Uri resolved = new(catalogUri, manifest);
            RequireTrustworthyUri(resolved);
            if (catalogUri.Scheme == Uri.UriSchemeHttps && resolved.Scheme != Uri.UriSchemeHttps)
            {
                throw new InvalidDataException("HTTPS map catalog cannot select a non-HTTPS manifest");
            }
            return resolved.AbsoluteUri;
        }
        if (TryRemoteUri(manifest, out Uri remoteManifest))
        {
            RequireTrustworthyUri(remoteManifest);
            return remoteManifest.AbsoluteUri;
        }
        string catalogPath = Path.GetFullPath(catalogSource);
        string parent = Path.GetDirectoryName(catalogPath)
            ?? throw new InvalidDataException("map catalog path has no parent");
        if (Path.IsPathRooted(manifest))
        {
            throw new InvalidDataException(
                "local map catalog manifest must be relative to the catalog directory");
        }
        string localResolved = Path.GetFullPath(Path.Combine(parent, manifest));
        string containedRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(parent))
            + Path.DirectorySeparatorChar;
        if (!localResolved.StartsWith(containedRoot, StringComparison.OrdinalIgnoreCase))
        {
            throw new InvalidDataException(
                "local map catalog manifest escapes the catalog directory");
        }
        return localResolved;
    }

    private static bool TryRemoteUri(string value, out Uri uri)
    {
        if (Uri.TryCreate(value, UriKind.Absolute, out Uri? candidate)
            && (candidate.Scheme == Uri.UriSchemeHttps
                || candidate.Scheme == Uri.UriSchemeHttp))
        {
            uri = candidate;
            return true;
        }
        uri = null!;
        return false;
    }

    private static void RequireTrustworthyUri(Uri uri)
    {
        if (uri.Scheme == Uri.UriSchemeHttps)
        {
            return;
        }
        if (uri.Scheme == Uri.UriSchemeHttp && IPAddress.TryParse(uri.Host, out IPAddress? address)
            && IPAddress.IsLoopback(address))
        {
            return;
        }
        throw new InvalidDataException("map catalog and manifest URLs require HTTPS");
    }

    private static void RequireTrustworthyResponse(Uri original, Uri? final)
    {
        if (final is null)
        {
            throw new InvalidDataException("map catalog response has no final URL");
        }
        RequireTrustworthyUri(final);
        if (original.Scheme == Uri.UriSchemeHttps && final.Scheme != Uri.UriSchemeHttps)
        {
            throw new InvalidDataException("HTTPS map catalog redirected to a non-HTTPS URL");
        }
    }

    private static async Task<byte[]> ReadBoundedAsync(
        Stream stream, int maximumBytes, CancellationToken cancellationToken)
    {
        using MemoryStream output = new();
        byte[] buffer = new byte[1 << 16];
        while (true)
        {
            int count = await stream.ReadAsync(buffer, cancellationToken);
            if (count == 0)
            {
                return output.ToArray();
            }
            if (output.Length + count > maximumBytes)
            {
                throw new InvalidDataException("map artifact catalog exceeds 1 MiB");
            }
            output.Write(buffer, 0, count);
        }
    }
}
