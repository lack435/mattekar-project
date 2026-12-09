using System.Buffers.Binary;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Computes the ADR 0026 map-source identity directly from retail DAT records.
/// It produces no ACTW/ACTC/ACPL/ACMF exports and performs no map cook.
/// </summary>
internal static class MapSourceIdentity
{
    public const string ObservationSchema = "mattekar.map-source-observation.v1";
    public const string SourceSchema = "mattekar.map-source-identity.v1";
    private const string Normalization =
        "little-endian consumed record ids and normalized payloads, version 1";
    private const int VertexDim = 9;
    private const int VertexCount = VertexDim * VertexDim;
    private const int ControlResolution = 128;

    public static int PrintObservation()
    {
        Dictionary<string, object> observation = Compute();
        Console.WriteLine(JsonSerializer.Serialize(observation));
        return 0;
    }

    public static int PrintTerrainIdentity()
    {
        var (_, terrain, control) = ComputeTerrain();
        Console.WriteLine($"{terrain}-{control}");
        return 0;
    }

    private static (List<uint> Words, string Terrain, string Control) ComputeTerrain()
    {
        var cellDat = Dats.Cell
            ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        var region = Dats.Portal.Get<DatRegion>(0x13000000);
        List<uint> words = cellDat.Ids
            .Where(key => (key & 0xFFFF) == 0xFFFF)
            .Select(key => key >> 16)
            .OrderBy(word => word)
            .ToList();
        if (words.Count == 0)
        {
            throw new InvalidDataException("retail DAT contains no surface terrain records");
        }
        foreach (uint word in words)
        {
            if ((word >> 8) > 254 || (word & 0xFF) > 254)
            {
                throw new InvalidDataException($"surface landblock 0x{word:X4} is outside 0..254");
            }
        }

        string terrainDigest = HashTerrainRecords(words, region.LandHeightTable);
        string controlDigest = HashControlRecords(words);
        return (words, terrainDigest, controlDigest);
    }

    public static Dictionary<string, object> Compute()
    {
        var (words, terrainDigest, controlDigest) = ComputeTerrain();
        var cellDat = Dats.Cell ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        (string placementDigest, int placementBlocks, int placementCount) =
            HashPlacementRecords(cellDat.Ids);
        List<BuildingFootprint> footprints = BuildingFootprints.ReadWorld();

        var recordSets = new List<SortedDictionary<string, object>>
        {
            RecordSet("portal-region-and-cell-terrain", words.Count + 1, terrainDigest),
            RecordSet("derived-control-records", words.Count, controlDigest),
            RecordSet("cell-static-placement-records", placementBlocks, placementDigest),
            RecordSet("building-model-footprints", footprints.Count, HashFootprintRecords(footprints)),
        };
        var basis = new SortedDictionary<string, object>
        {
            ["normalization"] = Normalization,
            ["record_sets"] = recordSets,
            ["schema"] = SourceSchema,
        };
        string sourceIdentity = Sha256Ascii(JsonSerializer.Serialize(basis) + "\n");
        return new Dictionary<string, object>
        {
            ["schema"] = ObservationSchema,
            ["sourceIdentitySha256"] = sourceIdentity,
            ["basis"] = basis,
            ["world"] = new Dictionary<string, object>
            {
                ["landblockCount"] = words.Count,
                ["placementCount"] = placementCount,
                ["vertexDim"] = VertexDim,
                ["cellSizeM"] = 24.0,
                ["controlResolution"] = ControlResolution,
            },
        };
    }

