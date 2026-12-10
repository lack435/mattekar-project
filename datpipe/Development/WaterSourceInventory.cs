using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Emits the direct-DAT source inventory for the first ADR 0031 P0 slice.
/// Exterior type 0x10 is source-classified as ordinary water. EnvCell surfaces
/// are inventoried by exact identity and polygon use, but remain Unknown until
/// the separately reviewed water-surface registry accepts them.
/// </summary>
internal static class WaterSourceInventory
{
    public const string ReportSchema = "mattekar.water-source-inventory.v1";
    public const string SourceSchema = "mattekar.water-source-corpus.v1";

    private const string SourceDomain = "MATTEKAR-WATER-SOURCE-CORPUS-V1";
    private const int VertexDim = 9;
    private const int CellDim = 8;
    private const int VertexCount = VertexDim * VertexDim;
    private const int WaterType = 0x10;

    private sealed record RecordSetResult(
        string Domain,
        int RecordCount,
        long PayloadBytes,
        string Sha256,
        long UnconsumedBytes);

    private sealed record Sample(bool Water, byte HeightIndex, ushort Terrain);

    private sealed record ComponentSummary(
        long Seed,
        int SampleCount,
        int MinimumX,
        int MaximumX,
        int MinimumY,
        int MaximumY,
        int MinimumElevationMillimeters,
        int MaximumElevationMillimeters,
        int MaximumAdjacentElevationDeltaMillimeters,
        int NonzeroElevationEdgeCount,
        int WaterWaterEdgeCount,
        int WaterNonType0x10EdgeCount,
        int WaterMissingEdgeCount);

    private sealed class SurfaceUse
    {
        public long EnvCellSlotUses;
        public long PolygonSideUses;
    }

    public static int Export(string outDir)
    {
        SortedDictionary<string, object> report = Compute();
        Directory.CreateDirectory(outDir);
        string path = Path.Combine(outDir, "source_inventory_v1.json");
        CharacterPresentationInventory.WriteJsonAtomic(path, report, "water source inventory");
        Console.WriteLine(
            $"export-water-source-inventory: source={report["source_identity_sha256"]} -> {path}");
        return 0;
    }

