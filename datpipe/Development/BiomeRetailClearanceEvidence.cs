using System.Buffers.Binary;
using System.Numerics;
using System.Security.Cryptography;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Produces current-tree-only retail evidence for ADR 0030 clearance authoring.
/// It certifies real-DAT center masks and preserves the boundary between source
/// categories and gameplay semantics that the client DAT does not encode.
/// </summary>
internal static class BiomeRetailClearanceEvidence
{
    public const string ReportSchema = "mattekar.biome-retail-clearance-evidence.v1";

    private const string ProducerRevision =
        "adr-0030-p1b-retail-clearance-source-evidence-current-tree-v1";
    private const uint BridgeBuildingClassFlag = 1u << 7;
    private const int GridSide = 8;
    // These evidence-only projections mirror tools/biome/production_v1.py.
    // Accepted-path routing remains open and must keep these policies in sync.
    private const int RoadDilationCells = 1;
    private const int BuildingDilationCells = 1;
    private const int MaximumLandblockInfoRecords = 65_025;
    private const int MaximumSemanticModelRows = 65_536;
    private const int MaximumSemanticPlacements = 1_000_000;
    private const int MaximumStructuralPortals = 1_000_000;
    private const int MaximumLandblockInfoRecordBytes = 8 * 1024 * 1024;
    private const long MaximumLandblockInfoInputBytes = 512L * 1024 * 1024;
    private static readonly uint[] FootprintWitnesses = { 0x20BF, 0x22BF };

    private sealed class SemanticInventory
    {
        public required int LandblockInfoCount { get; init; }
        public required int BuildingCount { get; init; }
        public required int StaticObjectCount { get; init; }
        public required int StructuralPortalCount { get; init; }
        public required int StructuralPortalBuildingCount { get; init; }
        public required long InputBytes { get; init; }
        public required byte[] InputHash { get; init; }
        public required IReadOnlyList<SortedDictionary<string, object>> ModelRows { get; init; }
    }

    public static int Export(string outDir)
    {
        uint roadWitness = BiomeProductionSource.FindFirstRoadWitness();
        uint[] centers = FootprintWitnesses
            .Append(roadWitness)
            .Distinct()
            .OrderBy(word => word)
            .ToArray();
        BiomeProductionSource.ClearanceProjectionResult projection =
            BiomeProductionSource.ProjectClearanceEvidence(centers);
        SemanticInventory inventory = InventoryRetailSemantics();

        var blockMap = projection.Blocks.ToDictionary(row => row.Word);
        var centerRows = centers.Select(word =>
        {
            BiomeProductionSource.ClearanceBlockProjection row = blockMap[word];
            ulong roadClearance = DilateCenter(
                projection.Blocks, word, value => value.RoadMask, RoadDilationCells);
            ulong buildingClearance =
                DilateCenter(
                    projection.Blocks, word, value => value.BuildingMask,
                    BuildingDilationCells);
            ulong exclusion = roadClearance | row.StaticMask | buildingClearance;
            return new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["building_clearance_cell_count"] = BitOperations.PopCount(buildingClearance),
                ["building_clearance_mask_hex"] = $"0x{buildingClearance:X16}",
                ["building_footprint_cell_count"] = BitOperations.PopCount(row.BuildingMask),
                ["building_footprint_mask_hex"] = $"0x{row.BuildingMask:X16}",
                ["complete"] = row.Flags == 0,
                ["exclusion_cell_count"] = BitOperations.PopCount(exclusion),
                ["exclusion_mask_hex"] = $"0x{exclusion:X16}",
                ["landblock"] = $"0x{word:X4}",
                ["road_clearance_cell_count"] = BitOperations.PopCount(roadClearance),
                ["road_clearance_mask_hex"] = $"0x{roadClearance:X16}",
                ["road_source_cell_count"] = BitOperations.PopCount(row.RoadMask),
                ["road_source_mask_hex"] = $"0x{row.RoadMask:X16}",
                ["static_footprint_cell_count"] = BitOperations.PopCount(row.StaticMask),
                ["static_footprint_mask_hex"] = $"0x{row.StaticMask:X16}",
            };
        }).ToArray();

