using System.IO;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace ACSetupWizard;

/// <summary>Reuse a retail map observation when the current cookless run has hashed
/// the same DATs, patches and DatPipe as the run that observed it.</summary>
internal sealed class MapSourceIdentityCache(
    IMapSourceIdentityProvider source, string cacheDirectory, string fingerprint,
    MapSourceIdentityCache.InputSnapshot? beforeProcessor, Action<string> log)
    : IMapSourceIdentityProvider
{
    internal const string CacheFileName = "retail-map-source-v1.json";
    private const int MaximumCacheBytes = 1 << 20;

    internal readonly record struct InputStamp(string Path, long Length, DateTime Written);
    internal sealed record InputSnapshot(bool IncludesLastServerOverlay, InputStamp[] Stamps);
    private sealed record CacheEntry(string Fingerprint, MapSourceObservation Observation);

    public async Task<MapSourceObservation> ComputeAsync(string datDirectory, CancellationToken ct)
    {
        ct.ThrowIfCancellationRequested();
        string path = Path.Combine(cacheDirectory, CacheFileName);
        bool unchanged = InputsUnchanged(datDirectory);
        if (unchanged && Read(path) is { } entry && entry.Fingerprint == fingerprint)
        {
            log("[wizard] map: reused retail source observation for the verified export inputs");
            return entry.Observation;
        }
        MapSourceObservation observation = await source.ComputeAsync(datDirectory, ct);
        if (unchanged && InputsUnchanged(datDirectory))
        {
            try
            {
                PlayerLayout.WriteAtomically(path,
                    JsonSerializer.SerializeToUtf8Bytes(new CacheEntry(fingerprint, observation)));
            }
            catch (Exception error) when (error is IOException or UnauthorizedAccessException)
            {
                log($"[wizard] map: could not cache source observation: {error.Message}");
            }
        }
        return observation;
    }

    private bool InputsUnchanged(string datDirectory) =>
        beforeProcessor is not null
        && CaptureInputs(datDirectory, cacheDirectory, beforeProcessor.IncludesLastServerOverlay) is { } current
        && beforeProcessor.Stamps.SequenceEqual(current.Stamps);

    // These stamps guard against an input changing after the processor took its
    // SHA-256 fingerprint. The stamps are never used as a cache key across runs.
    internal static InputSnapshot? CaptureInputs(string datDirectory, string cacheDirectory,
        bool includeLastServerOverlay)
    {
        try
        {
            IEnumerable<string> paths = Directory.EnumerateFiles(datDirectory, "client_*.dat");
            if (includeLastServerOverlay)
            {
                paths = paths.Append(Path.Combine(cacheDirectory, "dat-overlay", "last-server"));
                if (MapSourceIdentityProcess.LastServerOverlay(cacheDirectory) is string overlay)
                {
                    paths = paths.Concat(Directory.EnumerateFiles(overlay, "*.ovl"));
                }
            }
            InputStamp[] stamps = paths.Order(StringComparer.OrdinalIgnoreCase).Select(path =>
            {
                FileInfo info = new(path);
                return info.Exists
                    ? new InputStamp(info.FullName, info.Length, info.LastWriteTimeUtc)
                    : new InputStamp(info.FullName, -1, DateTime.MinValue);
            }).ToArray();
            return new InputSnapshot(includeLastServerOverlay, stamps);
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private static CacheEntry? Read(string path)
    {
        try
        {
            using FileStream stream = File.OpenRead(path);
            if (stream.Length > MaximumCacheBytes)
            {
                return null;
            }
            CacheEntry? entry = JsonSerializer.Deserialize<CacheEntry>(stream);
            if (entry?.Observation is not { } observation || !MapSourceIdentityProcess.IsObservation(observation))
            {
                return null;
            }
            byte[] canonicalBasis = Encoding.ASCII.GetBytes(observation.Basis.GetRawText() + "\n");
            return observation.SourceIdentitySha256 == Convert.ToHexStringLower(SHA256.HashData(canonicalBasis))
                ? entry
                : null;
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or JsonException)
        {
            return null;
        }
    }
}
