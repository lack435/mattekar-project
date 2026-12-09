using System.Buffers.Binary;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Emits the bounded, source-bound ADR 0030 P1A production slice. The stream
/// contains four reviewed real-DAT center landblocks plus their complete Moore
/// rings, exact terrain vertices, conservative road/water cells, transformed
/// triangle footprints for static/building placements, and certified bounds
/// for every referenced model.
/// </summary>
internal static class BiomeProductionSource
{
    public const string ManifestSchema = "mattekar.biome-production-source.v1";

    private const uint Magic = 0x53424341; // ACBS
    private const ushort Major = 1;
    private const ushort Minor = 0;
    private const int HeaderBytes = 280;
    private const int VertexDimension = 9;
    private const int VertexCount = VertexDimension * VertexDimension;
    private const int BlockRecordBytes = 728;
    private const int BoundRecordBytes = 88;
    // ACBS block flag mirrored in tools/biome/production_common_v1.py.
    private const uint SourceMissing = 1u << 1;
    private const int MaximumWorldLandblocks = 255 * 255;
    private const float BlockMeters = 192.0f;
    private const float CellMeters = 24.0f;
    internal const float ClearanceMaximumXYReachMeters = BlockMeters - CellMeters;
    private const string ExtractorRevision =
        "adr-0030-p1a-acbs-v1-triangle-footprints-circle-bounds-proof-rings";
    // Frozen opaque header values (tools/biome/_contracts_layout.py), never recomputed: the
    // identities of the retired ADR 0030 P0-A source inventory, kept because the biome bake
    // keys its output on them.
    private const string SourceIdentity =
        "20e1b14b749dec23c147bf95815353f9638c20778d30da08dd32edb1d908db20";
    private const string SourceReportIdentity =
        "f6520878161236909d060850a9c8674b4807355d81621b51c6f28aa5280d654c";
    private const string RetailSceneryIdentity =
        "63ea8a8936449824d356be4d207caf2091cd09d507335f9c32aa267c3f615796";
    private const string StaticPlacementIdentity =
        "21d1baa256eadc6c8d043df4144ea60cea4fc6600afc2c1c05d9630355b68967";

    internal static readonly uint[] CenterWords = new uint[]
          { 0x0F5A, 0x201C, 0x201D, 0x201E, 0x211C, 0x211D, 0x211E, 0x21C0,
            0x221C, 0x221D, 0x221E, 0x26F0, 0xA9B3, 0xA9B4, 0xADAC, 0xADAD, 0xADAE, 0xAEAC,
            0xAEAD, 0xAEAE, 0xAFAC, 0xAFAD, 0xAFAE, 0xB9EE, 0xB9EF, 0xBAEE, 0xBAEF, 0xC6A9 }
        .Concat(Enumerable.Range(0xB7, 5).SelectMany(x =>
            Enumerable.Range(0xEF, 5).Select(y => (uint)((x << 8) | y))))
        .Distinct().Order().ToArray();

    private readonly record struct Triangle(Vector3 A, Vector3 B, Vector3 C);

    private sealed class ModelGeometry
    {
        public required uint ModelId;
        public required List<Triangle> Triangles;
        public required byte[] SourceHash;
        public required int CenterXCentimeters;
        public required int CenterYCentimeters;
        public required int CenterZCentimeters;
        public required int MinimumZCentimeters;
        public required int MaximumZCentimeters;
        public required uint RadiusCentimeters;
        public required float MaximumXYReachMeters;
    }

    private sealed class BlockSource
    {
        public required uint Word;
        public DatLandblock? Cell;
        public ulong RoadMask;
        public ulong RawWaterMask;
        public ulong StaticMask;
        public ulong BuildingMask;
        public uint Flags;
        public byte[] Digest = Array.Empty<byte>();
    }

    internal readonly record struct ClearanceBlockProjection(
        uint Word,
        ulong RoadMask,
        ulong StaticMask,
        ulong BuildingMask,
        uint Flags);

    internal readonly record struct ClearancePlacementProjection(
        uint SourceWord,
        uint SourceKind,
        uint SourceOrdinal,
        uint ModelId,
        int StructuralPortalCount,
        byte[] PlacementSourceHash,
        byte[] ModelSourceHash,
        IReadOnlyDictionary<uint, ulong> TargetMasks);

    internal sealed class ClearanceProjectionResult
    {
        public required bool Complete { get; init; }
        public required byte[] InputHash { get; init; }
        public required IReadOnlyList<ClearanceBlockProjection> Blocks { get; init; }
        public required IReadOnlyList<ClearancePlacementProjection> Placements { get; init; }
        public required IReadOnlyList<string> Failures { get; init; }
        public required int SourceBlockCount { get; init; }
    }

