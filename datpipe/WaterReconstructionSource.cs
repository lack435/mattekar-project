using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Emits the bounded source stream consumed by the ADR 0031 P1 reconstruction
/// producer. The stream contains only landblocks with source-authored type 0x10
/// vertices. Missing landblocks remain absent/Unknown; TerrainBaker's default
/// ocean fill is never treated as source evidence.
/// </summary>
internal static class WaterReconstructionSource
{
    public const string ManifestSchema = "mattekar.water-reconstruction-source.v1";

    private const uint Magic = 0x53574341; // ACWS
    private const ushort Major = 1;
    private const ushort Minor = 0;
    private const int HeaderBytes = 168;
    private const int ControlResolution = 128;
    private const int VertexDimension = 9;
    private const int VertexCount = VertexDimension * VertexDimension;
    private const int VertexRecordBytes = 8;
    private const int BlockPrefixBytes = 8;
    private const int BlockRecordBytes = BlockPrefixBytes +
        VertexCount * VertexRecordBytes +
        ControlResolution * ControlResolution;
    private const int WaterType = 0x10;
    private const string SourceDomain = "MATTEKAR-WATER-SOURCE-CORPUS-V1";
    private const string ExtractorRevision =
        "adr-0031-p1-acws-v1-control-128-terrain-baker-indexed-strict-alpha-v2";