        var placementRows = projection.Placements.Select(row =>
        {
            bool building = row.SourceKind == 0;
            return new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["acbr_class_flags"] = SourceClassFlags(row.SourceKind),
                ["acbr_disposition"] = building
                    ? "exact-source-category-bridge-building"
                    : "unknown-pending-reviewed-gameplay-identity",
                ["model_id"] = $"0x{row.ModelId:X8}",
                ["model_source_sha256"] = Convert.ToHexString(row.ModelSourceHash).ToLowerInvariant(),
                ["placement_source_sha256"] =
                    Convert.ToHexString(row.PlacementSourceHash).ToLowerInvariant(),
                ["source_key"] = row.SourceKind == 0
                    ? $"static/landblock/0x{row.SourceWord:X4}/building/{row.SourceOrdinal}"
                    : $"static/landblock/0x{row.SourceWord:X4}/object/{row.SourceOrdinal}",
                ["source_kind"] = building ? "building" : "static-object",
                ["structural_portal_count"] = row.StructuralPortalCount,
                ["target_masks"] = row.TargetMasks.Select(pair =>
                    new SortedDictionary<string, object>(StringComparer.Ordinal)
                    {
                        ["landblock"] = $"0x{pair.Key:X4}",
                        ["mask_hex"] = $"0x{pair.Value:X16}",
                    }).ToArray(),
            };
        }).ToArray();

        bool hasRoadCenter = EvidencePresent(
            projection.Complete, centerRows, "road_source_cell_count");
        bool hasStaticCenter = EvidencePresent(
            projection.Complete, centerRows, "static_footprint_cell_count");
        bool hasBuildingCenter = EvidencePresent(
            projection.Complete, centerRows, "building_footprint_cell_count");
        bool complete = projection.Complete && hasRoadCenter && hasStaticCenter && hasBuildingCenter;
        byte[] combinedInput = SHA256.HashData(projection.InputHash.Concat(inventory.InputHash).ToArray());
        var report = new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["accepted_artifacts_rewritten"] = false,
            ["center_source_evidence"] =
                new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["building_source_present"] = hasBuildingCenter,
                ["road_source_present"] = hasRoadCenter,
                ["static_source_present"] = hasStaticCenter,
                ["witness_rows"] = centerRows,
            },
            ["certification_scope"] = "current-tree-source-evidence-only",
            ["complete"] = complete,
            ["failures"] = projection.Failures,
            ["input_sha256"] = Convert.ToHexString(combinedInput).ToLowerInvariant(),
            ["placement_projection_rows"] = placementRows,
            ["producer_revision"] = ProducerRevision,
            ["projection_policy"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["building_dilation_cells"] = BuildingDilationCells,
                ["maximum_placement_xy_reach_meters"] =
                    BiomeProductionSource.ClearanceMaximumXYReachMeters,
                ["road_dilation_cells"] = RoadDilationCells,
                ["static_dilation_cells"] = 0,
            },
            ["retail_semantic_inventory"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["admission_caps"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
                {
                    ["landblock_info_input_bytes"] = MaximumLandblockInfoInputBytes,
                    ["landblock_info_record_bytes"] = MaximumLandblockInfoRecordBytes,
                    ["landblock_info_records"] = MaximumLandblockInfoRecords,
                    ["semantic_model_rows"] = MaximumSemanticModelRows,
                    ["semantic_placements"] = MaximumSemanticPlacements,
                    ["structural_portals"] = MaximumStructuralPortals,
                },
                ["building_record_count"] = inventory.BuildingCount,
                ["input_bytes"] = inventory.InputBytes,
                ["landblock_info_record_count"] = inventory.LandblockInfoCount,
                ["model_rows"] = inventory.ModelRows,
                ["source_identity_sha256"] =
                    Convert.ToHexString(inventory.InputHash).ToLowerInvariant(),
                ["static_object_record_count"] = inventory.StaticObjectCount,
                ["structural_portal_building_count"] = inventory.StructuralPortalBuildingCount,
                ["structural_portal_record_count"] = inventory.StructuralPortalCount,
            },
            ["schema"] = ReportSchema,
            ["semantic_boundary"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["exact_source_claims"] = new[]
                {
                    "LandblockInfo.Buildings identifies a placement as bridge/building class",
                    "LandblockInfo.Objects identifies an exact static placement but no gameplay class",
                    "BuildInfo.Portals identifies structural apertures/interior links only",
                },
                ["review_required_before_exact_acbr"] = new[]
                {
                    "door", "gate", "portal-arrival", "lifestone", "transition",
                    "use-select", "landmark",
                },
                ["structural_portal_is_not_gameplay_portal"] = true,
                ["unknown_policy"] =
                    "unreviewed static identities remain Unknown; no name or behavior is inferred",
            },
            ["source_block_count"] = projection.SourceBlockCount,
        };

        Directory.CreateDirectory(outDir);
        string path = Path.Combine(outDir, "biome_retail_clearance_evidence_v1.json");
        CharacterPresentationInventory.WriteJsonAtomic(
            path, report, "biome retail clearance evidence report");
        Console.WriteLine(
            $"biome retail clearance evidence: {(complete ? "complete" : "FAIL CLOSED")} " +
            $"({centers.Length} centers, {inventory.BuildingCount:N0} buildings, " +
            $"{inventory.StaticObjectCount:N0} static objects) -> {path}");
        return complete ? 0 : 1;
    }

    public static int SelfTest()
    {
        var blocks = new[]
        {
            new BiomeProductionSource.ClearanceBlockProjection(
                0x0101, 1UL << 7, 0, 0, 0),
            new BiomeProductionSource.ClearanceBlockProjection(
                0x0201, 0, 0, 0, 0),
        };
        ulong acrossBoundary = DilateCenter(blocks, 0x0201, row => row.RoadMask, 1);
        if ((acrossBoundary & 1UL) == 0)
        {
            throw new InvalidDataException("retail clearance cross-block dilation fixture failed");
        }
        ulong radiusZero = DilateCenter(blocks, 0x0101, row => row.RoadMask, 0);
        if (radiusZero != 1UL << 7)
        {
            throw new InvalidDataException("retail clearance zero-dilation fixture failed");
        }
        var cornerBlocks = new[]
        {
            new BiomeProductionSource.ClearanceBlockProjection(
                0x0101, 1UL << 63, 0, 0, 0),
            new BiomeProductionSource.ClearanceBlockProjection(
                0x0202, 0, 0, 0, 0),
        };
        ulong diagonal = DilateCenter(cornerBlocks, 0x0202, row => row.RoadMask, 1);
        if ((diagonal & 1UL) == 0)
        {
            throw new InvalidDataException("retail clearance diagonal dilation fixture failed");
        }
        try
        {
            _ = DilateCenter(blocks, 0x0101, row => row.RoadMask, 5);
            throw new InvalidDataException("retail clearance dilation cap was not enforced");
        }
        catch (ArgumentOutOfRangeException)
        {
        }
        if (SourceClassFlags(0) != BridgeBuildingClassFlag || SourceClassFlags(1) != 0)
        {
            throw new InvalidDataException("retail clearance source-category fixture failed");
        }
        uint[] centers = BiomeProductionSource.ValidateClearanceCenters(
            new uint[] { 0x22BF, 0x0101, 0x20BF });
        if (!centers.SequenceEqual(new uint[] { 0x0101, 0x20BF, 0x22BF }))
        {
            throw new InvalidDataException("retail clearance center ordering fixture failed");
        }
        foreach (uint invalid in new uint[] { 0x0001, 0x01FE, 0xFE01 })
        {
            try
            {
                _ = BiomeProductionSource.ValidateClearanceCenters(new[] { invalid });
                throw new InvalidDataException("retail clearance edge center was accepted");
            }
            catch (InvalidDataException exception) when (
                exception.Message.Contains("unique interior", StringComparison.Ordinal))
            {
            }
        }
        foreach (uint[] invalidSet in new[]
        {
            Array.Empty<uint>(),
            new uint[] { 0x0101, 0x0101 },
        })
        {
            bool rejected = false;
            try
            {
                _ = BiomeProductionSource.ValidateClearanceCenters(invalidSet);
            }
            catch (InvalidDataException)
            {
                rejected = true;
            }
            if (!rejected)
            {
                throw new InvalidDataException("retail clearance invalid center set was accepted");
            }
        }
        var failedRows = new[]
        {
            new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["static_footprint_cell_count"] = 64,
            },
        };
        if (EvidencePresent(false, failedRows, "static_footprint_cell_count"))
        {
            throw new InvalidDataException("retail clearance failed evidence appeared present");
        }
        var placement = new ScenePlacement
        {
            ModelId = 0x02000001,
            Position = new Vector3(1.0f, 2.0f, 3.0f),
            Rotation = Quaternion.Identity,
            scale = 1.0f,
            SourceKind = 1,
            SourceOrdinal = 2,
        };
        byte[] sourceHash = Enumerable.Repeat((byte)0x5A, 32).ToArray();
        byte[] first = BiomeProductionSource.HashPlacementSource(0x0101, placement, sourceHash);
        byte[] second = BiomeProductionSource.HashPlacementSource(0x0101, placement, sourceHash);
        placement.Position = placement.Position with { X = 1.5f };
        byte[] changed = BiomeProductionSource.HashPlacementSource(0x0101, placement, sourceHash);
        if (!first.SequenceEqual(second) || first.SequenceEqual(changed))
        {
            throw new InvalidDataException("retail clearance placement identity fixture failed");
        }
        BiomeProductionSource.ValidateStaticPlacement(
            placement, 1.0f, BiomeProductionSource.ClearanceMaximumXYReachMeters);
        placement.Position = placement.Position with { X = float.NaN };
        bool rejectedTransform = false;
        try
        {
            BiomeProductionSource.ValidateStaticPlacement(
                placement, 1.0f, BiomeProductionSource.ClearanceMaximumXYReachMeters);
        }
        catch (InvalidDataException)
        {
            rejectedTransform = true;
        }
        if (!rejectedTransform)
        {
            throw new InvalidDataException("retail clearance nonfinite transform was accepted");
        }
        placement.Position = placement.Position with { X = 1.0f };
        bool rejectedReach = false;
        try
        {
            BiomeProductionSource.ValidateStaticPlacement(
                placement,
                BiomeProductionSource.ClearanceMaximumXYReachMeters,
                BiomeProductionSource.ClearanceMaximumXYReachMeters);
        }
        catch (InvalidDataException)
        {
            rejectedReach = true;
        }
        if (!rejectedReach)
        {
            throw new InvalidDataException("retail clearance closure reach was accepted");
        }
        Console.WriteLine("biome-retail-clearance-evidence-self-test: PASS");
        return 0;
    }

    private static uint SourceClassFlags(uint sourceKind) =>
        sourceKind == 0 ? BridgeBuildingClassFlag : 0u;

    private static bool EvidencePresent(
        bool projectionComplete,
        IEnumerable<SortedDictionary<string, object>> rows,
        string countKey) =>
        projectionComplete && rows.Any(row => (int)row[countKey] > 0);

    private static ulong DilateCenter(
        IEnumerable<BiomeProductionSource.ClearanceBlockProjection> blocks,
        uint targetWord,
        Func<BiomeProductionSource.ClearanceBlockProjection, ulong> select,
        int radius)
    {
        if (radius < 0 || radius > 4)
        {
            throw new ArgumentOutOfRangeException(nameof(radius));
        }
        int targetBlockX = checked((int)(targetWord >> 8));
        int targetBlockY = checked((int)(targetWord & 0xFF));
        ulong result = 0;
        foreach (BiomeProductionSource.ClearanceBlockProjection block in blocks)
        {
            ulong mask = select(block);
            int blockX = checked((int)(block.Word >> 8));
            int blockY = checked((int)(block.Word & 0xFF));
            while (mask != 0)
            {
                int bit = BitOperations.TrailingZeroCount(mask);
                mask &= mask - 1;
                int sourceX = blockX * GridSide + bit % GridSide;
                int sourceY = blockY * GridSide + bit / GridSide;
                for (int dx = -radius; dx <= radius; ++dx)
                {
                    for (int dy = -radius; dy <= radius; ++dy)
                    {
                        int localX = sourceX + dx - targetBlockX * GridSide;
                        int localY = sourceY + dy - targetBlockY * GridSide;
                        if (localX >= 0 && localX < GridSide && localY >= 0 && localY < GridSide)
                        {
                            result |= 1UL << (localY * GridSide + localX);
                        }
                    }
                }
            }
        }
        return result;
    }

    private static SemanticInventory InventoryRetailSemantics()
    {
        var cellDat = Dats.Cell
            ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        var modelCounts = new SortedDictionary<uint, int[]>();
        int infoCount = 0;
        int buildingCount = 0;
        int objectCount = 0;
        int portalCount = 0;
        int portalBuildings = 0;
        long inputBytes = 0;
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData("MATTEKAR-BIOME-RETAIL-SEMANTIC-SOURCE-V1\0"u8);
        Span<byte> integer = stackalloc byte[4];
        foreach (uint id in cellDat.Ids
            .Where(id => (id & 0xFFFF) == 0xFFFE)
            .OrderBy(id => id))
        {
            byte[] bytes = Dats.Cell!.TryReadBytes(id)
                ?? throw new InvalidDataException($"landblock-info record 0x{id:X8} disappeared");
            infoCount = checked(infoCount + 1);
            if (infoCount > MaximumLandblockInfoRecords ||
                bytes.Length > MaximumLandblockInfoRecordBytes)
            {
                throw new InvalidDataException("retail semantic source record cap exceeded");
            }
            inputBytes = checked(inputBytes + bytes.Length);
            if (inputBytes > MaximumLandblockInfoInputBytes)
            {
                throw new InvalidDataException("retail semantic source byte cap exceeded");
            }
            BinaryPrimitives.WriteUInt32LittleEndian(integer, id);
            hash.AppendData(integer);
            BinaryPrimitives.WriteUInt32LittleEndian(integer, checked((uint)bytes.Length));
            hash.AppendData(integer);
            hash.AppendData(bytes);
            DatLandblockInfo info = Dats.Cell!.Get<DatLandblockInfo>(id);
            foreach (DatBuilding building in info.Buildings)
            {
                if (!modelCounts.TryGetValue(building.ModelId, out int[]? counts))
                {
                    if (modelCounts.Count >= MaximumSemanticModelRows)
                    {
                        throw new InvalidDataException("retail semantic model-row cap exceeded");
                    }
                    counts = new int[4];
                }
                modelCounts[building.ModelId] = counts;
                counts[0] = checked(counts[0] + 1);
                buildingCount = checked(buildingCount + 1);
                if (buildingCount + objectCount > MaximumSemanticPlacements)
                {
                    throw new InvalidDataException("retail semantic placement cap exceeded");
                }
                if (building.Portals.Count != 0)
                {
                    counts[2] = checked(counts[2] + 1);
                    counts[3] = checked(counts[3] + building.Portals.Count);
                    portalBuildings = checked(portalBuildings + 1);
                    portalCount = checked(portalCount + building.Portals.Count);
                    if (portalCount > MaximumStructuralPortals)
                    {
                        throw new InvalidDataException("retail structural-portal cap exceeded");
                    }
                }
            }
            foreach (DatStab value in info.Objects)
            {
                if (!modelCounts.TryGetValue(value.Id, out int[]? counts))
                {
                    if (modelCounts.Count >= MaximumSemanticModelRows)
                    {
                        throw new InvalidDataException("retail semantic model-row cap exceeded");
                    }
                    counts = new int[4];
                }
                modelCounts[value.Id] = counts;
                counts[1] = checked(counts[1] + 1);
                objectCount = checked(objectCount + 1);
                if (buildingCount + objectCount > MaximumSemanticPlacements)
                {
                    throw new InvalidDataException("retail semantic placement cap exceeded");
                }
            }
        }
        var rows = modelCounts.Select(pair =>
            new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["building_placement_count"] = pair.Value[0],
                ["model_id"] = $"0x{pair.Key:X8}",
                ["source_category_ambiguous"] = pair.Value[0] != 0 && pair.Value[1] != 0,
                ["static_object_placement_count"] = pair.Value[1],
                ["structural_portal_building_count"] = pair.Value[2],
                ["structural_portal_record_count"] = pair.Value[3],
            }).ToArray();
        return new SemanticInventory
        {
            LandblockInfoCount = infoCount,
            BuildingCount = buildingCount,
            StaticObjectCount = objectCount,
            StructuralPortalCount = portalCount,
            StructuralPortalBuildingCount = portalBuildings,
            InputBytes = inputBytes,
            InputHash = hash.GetHashAndReset(),
            ModelRows = rows,
        };
    }
}
