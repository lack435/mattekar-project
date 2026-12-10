using System.Security.Cryptography;
using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Emits a compact, deterministic retail sample bundle for the independent ACTX
/// quality scorer. Selection covers every observed source-format, encoded-format,
/// dimension, and alpha-behavior stratum without making the encoder grade itself.
/// </summary>
internal static class RuntimeTextureQualitySamples
{
    private const string Contract = "mattekar.runtime-texture-quality-samples.v1";

    private sealed record Candidate(
        uint SourceId,
        int Width,
        int Height,
        string SourceFormat,
        bool Srgb,
        RuntimeTexturePixelFormat PixelFormat,
        string DimensionClass,
        string AlphaClass);

    internal static int Export(string outDir, int limit)
    {
        var highResolutionIds = Dats.HighRes is { } highResolution
            ? highResolution.Ids.AsEnumerable()
            : Enumerable.Empty<uint>();
        IEnumerable<uint> ids = Dats.Portal.Ids
            .Concat(highResolutionIds)
            .Where(id => (id >> 24) == 0x06)
            .Distinct()
            .OrderBy(id => id);
        if (limit > 0)
        {
            ids = ids.Take(limit);
        }

        var candidates = new SortedDictionary<string, List<Candidate>>(StringComparer.Ordinal);
        var failures = new List<string>();
        var scanned = 0;
        foreach (var sourceId in ids)
        {
            try
            {
                var decoded = RuntimeContentArchive.ReadTextureBitmap(sourceId);
                using var bitmap = decoded.Bitmap;
                var bgra8 = RuntimeTextureCodec.NormalizeBgra8(bitmap);
                var pixelFormat = RuntimeTextureCodec.SelectPixelFormat(
                    bitmap.Width, bitmap.Height, bgra8);
                var dimensionClass = DimensionClass(bitmap.Width, bitmap.Height);
                var alphaClass = AlphaClass(bgra8);
                var stratum = $"{decoded.SourceFormat}/{pixelFormat}/{dimensionClass}/{alphaClass}";
                if (!candidates.TryGetValue(stratum, out var stratumCandidates))
                {
                    stratumCandidates = new List<Candidate>();
                    candidates.Add(stratum, stratumCandidates);
                }
                stratumCandidates.Add(new Candidate(
                    sourceId, bitmap.Width, bitmap.Height, decoded.SourceFormat.ToString(),
                    decoded.Srgb, pixelFormat, dimensionClass, alphaClass));
                ++scanned;
            }
            catch (Exception exception) when (exception is not OutOfMemoryException)
            {
                failures.Add($"0x{sourceId:X8}: {exception.Message}");
            }
        }
        if (candidates.Count == 0)
        {
            throw new InvalidDataException("runtime texture quality scan found no usable strata");
        }

        Directory.CreateDirectory(outDir);
        var sampleDir = Path.Combine(outDir, "runtime-texture-quality-samples");
        Directory.CreateDirectory(sampleDir);
        var rows = new List<object>();
        foreach (var (stratum, stratumCandidates) in candidates)
        {
            var positions = new[] { 0, (stratumCandidates.Count - 1) / 2, stratumCandidates.Count - 1 }
                .Distinct();
            foreach (var position in positions)
            {
                var candidate = stratumCandidates[position];
                var decoded = RuntimeContentArchive.ReadTextureBitmap(candidate.SourceId);
                using var bitmap = decoded.Bitmap;
                var bgra8 = RuntimeTextureCodec.NormalizeBgra8(bitmap);
                var encoded = RuntimeTextureCodec.Encode(bitmap, decoded.Srgb);
                var stem = $"0x{candidate.SourceId:X8}";
                var sourceName = $"{stem}.bgra8";
                var encodedName = $"{stem}.actx";
                File.WriteAllBytes(Path.Combine(sampleDir, sourceName), bgra8);
                File.WriteAllBytes(Path.Combine(sampleDir, encodedName), encoded.Payload);
                rows.Add(new
                {
                    source_id = stem,
                    stratum,
                    stratum_position = position == 0 ? "first" :
                        position == stratumCandidates.Count - 1 ? "last" : "middle",
                    width = candidate.Width,
                    height = candidate.Height,
                    source_format = candidate.SourceFormat,
                    srgb = candidate.Srgb,
                    pixel_format = candidate.PixelFormat.ToString(),
                    dimension_class = candidate.DimensionClass,
                    alpha_class = candidate.AlphaClass,
                    source_file = sourceName,
                    source_sha256 = Convert.ToHexStringLower(SHA256.HashData(bgra8)),
                    actx_file = encodedName,
                    actx_sha256 = Convert.ToHexStringLower(SHA256.HashData(encoded.Payload)),
                });
            }
        }

        var manifestPath = Path.Combine(outDir, "runtime-texture-quality-samples.json");
        File.WriteAllText(manifestPath, JsonSerializer.Serialize(new
        {
            schema = 1,
            contract = Contract,
            scanned_count = scanned,
            failure_count = failures.Count,
            failures,
            sample_directory = Path.GetFileName(sampleDir),
            stratum_count = candidates.Count,
            sample_count = rows.Count,
            samples = rows,
        }, new JsonSerializerOptions { WriteIndented = true }) + "\n");
        if (failures.Count != 0)
        {
            throw new InvalidDataException(
                $"runtime texture quality scan rejected {failures.Count:N0} records; see {manifestPath}");
        }
        Console.WriteLine($"export-runtime-texture-quality-samples: scanned={scanned:N0} " +
                          $"strata={candidates.Count:N0} samples={rows.Count:N0} -> {manifestPath}");
        return 0;
    }

    private static string DimensionClass(int width, int height)
    {
        var largest = Math.Max(width, height);
        return largest switch
        {
            <= 16 => "tiny",
            <= 64 => "small",
            <= 256 => "medium",
            _ => "large",
        };
    }

    private static string AlphaClass(ReadOnlySpan<byte> bgra8)
    {
        var hasZero = false;
        var hasOpaque = false;
        var hasIntermediate = false;
        for (var offset = 3; offset < bgra8.Length; offset += 4)
        {
            switch (bgra8[offset])
            {
                case 0: hasZero = true; break;
                case 255: hasOpaque = true; break;
                default: hasIntermediate = true; break;
            }
        }
        if (!hasZero && !hasIntermediate)
        {
            return "opaque";
        }
        if (!hasIntermediate && hasZero && hasOpaque)
        {
            return "binary";
        }
        return "smooth";
    }
}