    public static int Export(string outDir)
    {
        var cellDat = Dats.Cell
            ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        DatRegion region = Dats.Portal.Get<DatRegion>(0x13000000);
        if (region.LandHeightTable.Count != 256 ||
            region.LandHeightTable.Any(value => !float.IsFinite(value)))
        {
            throw new InvalidDataException("region height table must contain 256 finite values");
        }

        uint[] allLandblockIds = cellDat.Ids
            .Where(id => (id & 0xFFFF) == 0xFFFF)
            .OrderBy(id => id)
            .ToArray();
        uint[] sourceLandblockIds = allLandblockIds
            .Where(ContainsSourceWater)
            .ToArray();

        string landblockRecordHash = HashRecords(
            "cell-landblock", allLandblockIds, cell: true);
        string regionRecordHash = HashRecords(
            "portal-region", new uint[] { 0x13000000 }, cell: false);
        byte[] payload = BuildPayload(sourceLandblockIds, region.LandHeightTable);
        byte[] payloadHash = SHA256.HashData(payload);
        byte[] extractorHash = SHA256.HashData(Encoding.ASCII.GetBytes(ExtractorRevision));

        Directory.CreateDirectory(outDir);
        string dataPath = Path.Combine(outDir, "water_reconstruction_source_v1.acws");
        WriteStreamAtomic(
            dataPath,
            sourceLandblockIds.Length,
            Convert.FromHexString(landblockRecordHash),
            Convert.FromHexString(regionRecordHash),
            payloadHash,
            extractorHash,
            payload);

        byte[] fileBytes = File.ReadAllBytes(dataPath);
        var manifest = new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["block_count"] = sourceLandblockIds.Length,
            ["block_record_bytes"] = BlockRecordBytes,
            ["control_resolution"] = ControlResolution,
            ["extractor_revision"] = ExtractorRevision,
            ["extractor_sha256"] = Convert.ToHexString(extractorHash).ToLowerInvariant(),
            ["file_bytes"] = fileBytes.Length,
            ["file_sha256"] = Convert.ToHexString(SHA256.HashData(fileBytes)).ToLowerInvariant(),
            ["landblock_record_set_sha256"] = landblockRecordHash,
            ["path"] = Path.GetFileName(dataPath),
            ["payload_sha256"] = Convert.ToHexString(payloadHash).ToLowerInvariant(),
            ["region_record_set_sha256"] = regionRecordHash,
            ["schema"] = ManifestSchema,
            ["source_rule"] = "only source-authored landblocks containing raw type-0x10 vertices; absent is Unknown",
        };
        string manifestPath = Path.Combine(outDir, "water_reconstruction_source_v1.json");
        CharacterPresentationInventory.WriteJsonAtomic(
            manifestPath, manifest, "water reconstruction source manifest");
        Console.WriteLine(
            $"export-water-reconstruction-source: {sourceLandblockIds.Length} blocks, " +
            $"{fileBytes.Length} bytes -> {dataPath}");
        return 0;
    }

    public static int SelfTest()
    {
        if (Coverage(0x10, 0x10, 17) != 255 ||
            Coverage(1, 2, 17) != 0 ||
            Coverage(0x10, 2, 17) != 238 ||
            Coverage(2, 0x10, 17) != 17)
        {
            throw new InvalidDataException("water coverage partition is not canonical");
        }
        if (BlockRecordBytes != 17040 || HeaderBytes % 8 != 0 ||
            BlockRecordBytes % 8 != 0)
        {
            throw new InvalidDataException("ACWS records are not naturally aligned");
        }
        Console.WriteLine("water-reconstruction-source-self-test: PASS");
        return 0;
    }

    private static bool ContainsSourceWater(uint id)
    {
        DatLandblock cell = Dats.Cell!.Get<DatLandblock>(id);
        if (cell.Terrain.Count != VertexCount || cell.Height.Count != VertexCount)
        {
            throw new InvalidDataException($"surface landblock 0x{id >> 16:X4} has invalid dimensions");
        }
        return cell.Terrain.Any(value => DatLandblock.TerrainType(value) == WaterType);
    }

    private static byte[] BuildPayload(
        IReadOnlyList<uint> sourceLandblockIds,
        IReadOnlyList<float> heightTable)
    {
        using var stream = new MemoryStream(
            checked(sourceLandblockIds.Count * BlockRecordBytes));
        using var writer = new BinaryWriter(stream, Encoding.ASCII, leaveOpen: true);
        var baker = new TerrainBaker(ControlResolution, strictAlpha: true);
        foreach (uint id in sourceLandblockIds)
        {
            uint word = id >> 16;
            DatLandblock cell = Dats.Cell!.Get<DatLandblock>(id);
            (byte[] indices, byte[] weights) = baker.BakeBlockControl(
                word, ControlResolution);
            writer.Write(word);
            writer.Write(0u);
            for (int index = 0; index < VertexCount; ++index)
            {
                ushort terrain = cell.Terrain[index];
                int heightCentimeters = checked((int)Math.Round(
                    heightTable[cell.Height[index]] * 100.0,
                    MidpointRounding.AwayFromZero));
                writer.Write(terrain);
                writer.Write(heightCentimeters);
                writer.Write((ushort)0);
            }
            for (int texel = 0; texel < ControlResolution * ControlResolution; ++texel)
            {
                int offset = texel * 4;
                writer.Write(Coverage(
                    indices[offset], indices[offset + 1], weights[offset]));
            }
        }
        writer.Flush();
        if (stream.Length != checked((long)sourceLandblockIds.Count * BlockRecordBytes))
        {
            throw new InvalidDataException("ACWS payload length is not canonical");
        }
        return stream.ToArray();
    }

    private static byte Coverage(int baseType, int overlayType, int blend)
    {
        bool baseWater = baseType == WaterType;
        bool overlayWater = overlayType == WaterType;
        if (baseWater == overlayWater)
        {
            return baseWater ? byte.MaxValue : (byte)0;
        }
        return checked((byte)(baseWater ? byte.MaxValue - blend : blend));
    }

    private static void WriteStreamAtomic(
        string path,
        int blockCount,
        byte[] landblockHash,
        byte[] regionHash,
        byte[] payloadHash,
        byte[] extractorHash,
        byte[] payload)
    {
        string temporary = path + ".tmp";
        using (var stream = new FileStream(
            temporary, FileMode.Create, FileAccess.Write, FileShare.None))
        using (var writer = new BinaryWriter(stream, Encoding.ASCII))
        {
            writer.Write(Magic);
            writer.Write(Major);
            writer.Write(Minor);
            writer.Write(HeaderBytes);
            writer.Write(checked((ulong)(HeaderBytes + payload.Length)));
            writer.Write(ControlResolution);
            writer.Write(blockCount);
            writer.Write(BlockRecordBytes);
            writer.Write(0u);
            writer.Write(landblockHash);
            writer.Write(regionHash);
            writer.Write(payloadHash);
            writer.Write(extractorHash);
            writer.Write(0u);
            if (stream.Position != HeaderBytes)
            {
                throw new InvalidDataException("ACWS header length is not canonical");
            }
            writer.Write(payload);
            stream.Flush(flushToDisk: true);
        }
        File.Move(temporary, path, overwrite: true);
    }

    private static string HashRecords(
        string domain,
        IReadOnlyList<uint> ids,
        bool cell)
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(Encoding.ASCII.GetBytes(SourceDomain + "/" + domain + "\0"));
        Span<byte> integer = stackalloc byte[4];
        foreach (uint id in ids)
        {
            byte[] record = (cell ? Dats.Cell! : Dats.Portal).TryReadBytes(id)
                ?? throw new InvalidDataException($"DAT record 0x{id:X8} disappeared during export");
            BinaryPrimitives.WriteUInt32LittleEndian(integer, id);
            hash.AppendData(integer);
            BinaryPrimitives.WriteUInt32LittleEndian(integer, checked((uint)record.Length));
            hash.AppendData(integer);
            hash.AppendData(record);
        }
        return Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
    }
}