    public static SortedDictionary<string, object> Compute()
    {
        var cellDat = Dats.Cell
            ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        DatRegion region = Dats.Portal.Get<DatRegion>(0x13000000);
        if (region.LandHeightTable.Count != 256 ||
            region.LandHeightTable.Any(value => !float.IsFinite(value)))
        {
            throw new InvalidDataException("region height table must contain 256 finite values");
        }

        uint[] landblockIds = cellDat.Ids
            .Where(id => (id & 0xFFFF) == 0xFFFF)
            .OrderBy(id => id)
            .ToArray();
        uint[] envCellIds = cellDat.Ids
            .Where(id => (id & 0xFFFF) is >= 0x0100 and <= 0xFFFD)
            .OrderBy(id => id)
            .ToArray();
        uint[] landblockInfoIds = cellDat.Ids
            .Where(id => (id & 0xFFFF) == 0xFFFE)
            .OrderBy(id => id)
            .ToArray();
        if (landblockIds.Length == 0)
        {
            throw new InvalidDataException("retail DAT contains no surface landblocks");
        }

        var terrainTypeCounts = new long[32];
        var samples = new Dictionary<long, Sample>();
        long duplicateSampleCount = 0;
        long conflictingSampleCount = 0;
        long recordVertexCount = 0;
        long recordWaterVertexCount = 0;
        long dryCellCount = 0;
        long mixedCellCount = 0;
        long waterCellCount = 0;
        long dryLandblockCount = 0;
        long mixedLandblockCount = 0;
        long waterLandblockCount = 0;

        foreach (uint id in landblockIds)
        {
            uint word = id >> 16;
            int blockX = checked((int)(word >> 8));
            int blockY = checked((int)(word & 0xFF));
            if (blockX > 254 || blockY > 254)
            {
                throw new InvalidDataException($"surface landblock 0x{word:X4} is outside 0..254");
            }
            DatLandblock cell = Dats.Cell!.Get<DatLandblock>(id);
            if (cell.Terrain.Count != VertexCount || cell.Height.Count != VertexCount)
            {
                throw new InvalidDataException($"surface landblock 0x{word:X4} has invalid dimensions");
            }

            int blockWaterVertices = 0;
            for (int localX = 0; localX < VertexDim; ++localX)
            {
                for (int localY = 0; localY < VertexDim; ++localY)
                {
                    int index = VertexDim * localX + localY;
                    ushort terrain = cell.Terrain[index];
                    int terrainType = DatLandblock.TerrainType(terrain);
                    bool water = terrainType == WaterType;
                    terrainTypeCounts[terrainType]++;
                    recordVertexCount++;
                    if (water)
                    {
                        recordWaterVertexCount++;
                        blockWaterVertices++;
                    }

                    int globalX = blockX * CellDim + localX;
                    int globalY = blockY * CellDim + localY;
                    long key = SampleKey(globalX, globalY);
                    var sample = new Sample(water, cell.Height[index], terrain);
                    if (!samples.TryAdd(key, sample))
                    {
                        duplicateSampleCount++;
                        Sample existing = samples[key];
                        if (existing.Water != sample.Water ||
                            existing.HeightIndex != sample.HeightIndex ||
                            existing.Terrain != sample.Terrain)
                        {
                            conflictingSampleCount++;
                        }
                    }
                }
            }

            if (blockWaterVertices == 0)
            {
                dryLandblockCount++;
            }
            else if (blockWaterVertices == VertexCount)
            {
                waterLandblockCount++;
            }
            else
            {
                mixedLandblockCount++;
            }

            for (int cellX = 0; cellX < CellDim; ++cellX)
            {
                for (int cellY = 0; cellY < CellDim; ++cellY)
                {
                    int index = VertexDim * cellX + cellY;
                    int waterCorners = 0;
                    waterCorners += IsWater(cell.Terrain[index]) ? 1 : 0;
                    waterCorners += IsWater(cell.Terrain[index + 1]) ? 1 : 0;
                    waterCorners += IsWater(cell.Terrain[index + VertexDim]) ? 1 : 0;
                    waterCorners += IsWater(cell.Terrain[index + VertexDim + 1]) ? 1 : 0;
                    if (waterCorners == 0) dryCellCount++;
                    else if (waterCorners == 4) waterCellCount++;
                    else mixedCellCount++;
                }
            }
        }

        long uniqueWaterSamples = samples.Values.LongCount(sample => sample.Water);
        long uniqueDrySamples = samples.Count - uniqueWaterSamples;
        List<ComponentSummary> components = BuildComponents(samples, region.LandHeightTable);

        var referencedEnvironmentIds = new HashSet<uint>();
        var referencedSurfaceIds = new HashSet<uint>();
        var surfaceUses = new Dictionary<uint, SurfaceUse>();
        var shapeVariants = new HashSet<string>(StringComparer.Ordinal);
        var cutoffByWord = new Dictionary<uint, uint?>();
        long realEnvCellCount = 0;
        long orphanEnvCellCount = 0;
        long envCellWithoutInfoCount = 0;
        long envCellSurfaceSlotCount = 0;
        long missingEnvironmentCount = 0;
        long missingCellStructureCount = 0;
        long invalidPolygonSurfaceIndexCount = 0;
        long polygonSideReferenceCount = 0;

        foreach (uint id in envCellIds)
        {
            uint word = id >> 16;
            uint index = id & 0xFFFF;
            if (!cutoffByWord.TryGetValue(word, out uint? cutoff))
            {
                cutoff = EnvCells.RealCellCutoff(word);
                cutoffByWord[word] = cutoff;
            }
            if (cutoff is not null && index >= cutoff.Value)
            {
                orphanEnvCellCount++;
                continue;
            }
            if (cutoff is null)
            {
                envCellWithoutInfoCount++;
            }

            realEnvCellCount++;
            DatEnvCell cell = Dats.Cell!.Get<DatEnvCell>(id);
            referencedEnvironmentIds.Add(cell.EnvironmentId);
            string variant = $"{cell.EnvironmentId:X8}/{cell.CellStructure:X4}/" +
                string.Join(",", cell.Surfaces.Select(surface => surface.ToString("X8")));
            shapeVariants.Add(variant);
            foreach (uint surfaceId in cell.Surfaces)
            {
                referencedSurfaceIds.Add(surfaceId);
                SurfaceUse use = GetSurfaceUse(surfaceUses, surfaceId);
                use.EnvCellSlotUses++;
                envCellSurfaceSlotCount++;
            }

            if (!Dats.Portal.Contains(cell.EnvironmentId))
            {
                missingEnvironmentCount++;
                continue;
            }
            var environment = Dats.Portal.Get<DatEnvironment>(
                cell.EnvironmentId);
            if (!environment.Cells.TryGetValue(cell.CellStructure, out DatCellStruct? structure))
            {
                missingCellStructureCount++;
                continue;
            }
            foreach (DatPolygon polygon in structure.Polygons.Values)
            {
                // Count the same authored side/material references that the mesh exporters emit.
                if (polygon.VertexIds.Count < 3) continue;
                foreach (var face in Exporter.CellDrawFaces(polygon))
                {
                    CountPolygonSurface(
                        Exporter.DrawSurfaceIndex(polygon, face), cell.Surfaces, surfaceUses,
                        ref polygonSideReferenceCount, ref invalidPolygonSurfaceIndexCount);
                }
            }
        }

        uint[] environmentIds = referencedEnvironmentIds
            .Where(Dats.Portal.Contains)
            .OrderBy(id => id)
            .ToArray();
        uint[] surfaceIds = referencedSurfaceIds
            .Where(Dats.Portal.Contains)
            .OrderBy(id => id)
            .ToArray();
        int missingSurfaceCount = referencedSurfaceIds.Count - surfaceIds.Length;
        if (missingSurfaceCount != 0)
        {
            throw new InvalidDataException(
                $"{missingSurfaceCount} referenced EnvCell Surface DID(s) are absent from client_portal.dat");
        }

        RecordSetResult[] recordSets =
        {
            HashOwnRecords<DatEnvCell>("cell-envcell", envCellIds, Dats.Cell!),
            HashOwnRecords<DatLandblock>("cell-landblock", landblockIds, Dats.Cell!),
            HashOwnRecords<DatLandblockInfo>("cell-landblock-info", landblockInfoIds, Dats.Cell!),
            HashOwnRecords<DatEnvironment>(
                "portal-environment-referenced", environmentIds, Dats.Portal),
            HashOwnRecords<DatRegion>("portal-region", new uint[] { 0x13000000 }, Dats.Portal),
            HashOwnRecords<SurfaceMaterial>("portal-surface-referenced", surfaceIds, Dats.Portal, embeddedId: false),
        };
        string sourceIdentity = SourceIdentity(recordSets);

        var report = new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["exterior"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["type_0x10_component_count"] = components.Count,
                ["components"] = components.Select(ComponentJson).ToArray(),
                ["duplicate_global_sample_count"] = duplicateSampleCount,
                ["duplicate_global_sample_conflict_count"] = conflictingSampleCount,
                ["landblock_type_0x10_classes"] = new SortedDictionary<string, long>(StringComparer.Ordinal)
                {
                    ["all_type_0x10"] = waterLandblockCount,
                    ["mixed_type_0x10"] = mixedLandblockCount,
                    ["no_type_0x10"] = dryLandblockCount,
                },
                ["landblock_count"] = landblockIds.Length,
                ["raw_cell_type_0x10_classes"] = new SortedDictionary<string, long>(StringComparer.Ordinal)
                {
                    ["all_type_0x10"] = waterCellCount,
                    ["mixed_type_0x10"] = mixedCellCount,
                    ["no_type_0x10"] = dryCellCount,
                },
                ["record_vertex_count"] = recordVertexCount,
                ["record_type_0x10_vertex_count"] = recordWaterVertexCount,
                ["terrain_type_counts"] = TerrainTypeCounts(region, terrainTypeCounts),
                ["unique_non_type_0x10_sample_count"] = uniqueDrySamples,
                ["unique_global_sample_count"] = samples.Count,
                ["unique_type_0x10_sample_count"] = uniqueWaterSamples,
                ["water_terrain_type"] = WaterType,
            },
            ["interior"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["classification_status"] = "registry-required-all-surface-identities-unknown",
                ["envcell_record_count"] = envCellIds.Length,
                ["envcell_surface_slot_count"] = envCellSurfaceSlotCount,
                ["envcell_without_landblock_info_count"] = envCellWithoutInfoCount,
                ["invalid_polygon_surface_index_count"] = invalidPolygonSurfaceIndexCount,
                ["missing_cell_structure_count"] = missingCellStructureCount,
                ["missing_environment_count"] = missingEnvironmentCount,
                ["missing_referenced_surface_count"] = missingSurfaceCount,
                ["orphan_envcell_count"] = orphanEnvCellCount,
                ["polygon_side_reference_count"] = polygonSideReferenceCount,
                ["real_envcell_count"] = realEnvCellCount,
                ["referenced_environment_count"] = referencedEnvironmentIds.Count,
                ["referenced_surface_count"] = referencedSurfaceIds.Count,
                ["shape_surface_variant_count"] = shapeVariants.Count,
                ["surface_catalog_fields"] = SurfaceCatalogFields,
                ["surface_catalog_rows"] = SurfaceCatalog(surfaceUses),
            },
            ["report_identity_sha256"] = "",
            ["schema"] = ReportSchema,
            ["source_basis"] = new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["normalization"] = "ascending uint32 record id, uint32 payload length, exact decompressed DAT record bytes",
                ["record_sets"] = recordSets.OrderBy(row => row.Domain, StringComparer.Ordinal)
                    .Select(RecordSetJson).ToArray(),
                ["schema"] = SourceSchema,
            },
            ["source_identity_sha256"] = sourceIdentity,
            ["unresolved_evidence"] = new[]
            {
                "accepted ACWB ACWT and ACWM bytes schemas and bounds",
                "accepted exterior coverage interpolation triangle ownership and shoreline iso-boundary",
                "accepted body class thresholds overrides and stable body region tile identities",
                "accepted EnvCell ordinary-water special-fluid NotFluid and Unknown registry",
                "accepted Classic reference matrix and live ownership evidence",
                "accepted parser mesh component tile reflection field stamp memory and generation limits",
            },
        };
        report["report_identity_sha256"] = ReportIdentity(report);
        return report;
    }

    public static int SelfTest()
    {
        var rows = new[]
        {
            new RecordSetResult("cell-landblock", 2, 20, new string('a', 64), 0),
            new RecordSetResult("portal-region", 1, 10, new string('b', 64), 0),
        };
        string first = SourceIdentity(rows);
        string second = SourceIdentity(rows.Reverse());
        const string Expected = "673c9c63dba3184e3cd1059a36dbc5484de2570dc30cbc323f1e462080106fb4";
        if (first != Expected || first != second)
        {
            throw new InvalidDataException("water source identity is not canonical");
        }
        if (SourceIdentity(new[] { rows[0] with { PayloadBytes = 21 }, rows[1] }) == first ||
            SourceIdentity(new[] { rows[0] with { Domain = "other" }, rows[1] }) == first ||
            SourceIdentity(new[] { rows[0] with { Sha256 = new string('c', 64) }, rows[1] }) == first ||
            SourceIdentity(new[] { rows[0] with { UnconsumedBytes = 1 }, rows[1] }) == first)
        {
            throw new InvalidDataException("water source identity omits record-set fields");
        }
        Console.WriteLine("water-source-inventory-self-test: PASS");
        return 0;
    }

    private static bool IsWater(ushort terrain) =>
        DatLandblock.TerrainType(terrain) == WaterType;

    private static long SampleKey(int x, int y) => ((long)x << 32) | (uint)y;

    private static (int X, int Y) SampleCoordinates(long key) =>
        ((int)(key >> 32), (int)(uint)key);

    private static List<ComponentSummary> BuildComponents(
        IReadOnlyDictionary<long, Sample> samples,
        IReadOnlyList<float> heightTable)
    {
        var unseen = new HashSet<long>(samples
            .Where(pair => pair.Value.Water)
            .Select(pair => pair.Key));
        var components = new List<ComponentSummary>();
        var queue = new Queue<long>();
        while (unseen.Count > 0)
        {
            long seed = unseen.Min();
            unseen.Remove(seed);
            queue.Enqueue(seed);
            int count = 0;
            int minX = int.MaxValue, maxX = int.MinValue;
            int minY = int.MaxValue, maxY = int.MinValue;
            int minElevation = int.MaxValue, maxElevation = int.MinValue;
            int maximumElevationDelta = 0;
            int nonzeroElevationEdges = 0;
            int waterWaterEdges = 0;
            int dryEdges = 0, missingEdges = 0;
            while (queue.Count > 0)
            {
                long key = queue.Dequeue();
                Sample sample = samples[key];
                (int x, int y) = SampleCoordinates(key);
                count++;
                minX = Math.Min(minX, x); maxX = Math.Max(maxX, x);
                minY = Math.Min(minY, y); maxY = Math.Max(maxY, y);
                int elevation = checked((int)Math.Round(
                    heightTable[sample.HeightIndex] * 1000.0,
                    MidpointRounding.AwayFromZero));
                minElevation = Math.Min(minElevation, elevation);
                maxElevation = Math.Max(maxElevation, elevation);
                foreach ((int dx, int dy) in NeighborOffsets)
                {
                    long neighborKey = SampleKey(x + dx, y + dy);
                    if (!samples.TryGetValue(neighborKey, out Sample? neighbor))
                    {
                        missingEdges++;
                    }
                    else if (!neighbor.Water)
                    {
                        dryEdges++;
                    }
                    else
                    {
                        if (neighborKey > key)
                        {
                            int neighborElevation = checked((int)Math.Round(
                                heightTable[neighbor.HeightIndex] * 1000.0,
                                MidpointRounding.AwayFromZero));
                            int delta = Math.Abs(neighborElevation - elevation);
                            waterWaterEdges++;
                            if (delta > 0) nonzeroElevationEdges++;
                            maximumElevationDelta = Math.Max(maximumElevationDelta, delta);
                        }
                        if (unseen.Remove(neighborKey))
                        {
                            queue.Enqueue(neighborKey);
                        }
                    }
                }
            }
            components.Add(new ComponentSummary(
                seed, count, minX, maxX, minY, maxY, minElevation, maxElevation,
                maximumElevationDelta, nonzeroElevationEdges, waterWaterEdges,
                dryEdges, missingEdges));
        }
        return components
            .OrderByDescending(component => component.SampleCount)
            .ThenBy(component => component.Seed)
            .ToList();
    }

    private static readonly (int X, int Y)[] NeighborOffsets =
    {
        (-1, 0),
        (0, -1),
        (0, 1),
        (1, 0),
    };

    private static SortedDictionary<string, object> ComponentJson(ComponentSummary component)
    {
        (int seedX, int seedY) = SampleCoordinates(component.Seed);
        return new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["classification"] = "unclassified-type-0x10-component",
            ["maximum_elevation_millimeters"] = component.MaximumElevationMillimeters,
            ["maximum_adjacent_elevation_delta_millimeters"] =
                component.MaximumAdjacentElevationDeltaMillimeters,
            ["maximum_x"] = component.MaximumX,
            ["maximum_y"] = component.MaximumY,
            ["minimum_elevation_millimeters"] = component.MinimumElevationMillimeters,
            ["minimum_x"] = component.MinimumX,
            ["minimum_y"] = component.MinimumY,
            ["nonzero_elevation_edge_count"] = component.NonzeroElevationEdgeCount,
            ["sample_count"] = component.SampleCount,
            ["seed_x"] = seedX,
            ["seed_y"] = seedY,
            ["type_0x10_edge_count"] = component.WaterWaterEdgeCount,
            ["type_0x10_missing_edge_count"] = component.WaterMissingEdgeCount,
            ["type_0x10_non_type_0x10_edge_count"] = component.WaterNonType0x10EdgeCount,
        };
    }

    private static SortedDictionary<string, object>[] TerrainTypeCounts(
        DatRegion region,
        IReadOnlyList<long> counts)
    {
        var result = new List<SortedDictionary<string, object>>();
        for (int type = 0; type < counts.Count; ++type)
        {
            string name = type < region.TerrainTypes.Count
                ? region.TerrainTypes[type].TerrainName
                : "";
            result.Add(new SortedDictionary<string, object>(StringComparer.Ordinal)
            {
                ["classification"] = type == WaterType ? "OrdinaryWater" : "Unknown",
                ["name"] = name,
                ["terrain_type"] = type,
                ["vertex_count"] = counts[type],
            });
        }
        return result.ToArray();
    }

    private static SurfaceUse GetSurfaceUse(
        IDictionary<uint, SurfaceUse> uses,
        uint surfaceId)
    {
        if (!uses.TryGetValue(surfaceId, out SurfaceUse? use))
        {
            use = new SurfaceUse();
            uses[surfaceId] = use;
        }
        return use;
    }

    private static void CountPolygonSurface(
        int surfaceIndex,
        IReadOnlyList<uint> surfaces,
        IDictionary<uint, SurfaceUse> uses,
        ref long polygonSideReferenceCount,
        ref long invalidPolygonSurfaceIndexCount)
    {
        if (surfaceIndex < 0 || surfaceIndex >= surfaces.Count)
        {
            invalidPolygonSurfaceIndexCount++;
            return;
        }
        GetSurfaceUse(uses, surfaces[surfaceIndex]).PolygonSideUses++;
        polygonSideReferenceCount++;
    }

    private static readonly string[] SurfaceCatalogFields =
    {
        "classification",
        "color_value",
        "diffuse_millionths",
        "envcell_slot_use_count",
        "luminosity_millionths",
        "original_palette_id",
        "original_texture_id",
        "polygon_side_use_count",
        "surface_id",
        "surface_type",
        "translucency_millionths",
    };

    private static object[][] SurfaceCatalog(
        IReadOnlyDictionary<uint, SurfaceUse> uses)
    {
        var rows = new List<object[]>();
        foreach ((uint id, SurfaceUse use) in uses.OrderBy(pair => pair.Key))
        {
            SurfaceMaterial surface = Dats.Portal.Get<SurfaceMaterial>(id);
            rows.Add(new object[]
            {
                "Unknown",
                surface.ColorValue,
                ToMillionths(surface.Diffuse),
                use.EnvCellSlotUses,
                ToMillionths(surface.Luminosity),
                $"0x{surface.OrigPaletteId:X8}",
                $"0x{surface.OrigTextureId:X8}",
                use.PolygonSideUses,
                $"0x{id:X8}",
                checked((uint)surface.Type),
                ToMillionths(surface.Translucency),
            });
        }
        return rows.ToArray();
    }

    private static int ToMillionths(float value)
    {
        if (!float.IsFinite(value))
        {
            throw new InvalidDataException("referenced Surface contains a non-finite scalar");
        }
        return checked((int)Math.Round(value * 1_000_000.0, MidpointRounding.AwayFromZero));
    }

    // HashRecords for a type datpipe parses itself (issue #3982): the same domain hash over the raw
    // record bytes, and the bytes its layout leaves unread. A 0x08 surface carries no embedded id;
    // other records must lead with their own.
    private static RecordSetResult HashOwnRecords<ObjectType>(string domain, IReadOnlyList<uint> ids, DatContainer dat,
        bool embeddedId = true)
        where ObjectType : class, IDatObject<ObjectType>
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(Encoding.ASCII.GetBytes(SourceDomain + "/" + domain + "\0"));
        long payloadBytes = 0;
        long unconsumedBytes = 0;
        foreach (uint id in ids)
        {
            byte[] payload = dat.ReadBytes(id);
            payloadBytes = checked(payloadBytes + payload.Length);
            AppendUInt32(hash, id);
            AppendUInt32(hash, checked((uint)payload.Length));
            hash.AppendData(payload);
            var cursor = new DatCursor(payload);
            try
            {
                ObjectType.Unpack(id, ref cursor);
            }
            catch (Exception exception)
            {
                throw new InvalidDataException(
                    $"cannot parse {domain} record 0x{id:X8}: {exception.Message}", exception);
            }
            unconsumedBytes = checked(unconsumedBytes + cursor.Remaining);
            uint embedded = payload.Length >= 4 ? BinaryPrimitives.ReadUInt32LittleEndian(payload) : 0;
            if (embeddedId && embedded != id)
            {
                throw new InvalidDataException(
                    $"{domain} record 0x{id:X8} decoded embedded id 0x{embedded:X8}");
            }
        }
        return new RecordSetResult(
            domain,
            ids.Count,
            payloadBytes,
            Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant(),
            unconsumedBytes);
    }

    private static SortedDictionary<string, object> RecordSetJson(RecordSetResult row) =>
        new(StringComparer.Ordinal)
        {
            ["domain"] = row.Domain,
            ["payload_bytes"] = row.PayloadBytes,
            ["record_count"] = row.RecordCount,
            ["sha256"] = row.Sha256,
            ["unconsumed_bytes"] = row.UnconsumedBytes,
        };

    private static string SourceIdentity(IEnumerable<RecordSetResult> rows)
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(Encoding.ASCII.GetBytes(SourceDomain + "\0"));
        foreach (RecordSetResult row in rows.OrderBy(row => row.Domain, StringComparer.Ordinal))
        {
            byte[] domain = Encoding.ASCII.GetBytes(row.Domain);
            AppendUInt32(hash, checked((uint)domain.Length));
            hash.AppendData(domain);
            AppendUInt32(hash, checked((uint)row.RecordCount));
            AppendUInt64(hash, checked((ulong)row.PayloadBytes));
            hash.AppendData(Convert.FromHexString(row.Sha256));
            AppendUInt64(hash, checked((ulong)row.UnconsumedBytes));
        }
        return Convert.ToHexString(hash.GetHashAndReset()).ToLowerInvariant();
    }

    private static string ReportIdentity(SortedDictionary<string, object> report)
    {
        var identityBasis = new SortedDictionary<string, object>(report, StringComparer.Ordinal);
        identityBasis.Remove("report_identity_sha256");
        return Convert.ToHexString(SHA256.HashData(
            CharacterPresentationInventory.CanonicalJsonBytes(
                identityBasis, "water source inventory identity basis")))
            .ToLowerInvariant();
    }

    private static void AppendUInt32(IncrementalHash hash, uint value)
    {
        Span<byte> bytes = stackalloc byte[sizeof(uint)];
        BinaryPrimitives.WriteUInt32LittleEndian(bytes, value);
        hash.AppendData(bytes);
    }

    private static void AppendUInt64(IncrementalHash hash, ulong value)
    {
        Span<byte> bytes = stackalloc byte[sizeof(ulong)];
        BinaryPrimitives.WriteUInt64LittleEndian(bytes, value);
        hash.AppendData(bytes);
    }
}
