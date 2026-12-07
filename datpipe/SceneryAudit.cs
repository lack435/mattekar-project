using System.Numerics;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Emits the DAT-side half of the outdoor scenery audit (issue #1578): every model the
/// outdoor world shows -- the retail scenery generator's placements (the same SceneryGen
/// replay the world placement export uses) plus LandblockInfo buildings and static
/// objects -- with per-model placement, landblock, scale, and terrain aggregates and the
/// model's own DAT facts (parts, surface classes, surface textures, composed bounds,
/// collision). The product-repo tool tools/world_art/audit_unreplaced_scenery.py joins this
/// report with the committed rendition catalog to rank what still shows retail geometry.
///
/// Reference boundary: the report carries placement counts, DIDs, dimensions and flags
/// only. No retail geometry or pixels leave the DAT.
/// </summary>
internal static class SceneryAudit
{
    public const string ReportSchema = "mattekar.scenery-audit-source.v1";

    private const int VertexDim = 9;
    private const int VertexCount = VertexDim * VertexDim;
    private const float CellLength = 24.0f;

    private sealed class ModelStats
    {
        public long GeneratedPlacements;
        public long BuildingPlacements;
        public long ObjectPlacements;
        public readonly HashSet<uint> Landblocks = new();
        public float ScaleMin = float.PositiveInfinity;
        public float ScaleMax = float.NegativeInfinity;
        public readonly long[] TerrainCounts = new long[32];

        public void Add(uint word, float scale, int terrainType, int sourceKind)
        {
            switch (sourceKind)
            {
                case 0: BuildingPlacements++; break;
                case 1: ObjectPlacements++; break;
                default: GeneratedPlacements++; break;
            }
            Landblocks.Add(word);
            ScaleMin = Math.Min(ScaleMin, scale);
            ScaleMax = Math.Max(ScaleMax, scale);
            if (terrainType >= 0 && terrainType < 32) TerrainCounts[terrainType]++;
        }
    }

    public static int Export(string outDir)
    {
        SortedDictionary<string, object> report = Compute();
        Directory.CreateDirectory(outDir);
        string path = Path.Combine(outDir, "scenery_audit_source.json");
        CharacterPresentationInventory.WriteJsonAtomic(path, report, "scenery audit source");
        Console.WriteLine($"export-scenery-audit: {((object[])report["models"]).Length} models -> {path}");
        return 0;
    }

    public static SortedDictionary<string, object> Compute()
    {
        var cellDat = Dats.Cell
            ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        DatRegion region = Dats.Portal.Get<DatRegion>(0x13000000);
        if (region.TerrainTypes.Count != 32)
        {
            throw new InvalidDataException("region must contain exactly 32 terrain types");
        }
        uint[] sceneIds = region.SceneTypes
            .SelectMany(sceneType => sceneType.Scenes)
            .Distinct()
            .ToArray();
        if (sceneIds.Any(id => !Dats.Portal.Contains(id)))
        {
            throw new InvalidDataException("region references an absent Scene record");
        }
        var scenes = sceneIds.ToDictionary(
            id => id,
            id => Dats.Portal.Get<DatScene>(id));

        uint[] landblockIds = cellDat.Ids
            .Where(id => (id & 0xFFFF) == 0xFFFF)
            .OrderBy(id => id)
            .ToArray();

        var stats = new SortedDictionary<uint, ModelStats>();
        int scanned = 0;
        foreach (uint id in landblockIds)
        {
            uint word = id >> 16;
            DatLandblock cell = Dats.Cell!.Get<DatLandblock>(id);
            if (cell.Terrain.Count != VertexCount)
            {
                throw new InvalidDataException($"landblock 0x{word:X4} has invalid dimensions");
            }

            List<ScenePlacement> statics = LandblockObjects.ReadLandblock(word) ?? new();
            foreach (ScenePlacement placement in statics)
            {
                Stat(stats, placement.ModelId).Add(
                    word, placement.scale, TerrainAt(cell, placement.pos[0], placement.pos[1]),
                    checked((int)placement.SourceKind));
            }
            foreach (SceneryGen.Placement placement in SceneryGen.Generate(word, region, scenes))
            {
                Stat(stats, placement.ModelId).Add(
                    word, placement.Scale, TerrainAt(cell, placement.Pos.X, placement.Pos.Y), 2);
            }
            if (++scanned % 8192 == 0)
            {
                Console.WriteLine($"  scan: {scanned:N0}/{landblockIds.Length:N0} landblocks, {stats.Count:N0} models");
            }
        }

        object[] rows = stats.Select(pair => ModelRow(pair.Key, pair.Value)).ToArray();
        return new SortedDictionary<string, object>(StringComparer.Ordinal)
        {
            ["landblock_count"] = landblockIds.Length,
            ["models"] = rows,
            ["placement_sources"] = new[]
            {
                "generated: SceneryGen replay of the retail scenery generator over every landblock",
                "building: LandblockInfo.Buildings entries",
                "object: LandblockInfo.Objects entries (hidden markers excluded)",
            },
            ["schema"] = ReportSchema,
            ["terrain_names"] = region.TerrainTypes
                .Select(terrain => terrain.TerrainName).ToArray(),
        };
    }

    private static ModelStats Stat(SortedDictionary<uint, ModelStats> stats, uint modelId)
    {
        if (!stats.TryGetValue(modelId, out ModelStats? entry))
        {
            entry = new ModelStats();
            stats[modelId] = entry;
        }
        return entry;
    }

    // Terrain type of the cell vertex nearest a landblock-local position (the same
    // five-bit field SceneryGen reads); outside the block it is unknown (-1).
    private static int TerrainAt(DatLandblock cell, float lx, float ly)
    {
        int vx = (int)Math.Round(lx / CellLength), vy = (int)Math.Round(ly / CellLength);
        if (vx < 0 || vy < 0 || vx >= VertexDim || vy >= VertexDim) return -1;
        return DatLandblock.TerrainType(cell.Terrain[vx * VertexDim + vy]);
    }

    private static SortedDictionary<string, object?> ModelRow(uint modelId, ModelStats stats)
    {
        var row = new SortedDictionary<string, object?>(StringComparer.Ordinal)
        {
            ["model"] = $"0x{modelId:X8}",
            ["kind"] = (modelId >> 24) == 0x02 ? "setup" : "gfxobj",
            ["generated_placements"] = stats.GeneratedPlacements,
            ["building_placements"] = stats.BuildingPlacements,
            ["object_placements"] = stats.ObjectPlacements,
            ["landblock_count"] = stats.Landblocks.Count,
            ["scale_min"] = stats.ScaleMin,
            ["scale_max"] = stats.ScaleMax,
            ["terrain_counts"] = stats.TerrainCounts,
        };
        DescribeModel(modelId, row);
        return row;
    }

    // DAT facts for one 0x01 GfxObj or 0x02 Setup: parts, surface classes and textures,
    // composed placement-frame-0 bounds, and collision. Unreadable models keep the
    // placement aggregates and record the failure instead of aborting the sweep.
    private static void DescribeModel(uint modelId, SortedDictionary<string, object?> row)
    {
        var portal = Dats.Portal;
        try
        {
            var parts = new List<(uint gfxId, DatFrame? frame, Vector3 scale)>();
            if ((modelId >> 24) == 0x02)
            {
                DatSetup setup = Dats.Portal.Get<DatSetup>(modelId);
                setup.PlacementFrames.TryGetValue(0, out IReadOnlyList<DatFrame>? placement);
                for (int i = 0; i < setup.Parts.Count; ++i)
                {
                    DatFrame? frame = placement is not null && i < placement.Count
                        ? placement[i]
                        : null;
                    Vector3 scale = i < setup.DefaultScale.Count ? setup.DefaultScale[i] : Vector3.One;
                    parts.Add((setup.Parts[i], frame, scale));
                }
                row["setup_height"] = setup.Height;
                row["setup_radius"] = setup.Radius;
                row["has_physics_bsp"] = setup.HasPhysicsBsp;
                // A setup can be an effect anchor rather than a thing to look at: lights or a
                // physics script on a few-vertex placeholder (see DegradeVisibility).
                row["carries_effects"] = setup.Lights.Count > 0 ||
                    setup.DefaultScript != 0 || setup.DefaultScriptTable != 0;
                row["collision_cylinders"] = setup.CylSpheres
                    .Select(cylinder => new SortedDictionary<string, object>(StringComparer.Ordinal)
                    {
                        ["height"] = cylinder.Height,
                        ["origin"] = new[] { cylinder.LowPoint.X, cylinder.LowPoint.Y, cylinder.LowPoint.Z },
                        ["radius"] = cylinder.Radius,
                    }).ToArray();
                row["collision_spheres"] = setup.Spheres
                    .Select(sphere => new SortedDictionary<string, object>(StringComparer.Ordinal)
                    {
                        ["origin"] = new[] { sphere.Center.X, sphere.Center.Y, sphere.Center.Z },
                        ["radius"] = sphere.Radius,
                    }).ToArray();
            }
            else
            {
                parts.Add((modelId, null, Vector3.One));
            }

            var surfaceIds = new SortedSet<uint>();
            var surfaceTextureIds = new SortedSet<uint>();
            var textureIds = new SortedSet<uint>();
            int imageSurfaces = 0, clipMapSurfaces = 0, solidSurfaces = 0, translucentSurfaces = 0;
            long vertices = 0, drawingPolygons = 0, physicsPolygons = 0;
            bool anyDrawing = false;
            Vector3 min = new(float.PositiveInfinity), max = new(float.NegativeInfinity);
            var partIds = new List<string>();
            foreach ((uint gfxId, DatFrame? frame, Vector3 scale) in parts)
            {
                partIds.Add($"0x{gfxId:X8}");
                if ((gfxId >> 24) != 0x01 || !portal.Contains(gfxId)) continue;
                DatGfxObj gfx = Dats.Portal.Get<DatGfxObj>(gfxId);
                vertices += gfx.VertexArray.Vertices.Count;
                long drawable = DrawablePolygons(gfx);
                drawingPolygons += drawable;
                physicsPolygons += gfx.PhysicsPolygons.Count;
                anyDrawing |= drawable > 0;
                foreach (uint surfaceId in gfx.Surfaces)
                {
                    if (!surfaceIds.Add(surfaceId)) continue;
                    if ((surfaceId >> 24) != 0x08 || !portal.Contains(surfaceId)) continue;
                    SurfaceMaterial surface = Dats.Portal.Get<SurfaceMaterial>(surfaceId);
                    bool image = surface.Type.HasFlag(SurfaceFlags.Base1Image);
                    bool clip = surface.Type.HasFlag(SurfaceFlags.Base1ClipMap);
                    if (clip) clipMapSurfaces++;
                    else if (image) imageSurfaces++;
                    else solidSurfaces++;
                    if (surface.Type.HasFlag(SurfaceFlags.Translucent) || surface.Translucency > 0f)
                    {
                        translucentSurfaces++;
                    }
                    if (!(image || clip) || surface.OrigTextureId == 0) continue;
                    uint textureRef = surface.OrigTextureId;
                    if ((textureRef >> 24) == 0x05)
                    {
                        surfaceTextureIds.Add(textureRef);
                        if (portal.Contains(textureRef))
                        {
                            foreach (uint texture in Dats.Portal.Get<ImgTex>(textureRef).Textures)
                            {
                                textureIds.Add(texture);
                            }
                        }
                    }
                    else if ((textureRef >> 24) == 0x06)
                    {
                        textureIds.Add(textureRef);
                    }
                }
                foreach (DatVertex vertex in gfx.VertexArray.Vertices.Values)
                {
                    Vector3 local = vertex.Origin * scale;
                    Vector3 point = frame is null
                        ? local
                        : Vector3.Transform(local, frame.Orientation) + frame.Origin;
                    min = Vector3.Min(min, point);
                    max = Vector3.Max(max, point);
                }
            }
            row["parts"] = partIds.ToArray();
            row["part_count"] = partIds.Count;
            row["vertex_count"] = vertices;
            row["drawing_polygon_count"] = drawingPolygons;
            row["physics_polygon_count"] = physicsPolygons;
            row["has_drawing"] = anyDrawing;
            row["surface_count"] = surfaceIds.Count;
            row["image_surface_count"] = imageSurfaces;
            row["clipmap_surface_count"] = clipMapSurfaces;
            row["solid_surface_count"] = solidSurfaces;
            row["translucent_surface_count"] = translucentSurfaces;
            row["surface_texture_ids"] = surfaceTextureIds.Select(id => $"0x{id:X8}").ToArray();
            row["texture_ids"] = textureIds.Select(id => $"0x{id:X8}").ToArray();
            row["bounds"] = vertices == 0
                ? null
                : new SortedDictionary<string, object>(StringComparer.Ordinal)
                {
                    ["max"] = new[] { max.X, max.Y, max.Z },
                    ["min"] = new[] { min.X, min.Y, min.Z },
                };
        }
        catch (Exception exception)
        {
            row["read_error"] = exception.Message;
        }
    }

    // Polygons retail actually draws: the exporter's face policy drops drawing-BSP portals
    // (building apertures) and fully transparent faces, so an invisible effect anchor
    // does not count as geometry.
    private static long DrawablePolygons(DatGfxObj gfx)
    {
        HashSet<ushort> drawingPortals = Exporter.DrawingPortalPolygons(gfx);
        long drawable = 0;
        foreach ((ushort polygonId, DatPolygon polygon) in gfx.Polygons)
        {
            if (polygon.VertexIds.Count >= 3 && Exporter.ObjectDrawFaces(
                    polygon, gfx.Surfaces, drawingPortals.Contains(polygonId)).Any()) drawable++;
        }
        return drawable;
    }
}