    public static int Export(
        string outDir,
        IReadOnlyCollection<uint>? targetWords = null)
    {
        var cellDat = Dats.Cell
            ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        DatRegion region = Dats.Portal.Get<DatRegion>(0x13000000);
        if (region.LandHeightTable.Count != 256 ||
            region.LandHeightTable.Any(value => !float.IsFinite(value)))
        {
            throw new InvalidDataException("region height table must contain 256 finite values");
        }

        uint[] centers = targetWords is null
            ? CenterWords
            : ValidateRegionalTargets(targetWords);
        SortedSet<uint> words = ProofWords(centers);
        var blocks = new SortedDictionary<uint, BlockSource>();
        var missingWords = new List<uint>();
        foreach (uint word in words)
        {
            uint id = (word << 16) | 0xFFFF;
            if (!cellDat.Contains(id))
            {
                // Keep the ring row so downstream exclusion can fail closed for its dependants.
                blocks.Add(word, new BlockSource { Word = word, Flags = SourceMissing });
                missingWords.Add(word);
                continue;
            }
            DatLandblock cell = cellDat.Get<DatLandblock>(id);
            if (cell.Terrain.Count != VertexCount || cell.Height.Count != VertexCount)
            {
                throw new InvalidDataException($"landblock 0x{word:X4} has invalid dimensions");
            }
            var block = new BlockSource { Word = word, Cell = cell };
            CalculateTerrainMasks(cell, out block.RoadMask, out block.RawWaterMask);
            blocks.Add(word, block);
        }
        if (missingWords.Count > 0)
        {
            const int DisplayLimit = 8;
            string examples = string.Join(", ", missingWords.Take(DisplayLimit).Select(word => $"0x{word:X4}"));
            string suffix = missingWords.Count > DisplayLimit ? ", ..." : "";
            Console.Error.WriteLine(
                $"Warning: client_cell_1.dat is missing {missingWords.Count} biome proof landblock(s) " +
                $"({examples}{suffix}); biome dressing will be skipped in affected landblocks.");
        }

        var geometry = new SortedDictionary<uint, ModelGeometry>();
        foreach (BlockSource block in blocks.Values)
        {
            if (block.Cell is null)
            {
                continue;
            }
            uint word = block.Word;
            List<ScenePlacement> placements = LandblockObjects.ReadLandblock(word) ?? new();
            foreach (ScenePlacement placement in placements)
            {
                ModelGeometry model;
                try
                {
                    if (!geometry.TryGetValue(placement.ModelId, out model!))
                    {
                        model = ReadGeometry(placement.ModelId);
                        geometry.Add(placement.ModelId, model);
                    }
                    ProjectPlacement(blocks, word, placement, model);
                }
                catch (Exception exception) when (
                    exception is InvalidDataException or KeyNotFoundException)
                {
                    block.Flags |= 1u;
                    block.StaticMask = ulong.MaxValue;
                    if (placement.SourceKind == 0)
                    {
                        block.BuildingMask = ulong.MaxValue;
                    }
                    Console.Error.WriteLine(
                        $"biome source: fail closed 0x{word:X4}/0x{placement.ModelId:X8}: " +
                        exception.Message);
                }
            }
        }

        byte[] blockPayload = BuildBlockPayload(blocks.Values, region.LandHeightTable);
        byte[] boundPayload = BuildBoundPayload(geometry.Values);
        byte[] payload = new byte[checked(blockPayload.Length + boundPayload.Length)];
        blockPayload.CopyTo(payload, 0);
        boundPayload.CopyTo(payload, blockPayload.Length);
        byte[] payloadHash = SHA256.HashData(payload);
        byte[] extractorHash = SHA256.HashData(Encoding.ASCII.GetBytes(ExtractorRevision));
        byte[] meshCatalogHash = SHA256.HashData(boundPayload);

        Directory.CreateDirectory(outDir);
        string dataPath = Path.Combine(outDir, "biome_production_source_v1.acbs");
        WriteStreamAtomic(
            dataPath, blocks.Count, geometry.Count, payloadHash, extractorHash,
            meshCatalogHash, payload);
        byte[] fileBytes = File.ReadAllBytes(dataPath);

        var manifest = new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["block_count"] = blocks.Count,
            ["block_record_bytes"] = BlockRecordBytes,
            ["center_landblocks"] = centers.Select(word => $"0x{word:X4}").ToArray(),
            ["extractor_revision"] = ExtractorRevision,
            ["extractor_sha256"] = Convert.ToHexString(extractorHash).ToLowerInvariant(),
            ["file_bytes"] = fileBytes.Length,
            ["file_sha256"] = Convert.ToHexString(SHA256.HashData(fileBytes)).ToLowerInvariant(),
            ["mesh_catalog_sha256"] = Convert.ToHexString(meshCatalogHash).ToLowerInvariant(),
            ["model_bound_count"] = geometry.Count,
            ["model_bound_record_bytes"] = BoundRecordBytes,
            ["path"] = Path.GetFileName(dataPath),
            ["payload_sha256"] = Convert.ToHexString(payloadHash).ToLowerInvariant(),
            ["retail_scenery_identity_sha256"] = RetailSceneryIdentity,
            ["schema"] = ManifestSchema,
            ["source_identity_sha256"] = SourceIdentity,
            ["source_report_identity_sha256"] = SourceReportIdentity,
            ["static_placement_identity_sha256"] = StaticPlacementIdentity,
        };
        string manifestPath = Path.Combine(outDir, "biome_production_source_v1.json");
        CharacterPresentationInventory.WriteJsonAtomic(
            manifestPath, manifest, "biome production source manifest");
        Console.WriteLine(
            $"export-biome-production-source: {blocks.Count} blocks, {geometry.Count} bounds, " +
            $"{fileBytes.Length} bytes -> {dataPath}");
        return 0;
    }

    public static int SelfTest()
    {
        if (HeaderBytes % 8 != 0 || BlockRecordBytes % 8 != 0 || BoundRecordBytes % 8 != 0)
        {
            throw new InvalidDataException("ACBS record widths are not 8-byte multiples");
        }
        var crossing = new Triangle(
            new Vector3(23.0f, 23.0f, 0.0f),
            new Vector3(25.0f, 23.0f, 0.0f),
            new Vector3(25.0f, 25.0f, 0.0f));
        if (!TriangleIntersectsRectangle(crossing, 0.0f, 0.0f, 24.0f, 24.0f) ||
            !TriangleIntersectsRectangle(crossing, 24.0f, 24.0f, 48.0f, 48.0f) ||
            TriangleIntersectsRectangle(crossing, 48.0f, 48.0f, 72.0f, 72.0f))
        {
            throw new InvalidDataException("ACBS triangle footprint fixture failed");
        }
        if (CenterWords.Distinct().Count() != CenterWords.Length ||
            !CenterWords.SequenceEqual(CenterWords.Order()) ||
            CenterWords.Any(word => word > 0xFEFE) ||
            CenterWords.Any(word => !ProofWords().Contains(word)))
        {
            throw new InvalidDataException("ACBS proof centers are noncanonical");
        }
        Console.WriteLine("biome-production-source-self-test: PASS");
        return 0;
    }

    internal static ClearanceProjectionResult ProjectClearanceEvidence(
        IReadOnlyCollection<uint> centerWords)
    {
        uint[] centers = ValidateClearanceCenters(centerWords);
        var cellDat = Dats.Cell
            ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        DatRegion region = Dats.Portal.Get<DatRegion>(0x13000000);
        if (region.LandHeightTable.Count != 256 ||
            region.LandHeightTable.Any(value => !float.IsFinite(value)))
        {
            throw new InvalidDataException("region height table must contain 256 finite values");
        }

        SortedSet<uint> words = ProofWords(centers);
        var blocks = new SortedDictionary<uint, BlockSource>();
        var rawInfo = new Dictionary<uint, DatLandblockInfo?>();
        var rawInfoHashes = new Dictionary<uint, byte[]>();
        using IncrementalHash input = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        input.AppendData("MATTEKAR-BIOME-RETAIL-CLEARANCE-INPUT-V1\0"u8);
        byte[] integer = new byte[4];
        foreach (uint word in words)
        {
            uint cellId = (word << 16) | 0xFFFF;
            if (!cellDat.Contains(cellId))
            {
                throw new InvalidDataException($"clearance ring landblock 0x{word:X4} is absent");
            }
            DatLandblock cell = Dats.Cell!.Get<DatLandblock>(cellId);
            if (cell.Terrain.Count != VertexCount || cell.Height.Count != VertexCount)
            {
                throw new InvalidDataException($"landblock 0x{word:X4} has invalid dimensions");
            }
            var block = new BlockSource { Word = word, Cell = cell };
            CalculateTerrainMasks(cell, out block.RoadMask, out block.RawWaterMask);
            blocks.Add(word, block);
            AppendRecord(input, cellId, Dats.Cell!.TryReadBytes(cellId));

            uint infoId = (word << 16) | 0xFFFE;
            if (cellDat.Contains(infoId))
            {
                byte[] infoBytes = Dats.Cell!.TryReadBytes(infoId)
                    ?? throw new InvalidDataException(
                        $"landblock-info record 0x{infoId:X8} disappeared");
                rawInfo.Add(word, Dats.Cell!.Get<DatLandblockInfo>(infoId));
                rawInfoHashes.Add(word, SHA256.HashData(infoBytes));
                AppendRecord(input, infoId, infoBytes);
            }
            else
            {
                rawInfo.Add(word, null);
                rawInfoHashes.Add(word, new byte[32]);
                BinaryPrimitives.WriteUInt32LittleEndian(integer, infoId);
                input.AppendData(integer);
                BinaryPrimitives.WriteUInt32LittleEndian(integer, 0u);
                input.AppendData(integer);
            }
        }

        var centerSet = centers.ToHashSet();
        var geometry = new SortedDictionary<uint, ModelGeometry>();
        var failedGeometry = new SortedDictionary<uint, string>();
        var placements = new List<ClearancePlacementProjection>();
        var failures = new List<string>();
        foreach (uint word in words)
        {
            List<ScenePlacement> rows = LandblockObjects.ReadLandblock(word) ?? new();
            DatLandblockInfo? info = rawInfo[word];
            foreach (ScenePlacement placement in rows)
            {
                if (failedGeometry.ContainsKey(placement.ModelId))
                {
                    continue;
                }
                try
                {
                    if (!geometry.TryGetValue(placement.ModelId, out ModelGeometry? model))
                    {
                        try
                        {
                            model = ReadGeometry(
                                placement.ModelId, rejectNonfiniteTriangles: true);
                        }
                        catch (Exception exception) when (
                            exception is InvalidDataException or KeyNotFoundException or OverflowException)
                        {
                            failedGeometry.Add(placement.ModelId, exception.Message);
                            failures.Add($"model/0x{placement.ModelId:X8}: {exception.Message}");
                            continue;
                        }
                        geometry.Add(placement.ModelId, model);
                    }
                    var contribution = new SortedDictionary<uint, ulong>();
                    ProjectPlacement(
                        blocks, word, placement, model,
                        certifyEvidence: true,
                        onProjectedCell: (targetWord, bit) =>
                        {
                            if (centerSet.Contains(targetWord))
                            {
                                contribution[targetWord] =
                                    contribution.GetValueOrDefault(targetWord) | bit;
                            }
                        });
                    if (contribution.Count == 0)
                    {
                        continue;
                    }
                    int portalCount = placement.SourceKind == 0 && info is not null
                        ? info.Buildings[checked((int)placement.SourceOrdinal)].Portals.Count
                        : 0;
                    placements.Add(new ClearancePlacementProjection(
                        word,
                        placement.SourceKind,
                        placement.SourceOrdinal,
                        placement.ModelId,
                        portalCount,
                        HashPlacementSource(word, placement, rawInfoHashes[word]),
                        model.SourceHash.ToArray(),
                        contribution));
                }
                catch (Exception exception) when (
                    exception is InvalidDataException or KeyNotFoundException or OverflowException)
                {
                    failures.Add(
                        $"0x{word:X4}/{placement.SourceKind}/{placement.SourceOrdinal}/" +
                        $"0x{placement.ModelId:X8}: {exception.Message}");
                }
            }
        }
        foreach (ModelGeometry model in geometry.Values)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(integer, model.ModelId);
            input.AppendData(integer);
            input.AppendData(model.SourceHash);
        }
        if (failures.Count != 0)
        {
            foreach (uint center in centers)
            {
                blocks[center].Flags |= 1u;
                blocks[center].StaticMask = ulong.MaxValue;
                blocks[center].BuildingMask = ulong.MaxValue;
            }
        }
        return new ClearanceProjectionResult
        {
            Complete = failures.Count == 0,
            InputHash = input.GetHashAndReset(),
            Blocks = blocks.Values.Select(block => new ClearanceBlockProjection(
                block.Word,
                block.RoadMask,
                block.StaticMask,
                block.BuildingMask,
                block.Flags)).ToArray(),
            Placements = placements
                .OrderBy(row => row.SourceWord)
                .ThenBy(row => row.SourceKind)
                .ThenBy(row => row.SourceOrdinal)
                .ToArray(),
            Failures = failures.OrderBy(value => value, StringComparer.Ordinal).ToArray(),
            SourceBlockCount = words.Count,
        };
    }

    internal static uint[] ValidateClearanceCenters(IReadOnlyCollection<uint> centerWords)
    {
        if (centerWords.Count == 0 || centerWords.Count > 16)
        {
            throw new InvalidDataException("clearance evidence requires 1-16 center landblocks");
        }
        uint[] centers = centerWords.Distinct().OrderBy(word => word).ToArray();
        if (centers.Length != centerWords.Count || centers.Any(word =>
            (word >> 8) is 0 or >= 0xFE || (word & 0xFF) is 0 or >= 0xFE))
        {
            throw new InvalidDataException(
                "clearance evidence centers must be unique interior landblocks");
        }
        return centers;
    }

    internal static uint FindFirstRoadWitness()
    {
        var cellDat = Dats.Cell
            ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        int inspected = 0;
        foreach (uint id in cellDat.Ids
            .Where(id => (id & 0xFFFF) == 0xFFFF)
            .OrderBy(id => id))
        {
            uint word = id >> 16;
            uint x = word >> 8;
            uint y = word & 0xFF;
            if (word > 0xFEFE || x == 0 || y == 0 || x == 0xFE || y == 0xFE)
            {
                continue;
            }
            inspected = checked(inspected + 1);
            if (inspected > MaximumWorldLandblocks)
            {
                throw new InvalidDataException("road-witness scan cap exceeded");
            }
            DatLandblock cell = Dats.Cell!.Get<DatLandblock>(id);
            if (cell.Terrain.Count != VertexCount || cell.Height.Count != VertexCount)
            {
                throw new InvalidDataException($"landblock 0x{word:X4} has invalid dimensions");
            }
            CalculateTerrainMasks(cell, out ulong roadMask, out _);
            if (roadMask != 0)
            {
                return word;
            }
        }
        throw new InvalidDataException("retail corpus contains no road-control witness");
    }

    private static void CalculateTerrainMasks(
        DatLandblock cell,
        out ulong roadMask,
        out ulong rawWaterMask)
    {
        roadMask = 0;
        rawWaterMask = 0;
        for (int y = 0; y < 8; ++y)
        {
            for (int x = 0; x < 8; ++x)
            {
                int[] indices =
                {
                    x * VertexDimension + y,
                    (x + 1) * VertexDimension + y,
                    x * VertexDimension + y + 1,
                    (x + 1) * VertexDimension + y + 1,
                };
                ulong bit = 1UL << (y * 8 + x);
                if (indices.Any(index => DatLandblock.Road(cell.Terrain[index]) != 0))
                {
                    roadMask |= bit;
                }
                if (indices.Any(index => DatLandblock.TerrainType(cell.Terrain[index]) == 0x10))
                {
                    rawWaterMask |= bit;
                }
            }
        }
    }

    private static void AppendRecord(IncrementalHash hash, uint id, byte[]? bytes)
    {
        if (bytes is null)
        {
            throw new InvalidDataException($"DAT record 0x{id:X8} disappeared");
        }
        Span<byte> integer = stackalloc byte[4];
        BinaryPrimitives.WriteUInt32LittleEndian(integer, id);
        hash.AppendData(integer);
        BinaryPrimitives.WriteUInt32LittleEndian(integer, checked((uint)bytes.Length));
        hash.AppendData(integer);
        hash.AppendData(bytes);
    }

    internal static byte[] HashPlacementSource(
        uint word,
        ScenePlacement placement,
        byte[] landblockInfoHash)
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData("MATTEKAR-BIOME-STATIC-PLACEMENT-SOURCE-V1\0"u8);
        byte[] integer = new byte[4];
        void Add(uint value)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(integer, value);
            hash.AppendData(integer);
        }
        Add(word);
        Add(placement.SourceKind);
        Add(placement.SourceOrdinal);
        Add(placement.ModelId);
        foreach (float value in placement.pos.Concat(placement.rot).Append(placement.scale))
        {
            Add(unchecked((uint)BitConverter.SingleToInt32Bits(value)));
        }
        if (landblockInfoHash.Length != 32)
        {
            throw new InvalidDataException("landblock-info source hash must be SHA-256");
        }
        hash.AppendData(landblockInfoHash);
        return hash.GetHashAndReset();
    }

    private static SortedSet<uint> ProofWords() => ProofWords(CenterWords);

    internal static uint[] RegionalTargets(uint originWord, int side)
    {
        // Up to the whole 255x255 exterior world (origin 0x0000, side 255).
        if (side <= 0 || side > 255)
        {
            throw new ArgumentOutOfRangeException(nameof(side), "biome region side must be in [1,255]");
        }
        int originX = checked((int)(originWord >> 8));
        int originY = checked((int)(originWord & 0xFF));
        if (originWord > 0xFEFE || originX + side > 255 || originY + side > 255)
        {
            throw new ArgumentOutOfRangeException(nameof(originWord), "biome region crosses the exterior world edge");
        }
        var words = new uint[checked(side * side)];
        int index = 0;
        for (int x = originX; x < originX + side; ++x)
        {
            for (int y = originY; y < originY + side; ++y)
            {
                words[index++] = checked((uint)((x << 8) | y));
            }
        }
        return words;
    }

    private static uint[] ValidateRegionalTargets(IReadOnlyCollection<uint> targetWords)
    {
        uint[] targets = targetWords.Order().ToArray();
        if (targets.Length == 0 || targets.Length > 255 * 255 ||
            targets.Distinct().Count() != targets.Length || targets.Any(word => word > 0xFEFE))
        {
            throw new InvalidDataException("regional biome targets are empty, duplicate, or out of bounds");
        }
        return targets;
    }

    private static SortedSet<uint> ProofWords(IEnumerable<uint> centers)
    {
        var words = new SortedSet<uint>();
        foreach (uint center in centers)
        {
            int centerX = checked((int)(center >> 8));
            int centerY = checked((int)(center & 0xFF));
            for (int dx = -1; dx <= 1; ++dx)
            {
                for (int dy = -1; dy <= 1; ++dy)
                {
                    int x = centerX + dx;
                    int y = centerY + dy;
                    if (x >= 0 && x < 255 && y >= 0 && y < 255)
                    {
                        words.Add(checked((uint)((x << 8) | y)));
                    }
                }
            }
        }
        return words;
    }

    /// <summary>Every finite drawn triangle of a GfxObj or Setup (parts at their default placement),
    /// model-local AC metres, optionally only the polygons `includePolygon` keeps. Appends each
    /// mesh record read to `sourceIds`; throws for a marker or a non-model id.</summary>
    private static List<Triangle> ModelTriangles(
        uint modelId,
        List<uint> sourceIds,
        Func<DatGfxObj, DatPolygon, bool>? includePolygon,
        out bool rejectedNonfiniteTriangle)
    {
        byte kind = checked((byte)(modelId >> 24));
        if (kind is not (0x01 or 0x02) || Markers.IsMarker(modelId))
        {
            throw new InvalidDataException("model is not renderable geometry");
        }
        var triangles = new List<Triangle>();
        bool rejected = false;

        void EmitGfx(DatGfxObj gfx, (Quaternion Rotation, Vector3 Scale, Vector3 Translation)? part)
        {
            var vertices = gfx.VertexArray.Vertices;
            foreach (var polygon in gfx.Polygons.OrderBy(pair => pair.Key).Select(pair => pair.Value))
            {
                if (polygon.VertexIds.Count < 3) continue;
                if (includePolygon is not null && !includePolygon(gfx, polygon)) continue;
                Vector3 Pose(int id)
                {
                    Vector3 value = vertices[checked((ushort)id)].Origin;
                    if (part is { } transform)
                    {
                        value = Vector3.Transform(value * transform.Scale, transform.Rotation) +
                            transform.Translation;
                    }
                    return value;
                }
                Vector3 first = Pose(polygon.VertexIds[0]);
                for (int index = 1; index < polygon.VertexIds.Count - 1; ++index)
                {
                    Triangle triangle = new(
                        first, Pose(polygon.VertexIds[index]), Pose(polygon.VertexIds[index + 1]));
                    if (Finite(triangle.A) && Finite(triangle.B) && Finite(triangle.C))
                    {
                        triangles.Add(triangle);
                    }
                    else
                    {
                        rejected = true;
                    }
                }
            }
        }

        if (kind == 0x01)
        {
            EmitGfx(Dats.Portal.Get<DatGfxObj>(modelId), null);
        }
        else
        {
            DatSetup setup = Dats.Portal.Get<DatSetup>(modelId);
            var frames = Exporter.CanonicalFrames(setup);
            for (int index = 0; index < setup.Parts.Count; ++index)
            {
                uint partId = setup.Parts[index];
                if ((partId >> 24) != 0x01 || !Dats.Portal.Contains(partId))
                {
                    continue;
                }
                sourceIds.Add(partId);
                DatGfxObj gfx = Dats.Portal.Get<DatGfxObj>(partId);
                Vector3 scale = index < setup.DefaultScale.Count
                    ? setup.DefaultScale[index]
                    : Vector3.One;
                DatFrame? frame = frames is not null && index < frames.Count ? frames[index] : null;
                (Quaternion, Vector3, Vector3)? part = frame is not null
                    ? (frame.Orientation, scale, frame.Origin)
                    : scale != Vector3.One
                        ? (Quaternion.Identity, scale, Vector3.Zero)
                        : null;
                EmitGfx(gfx, part);
            }
        }
        rejectedNonfiniteTriangle = rejected;
        return triangles;
    }

    private static ModelGeometry ReadGeometry(
        uint modelId,
        bool rejectNonfiniteTriangles = false)
    {
        var sourceIds = new List<uint> { modelId };
        List<Triangle> triangles = ModelTriangles(
            modelId, sourceIds, includePolygon: null, out bool rejectedNonfiniteTriangle);
        if (rejectedNonfiniteTriangle && rejectNonfiniteTriangles)
        {
            throw new InvalidDataException(
                $"model 0x{modelId:X8} contains nonfinite triangle geometry");
        }
        if (triangles.Count == 0)
        {
            throw new InvalidDataException($"model 0x{modelId:X8} has no finite triangles");
        }

        Vector3[] points = triangles.SelectMany(row => new[] { row.A, row.B, row.C }).ToArray();
        float minimumX = points.Min(point => point.X);
        float maximumX = points.Max(point => point.X);
        float minimumY = points.Min(point => point.Y);
        float maximumY = points.Max(point => point.Y);
        float minimumZ = points.Min(point => point.Z);
        float maximumZ = points.Max(point => point.Z);
        float centerX = (minimumX + maximumX) * 0.5f;
        float centerY = (minimumY + maximumY) * 0.5f;
        float centerZ = (minimumZ + maximumZ) * 0.5f;
        float radius = points.Max(point => Vector2.Distance(
            new Vector2(point.X, point.Y), new Vector2(centerX, centerY)));
        float maximumXYReach = points.Max(point => new Vector2(point.X, point.Y).Length());
        int centerXCentimeters = QuantizeCentimeters(centerX);
        int centerYCentimeters = QuantizeCentimeters(centerY);
        int centerZCentimeters = QuantizeCentimeters(centerZ);
        int minimumZCentimeters = QuantizeCentimeters(minimumZ);
        int maximumZCentimeters = QuantizeCentimeters(maximumZ);
        uint radiusCentimeters = checked((uint)Math.Max(1, Math.Ceiling(radius * 100.0)));

        using IncrementalHash source = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        source.AppendData("MATTEKAR-BIOME-MESH-SOURCE-V1\0"u8);
        Span<byte> integer = stackalloc byte[4];
        foreach (uint id in sourceIds)
        {
            byte[] bytes = Dats.Portal.TryReadBytes(id)
                ?? throw new InvalidDataException($"mesh record 0x{id:X8} disappeared");
            BinaryPrimitives.WriteUInt32LittleEndian(integer, id);
            source.AppendData(integer);
            BinaryPrimitives.WriteUInt32LittleEndian(integer, checked((uint)bytes.Length));
            source.AppendData(integer);
            source.AppendData(bytes);
        }
        return new ModelGeometry
        {
            ModelId = modelId,
            Triangles = triangles,
            SourceHash = source.GetHashAndReset(),
            CenterXCentimeters = centerXCentimeters,
            CenterYCentimeters = centerYCentimeters,
            CenterZCentimeters = centerZCentimeters,
            MinimumZCentimeters = minimumZCentimeters,
            MaximumZCentimeters = maximumZCentimeters,
            RadiusCentimeters = radiusCentimeters,
            MaximumXYReachMeters = maximumXYReach,
        };
    }

    /// <summary>Every drawn triangle corner of a GfxObj or Setup (parts at their default placement),
    /// model-local AC metres. Throws for a marker or a model with no renderable geometry.</summary>
    internal static IReadOnlyList<Vector3> ModelVertices(uint modelId) =>
        ReadGeometry(modelId).Triangles.SelectMany(triangle => new[] { triangle.A, triangle.B, triangle.C }).ToList();

    internal static BiomeSceneryFootprints.CertifiedFootprint ReadSceneryFootprint(uint modelId)
    {
        ModelGeometry geometry = ReadGeometry(modelId);
        // ACBS stores a centimeter-quantized center and a ceiling-quantized radius.
        // Add one centimeter so reconstructing the circle in meters remains
        // conservative despite center rounding.
        return new BiomeSceneryFootprints.CertifiedFootprint(
            modelId,
            new Vector2(
                geometry.CenterXCentimeters / 100.0f,
                geometry.CenterYCentimeters / 100.0f),
            (geometry.RadiusCentimeters + 1u) / 100.0f,
            geometry.SourceHash.ToArray(),
            ReadContactTriangles(modelId));
    }

    // Any of these makes a surface see-through somewhere: an alpha-cut leaf card, a glow, a veil.
    private const SurfaceFlags SeeThroughSurface = SurfaceFlags.Base1ClipMap | SurfaceFlags.Translucent |
        SurfaceFlags.Alpha | SurfaceFlags.InvAlpha | SurfaceFlags.Additive;

    /// <summary>The model's opaque triangles, three model-local corners each: the polygons with an
    /// opaque drawn side. A static's ground contact is cut from them (#4469), so the grass grows
    /// through an alpha-cut leaf or a translucent veil but not through stone. Empty when the model
    /// draws nothing opaque.</summary>
    internal static Vector3[] ReadContactTriangles(uint modelId)
    {
        var opaque = new Dictionary<uint, bool>();
        bool IsOpaque(DatGfxObj gfx, short index)
        {
            if (index < 0 || index >= gfx.Surfaces.Count)
            {
                return false;
            }
            uint surfaceId = gfx.Surfaces[index];
            if (!opaque.TryGetValue(surfaceId, out bool value))
            {
                // A surface record the DAT lacks counts as solid: clearing grass is the safe side.
                SurfaceMaterial? surface = Dats.Portal.Contains(surfaceId)
                    ? Dats.Portal.Get<SurfaceMaterial>(surfaceId)
                    : null;
                value = surface is null ||
                    ((surface.Type & SeeThroughSurface) == 0 && surface.Translucency <= 0.0f);
                opaque.Add(surfaceId, value);
            }
            return value;
        }
        List<Triangle> triangles = ModelTriangles(
            modelId, new List<uint>(),
            (gfx, polygon) => IsOpaque(gfx, polygon.PosSurface) ||
                (polygon.SidesType == PolygonSides.Both && IsOpaque(gfx, polygon.NegSurface)),
            out _);
        return triangles.SelectMany(triangle => new[] { triangle.A, triangle.B, triangle.C }).ToArray();
    }

    private static void ProjectPlacement(
        IReadOnlyDictionary<uint, BlockSource> blocks,
        uint sourceWord,
        ScenePlacement placement,
        ModelGeometry geometry)
    {
        ProjectPlacement(
            blocks, sourceWord, placement, geometry,
            certifyEvidence: false,
            onProjectedCell: null);
    }

    private static void ProjectPlacement(
        IReadOnlyDictionary<uint, BlockSource> blocks,
        uint sourceWord,
        ScenePlacement placement,
        ModelGeometry geometry,
        bool certifyEvidence,
        Action<uint, ulong>? onProjectedCell)
    {
        if (certifyEvidence)
        {
            ValidateStaticPlacement(
                placement,
                geometry.MaximumXYReachMeters,
                ClearanceMaximumXYReachMeters);
        }
        Quaternion rotation = new(
            placement.rot[1], placement.rot[2], placement.rot[3], placement.rot[0]);
        Vector3 translation = new(placement.pos[0], placement.pos[1], placement.pos[2]);
        int blockX = checked((int)(sourceWord >> 8));
        int blockY = checked((int)(sourceWord & 0xFF));
        Vector2 worldBase = new(blockX * BlockMeters, blockY * BlockMeters);
        foreach (Triangle source in geometry.Triangles)
        {
            Vector3 Pose(Vector3 point) =>
                Vector3.Transform(point * placement.scale, rotation) + translation;
            Triangle local = new(Pose(source.A), Pose(source.B), Pose(source.C));
            if (certifyEvidence &&
                (!Finite(local.A) || !Finite(local.B) || !Finite(local.C)))
            {
                throw new InvalidDataException("placement produced nonfinite triangle geometry");
            }
            Triangle world = new(
                local.A + new Vector3(worldBase, 0.0f),
                local.B + new Vector3(worldBase, 0.0f),
                local.C + new Vector3(worldBase, 0.0f));
            float minimumX = MathF.Min(world.A.X, MathF.Min(world.B.X, world.C.X));
            float maximumX = MathF.Max(world.A.X, MathF.Max(world.B.X, world.C.X));
            float minimumY = MathF.Min(world.A.Y, MathF.Min(world.B.Y, world.C.Y));
            float maximumY = MathF.Max(world.A.Y, MathF.Max(world.B.Y, world.C.Y));
            const float WorldMeters = 2040.0f * CellMeters;
            if (maximumX < 0.0f || maximumY < 0.0f ||
                minimumX >= WorldMeters || minimumY >= WorldMeters)
            {
                continue;
            }
            int firstCellX = Math.Clamp((int)MathF.Floor(minimumX / CellMeters), 0, 2039);
            int lastCellX = Math.Clamp((int)MathF.Floor(maximumX / CellMeters), 0, 2039);
            int firstCellY = Math.Clamp((int)MathF.Floor(minimumY / CellMeters), 0, 2039);
            int lastCellY = Math.Clamp((int)MathF.Floor(maximumY / CellMeters), 0, 2039);
            for (int globalX = firstCellX; globalX <= lastCellX; ++globalX)
            {
                for (int globalY = firstCellY; globalY <= lastCellY; ++globalY)
                {
                    float left = globalX * CellMeters;
                    float bottom = globalY * CellMeters;
                    if (!TriangleIntersectsRectangle(
                        world, left, bottom, left + CellMeters, bottom + CellMeters))
                    {
                        continue;
                    }
                    uint targetWord = checked((uint)(((globalX / 8) << 8) | (globalY / 8)));
                    if (!blocks.TryGetValue(targetWord, out BlockSource? target) || target.Cell is null) continue;
                    int localX = globalX % 8;
                    int localY = globalY % 8;
                    ulong bit = 1UL << (localY * 8 + localX);
                    target.StaticMask |= bit;
                    if (placement.SourceKind == 0)
                    {
                        target.BuildingMask |= bit;
                    }
                    onProjectedCell?.Invoke(targetWord, bit);
                }
            }
        }
    }

    internal static void ValidateStaticPlacement(
        ScenePlacement placement,
        float maximumXYReachMeters,
        float maximumClosureReachMeters)
    {
        if (placement.pos.Length != 3 || placement.rot.Length != 4 ||
            placement.pos.Any(value => !float.IsFinite(value)) ||
            placement.rot.Any(value => !float.IsFinite(value)) ||
            !float.IsFinite(placement.scale) || placement.scale <= 0.0f ||
            placement.pos[0] < 0.0f || placement.pos[0] >= BlockMeters ||
            placement.pos[1] < 0.0f || placement.pos[1] >= BlockMeters)
        {
            throw new InvalidDataException("static placement transform is invalid");
        }
        double quaternionNormSquared = placement.rot.Sum(value => (double)value * value);
        if (Math.Abs(quaternionNormSquared - 1.0) > 1.0e-3)
        {
            throw new InvalidDataException("static placement rotation is not normalized");
        }
        float scaledReach = maximumXYReachMeters * placement.scale;
        if (!float.IsFinite(maximumClosureReachMeters) ||
            maximumClosureReachMeters <= 0.0f ||
            !float.IsFinite(scaledReach) || scaledReach >= maximumClosureReachMeters)
        {
            throw new InvalidDataException("static placement exceeds Moore-ring closure");
        }
    }

    private static bool TriangleIntersectsRectangle(
        Triangle triangle, float left, float bottom, float right, float top)
    {
        static bool Inside(Vector3 point, float l, float b, float r, float t) =>
            point.X >= l && point.X <= r && point.Y >= b && point.Y <= t;
        if (Inside(triangle.A, left, bottom, right, top) ||
            Inside(triangle.B, left, bottom, right, top) ||
            Inside(triangle.C, left, bottom, right, top))
        {
            return true;
        }
        Vector2[] corners =
        {
            new(left, bottom), new(right, bottom), new(right, top), new(left, top),
        };
        if (corners.Any(corner => PointInTriangle(corner, triangle))) return true;
        Vector2[] vertices =
        {
            new(triangle.A.X, triangle.A.Y),
            new(triangle.B.X, triangle.B.Y),
            new(triangle.C.X, triangle.C.Y),
        };
        for (int edge = 0; edge < 3; ++edge)
        {
            Vector2 a = vertices[edge];
            Vector2 b = vertices[(edge + 1) % 3];
            for (int side = 0; side < 4; ++side)
            {
                if (SegmentsIntersect(a, b, corners[side], corners[(side + 1) % 4]))
                {
                    return true;
                }
            }
        }
        return false;
    }

    private static bool PointInTriangle(Vector2 point, Triangle triangle)
    {
        Vector2 a = new(triangle.A.X, triangle.A.Y);
        Vector2 b = new(triangle.B.X, triangle.B.Y);
        Vector2 c = new(triangle.C.X, triangle.C.Y);
        float d1 = Cross(point - a, b - a);
        float d2 = Cross(point - b, c - b);
        float d3 = Cross(point - c, a - c);
        const float epsilon = 1.0e-5f;
        bool negative = d1 < -epsilon || d2 < -epsilon || d3 < -epsilon;
        bool positive = d1 > epsilon || d2 > epsilon || d3 > epsilon;
        return !(negative && positive);
    }

    private static bool SegmentsIntersect(Vector2 a, Vector2 b, Vector2 c, Vector2 d)
    {
        const float epsilon = 1.0e-5f;
        float abC = Cross(b - a, c - a);
        float abD = Cross(b - a, d - a);
        float cdA = Cross(d - c, a - c);
        float cdB = Cross(d - c, b - c);
        if (((abC > epsilon && abD < -epsilon) || (abC < -epsilon && abD > epsilon)) &&
            ((cdA > epsilon && cdB < -epsilon) || (cdA < -epsilon && cdB > epsilon)))
        {
            return true;
        }
        return MathF.Abs(abC) <= epsilon && OnSegment(a, b, c) ||
            MathF.Abs(abD) <= epsilon && OnSegment(a, b, d) ||
            MathF.Abs(cdA) <= epsilon && OnSegment(c, d, a) ||
            MathF.Abs(cdB) <= epsilon && OnSegment(c, d, b);
    }

    private static bool OnSegment(Vector2 a, Vector2 b, Vector2 point) =>
        point.X >= MathF.Min(a.X, b.X) - 1.0e-5f &&
        point.X <= MathF.Max(a.X, b.X) + 1.0e-5f &&
        point.Y >= MathF.Min(a.Y, b.Y) - 1.0e-5f &&
        point.Y <= MathF.Max(a.Y, b.Y) + 1.0e-5f;

    private static float Cross(Vector2 a, Vector2 b) => a.X * b.Y - a.Y * b.X;

    private static bool Finite(Vector3 value) =>
        float.IsFinite(value.X) && float.IsFinite(value.Y) && float.IsFinite(value.Z);

    private static int QuantizeCentimeters(float meters)
    {
        if (!float.IsFinite(meters)) throw new InvalidDataException("nonfinite mesh coordinate");
        return checked((int)Math.Round(meters * 100.0, MidpointRounding.AwayFromZero));
    }

    private static byte[] BuildBlockPayload(
        IEnumerable<BlockSource> blocks,
        IReadOnlyList<float> heightTable)
    {
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, Encoding.ASCII, leaveOpen: true);
        foreach (BlockSource block in blocks)
        {
            using var digestStream = new MemoryStream();
            using (var digestWriter = new BinaryWriter(
                digestStream, Encoding.ASCII, leaveOpen: true))
            {
                digestWriter.Write(block.Word);
                digestWriter.Write(block.Flags);
                for (int index = 0; index < VertexCount; ++index)
                {
                    ushort terrain = 0;
                    int heightCentimeters = 0;
                    if (block.Cell is DatLandblock cell)
                    {
                        terrain = cell.Terrain[index];
                        heightCentimeters = checked((int)Math.Round(
                            heightTable[cell.Height[index]] * 100.0,
                            MidpointRounding.AwayFromZero));
                    }
                    digestWriter.Write(terrain);
                    digestWriter.Write(heightCentimeters);
                    digestWriter.Write((ushort)0);
                }
                digestWriter.Write(block.RoadMask);
                digestWriter.Write(block.RawWaterMask);
                digestWriter.Write(block.StaticMask);
                digestWriter.Write(block.BuildingMask);
                digestWriter.Flush();
            }
            byte[] basis = digestStream.ToArray();
            block.Digest = SHA256.HashData(basis);
            writer.Write(basis);
            writer.Write(block.Digest);
            writer.Write(0UL);
        }
        writer.Flush();
        return stream.ToArray();
    }

    private static byte[] BuildBoundPayload(IEnumerable<ModelGeometry> geometry)
    {
        using var stream = new MemoryStream();
        using var writer = new BinaryWriter(stream, Encoding.ASCII, leaveOpen: true);
        foreach (ModelGeometry model in geometry)
        {
            writer.Write(model.ModelId);
            writer.Write(0u);
            writer.Write(model.CenterXCentimeters);
            writer.Write(model.CenterYCentimeters);
            writer.Write(model.CenterZCentimeters);
            writer.Write(model.CenterXCentimeters);
            writer.Write(model.CenterYCentimeters);
            writer.Write(model.CenterXCentimeters);
            writer.Write(model.CenterYCentimeters);
            writer.Write(model.MinimumZCentimeters);
            writer.Write(model.MaximumZCentimeters);
            writer.Write(model.RadiusCentimeters);
            writer.Write(1u); // circle
            writer.Write(model.SourceHash);
            writer.Write(0u);
        }
        writer.Flush();
        return stream.ToArray();
    }

    private static void WriteStreamAtomic(
        string path,
        int blockCount,
        int boundCount,
        byte[] payloadHash,
        byte[] extractorHash,
        byte[] meshCatalogHash,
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
            writer.Write(blockCount);
            writer.Write(BlockRecordBytes);
            writer.Write(boundCount);
            writer.Write(BoundRecordBytes);
            writer.Write(Convert.FromHexString(SourceIdentity));
            writer.Write(Convert.FromHexString(SourceReportIdentity));
            writer.Write(Convert.FromHexString(RetailSceneryIdentity));
            writer.Write(Convert.FromHexString(StaticPlacementIdentity));
            writer.Write(payloadHash);
            writer.Write(extractorHash);
            writer.Write(meshCatalogHash);
            writer.Write(1u);
            writer.Write(0u);
            writer.Write(0u);
            writer.Write(0u);
            writer.Write(0u);
            if (stream.Position != HeaderBytes)
            {
                throw new InvalidDataException("ACBS header length is not canonical");
            }
            writer.Write(payload);
            stream.Flush(flushToDisk: true);
        }
        File.Move(temporary, path, overwrite: true);
    }
}