    private static string HashTerrainRecords(IReadOnlyList<uint> words, IReadOnlyList<float> heights)
    {
        if (heights.Count != 256 || heights.Any(value => !float.IsFinite(value)))
        {
            throw new InvalidDataException("region height table must contain 256 finite values");
        }
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData("ACTW-NORMALIZED-RECORDS-V1\0"u8);
        AppendUInt32(hash, 0x13000000);
        byte[] heightBytes = new byte[heights.Count * sizeof(float)];
        for (int index = 0; index < heights.Count; ++index)
        {
            BinaryPrimitives.WriteInt32LittleEndian(
                heightBytes.AsSpan(index * sizeof(float), sizeof(float)),
                BitConverter.SingleToInt32Bits(heights[index]));
        }
        AppendUInt32(hash, (uint)heightBytes.Length);
        hash.AppendData(heightBytes);

        byte[] payload = new byte[VertexCount + VertexCount * sizeof(ushort)];
        foreach (uint word in words)
        {
            DatLandblock cell = Dats.Cell!.Get<DatLandblock>(
                (word << 16) | 0xFFFF);
            if (cell.Height.Count != VertexCount || cell.Terrain.Count != VertexCount)
            {
                throw new InvalidDataException($"surface landblock 0x{word:X4} has invalid dimensions");
            }
            for (int index = 0; index < VertexCount; ++index)
            {
                payload[index] = cell.Height[index];
                BinaryPrimitives.WriteUInt16LittleEndian(
                    payload.AsSpan(VertexCount + index * sizeof(ushort), sizeof(ushort)),
                    cell.Terrain[index]);
            }
            AppendUInt32(hash, (word << 16) | 0xFFFF);
            AppendUInt32(hash, (uint)payload.Length);
            hash.AppendData(payload);
        }
        return Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
    }

    private static string HashControlRecords(IReadOnlyList<uint> words)
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData("ACTC-NORMALIZED-RECORDS-V1\0"u8);
        TerrainBaker baker = new();
        byte[] indexRg = new byte[ControlResolution * ControlResolution * 2];
        byte[] weightRg = new byte[indexRg.Length];
        using MemoryStream compressed = new(indexRg.Length * 2);
        foreach (uint word in words)
        {
            (byte[] index, byte[] weight) = baker.BakeBlockControl(word, ControlResolution);
            PackRg(index, indexRg);
            PackRg(weight, weightRg);
            AppendUInt16(hash, (ushort)word);
            if (IsUniform(indexRg) && IsUniform(weightRg))
            {
                hash.AppendData(new byte[]
                {
                    0, indexRg[0], indexRg[1], weightRg[0], weightRg[1],
                });
                continue;
            }

            hash.AppendData(new byte[] { 1 });
            compressed.SetLength(0);
            compressed.Position = 0;
            using (var zlib = new ZLibStream(
                       compressed, CompressionLevel.Optimal, leaveOpen: true))
            {
                zlib.Write(indexRg);
                zlib.Write(weightRg);
            }
            int length = checked((int)compressed.Length);
            AppendUInt32(hash, (uint)length);
            hash.AppendData(compressed.GetBuffer().AsSpan(0, length));
        }
        return Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
    }

    public static int ExportPlacements(string outputDirectory)
    {
        var cell = Dats.Cell ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        var blocks = new SortedDictionary<string, List<ScenePlacement>>(StringComparer.Ordinal);
        foreach (var (word, placements) in ReadMapPlacements(cell.Ids))
        {
            blocks.Add($"0x{word:X4}", placements);
        }
        Directory.CreateDirectory(outputDirectory);
        string path = Path.Combine(outputDirectory, "landblock_objects.bin");
        long bytes = PlacementBin.WriteScene(path, blocks);
        Console.WriteLine($"map placements: {blocks.Count:N0} landblocks, {bytes:N0} bytes");
        return 0;
    }

    private static IEnumerable<(uint Word, List<ScenePlacement> Placements)> ReadMapPlacements(
        IEnumerable<uint> cellFileIds)
    {
        var words = cellFileIds
            .Where(key => (key & 0xFFFF) == 0xFFFE)
            .Select(key => key >> 16)
            .Where(word => (word >> 8) <= 254 && (word & 0xFF) <= 254)
            .OrderBy(word => word);
        foreach (uint word in words)
        {
            List<ScenePlacement>? placements = LandblockObjects.ReadLandblock(word);
            if (placements is not null && placements.Count != 0)
            {
                ValidatePlacements(word, placements);
                PlacementBin.AssignStableIds(placements);
                yield return (word, placements);
            }
        }
    }

    private static (string Digest, int BlockCount, int PlacementCount) HashPlacementRecords(
        IEnumerable<uint> cellFileIds)
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData("ACPL-NORMALIZED-RECORDS-V1\0"u8);
        using MemoryStream payload = new();
        using BinaryWriter writer = new(payload, Encoding.ASCII, leaveOpen: true);
        int blockCount = 0;
        int placementCount = 0;
        foreach (var (word, placements) in ReadMapPlacements(cellFileIds))
        {
            payload.SetLength(0);
            payload.Position = 0;
            foreach (ScenePlacement placement in placements)
            {
                PlacementBin.WritePlacement(writer, placement);
            }
            writer.Flush();
            int length = checked((int)payload.Length);
            AppendUInt32(hash, (word << 16) | 0xFFFE);
            AppendUInt32(hash, (uint)length);
            hash.AppendData(payload.GetBuffer().AsSpan(0, length));
            blockCount++;
            placementCount = checked(placementCount + placements.Count);
        }
        return (Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant(),
            blockCount, placementCount);
    }

    private static string HashFootprintRecords(IReadOnlyList<BuildingFootprint> footprints)
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData("ACMF-NORMALIZED-RECORDS-V1\0"u8);
        foreach (BuildingFootprint footprint in footprints)
        {
            byte[] payload = BuildingFootprints.Payload(footprint);
            AppendUInt32(hash, footprint.ModelId);
            AppendUInt32(hash, (uint)payload.Length);
            hash.AppendData(payload);
        }
        return Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
    }

    private static void ValidatePlacements(uint word, IReadOnlyList<ScenePlacement> placements)
    {
        for (int index = 0; index < placements.Count; ++index)
        {
            ScenePlacement placement = placements[index];
            bool finite = placement.pos.Length == 3
                && placement.rot.Length == 4
                && placement.pos.All(float.IsFinite)
                && placement.rot.All(float.IsFinite)
                && float.IsFinite(placement.scale);
            byte modelType = (byte)(placement.ModelId >> 24);
            if (!finite
                || modelType is not (0x01 or 0x02)
                || placement.scale <= 0
                || placement.scale > 100)
            {
                throw new InvalidDataException(
                    $"static placement {index} in 0x{word:X4} has invalid model/transform/scale");
            }
        }
    }

    private static SortedDictionary<string, object> RecordSet(
        string domain, int recordCount, string sha256) => new()
    {
        ["domain"] = domain,
        ["record_count"] = recordCount,
        ["sha256"] = sha256,
    };

    private static void PackRg(byte[] rgba, byte[] rg)
    {
        if (rgba.Length != rg.Length * 2)
        {
            throw new InvalidDataException("terrain control plane has an unexpected length");
        }
        for (int source = 0, target = 0; target < rg.Length; source += 4, target += 2)
        {
            rg[target] = rgba[source];
            rg[target + 1] = rgba[source + 1];
        }
    }

    private static bool IsUniform(byte[] values)
    {
        for (int index = 2; index < values.Length; index += 2)
        {
            if (values[index] != values[0] || values[index + 1] != values[1])
            {
                return false;
            }
        }
        return true;
    }

    private static void AppendUInt16(IncrementalHash hash, ushort value)
    {
        Span<byte> bytes = stackalloc byte[sizeof(ushort)];
        BinaryPrimitives.WriteUInt16LittleEndian(bytes, value);
        hash.AppendData(bytes);
    }

    private static void AppendUInt32(IncrementalHash hash, uint value)
    {
        Span<byte> bytes = stackalloc byte[sizeof(uint)];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, value);
        hash.AppendData(bytes);
    }

    private static string Sha256Ascii(string value) =>
        Convert.ToHexString(SHA256.HashData(Encoding.ASCII.GetBytes(value))).ToLowerInvariant();
}
