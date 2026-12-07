using System.Numerics;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Exports every building portal APERTURE in a region as landblock-local geometry, for the offline
/// town footpath investigation (issue #1325).
///
/// A surface building's LandblockInfo BuildInfo carries one CBldPortal per opening in its exterior
/// shell (doors AND windows AND the ceiling links between its own interior cells). Each entry names
/// the interior EnvCell it opens into (OtherCellId) and the index into that cell's CellStruct.Portals
/// list (OtherPortalId); the referenced drawing polygon is the aperture itself, in cell-local metres.
/// Nothing in the DAT labels an opening as a door: the classifier downstream uses the geometry
/// emitted here (a vertical polygon of walkable width and height whose sill sits near the terrain).
/// This exporter therefore computes and never classifies.
///
/// Output: building_portals.json -- {"blocks": {"0xWWWW": {"buildings": [...]}}}, one record per
/// building (ordinal, ACPL v2 placement id, model, frame) with one aperture record per portal:
/// vertices/center in landblock-local metres, the unit normal, the horizontal outward direction
/// (away from the interior cell's vertex centroid), width and height along the aperture plane,
/// the sill height, and the source terrain height at the aperture centre.
/// </summary>
internal static class BuildingPortals
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(uint center, int radius, string outDir, string datDir)
    {
        var c = center <= 0xFFFF ? center : (center >> 16);
        int cx = (int)((c >> 8) & 0xFF), cy = (int)(c & 0xFF);
        var words = new List<uint>();
        for (var dx = -radius; dx <= radius; dx++)
            for (var dy = -radius; dy <= radius; dy++)
            {
                int x = cx + dx, y = cy + dy;
                if (x < 0 || x > 0xFF || y < 0 || y > 0xFF) continue;
                words.Add((uint)((x << 8) | y));
            }
        var header = new Dictionary<string, object> { ["center"] = $"0x{c:X4}", ["radius"] = radius };
        return Write(words, header, $"datpipe --dat <dat> export-building-portals 0x{c:X4} {radius}",
            $"center 0x{c:X4} radius {radius}", outDir, datDir, requireBuildings: true);
    }

    /// <summary>The landblocks listed in <paramref name="wordsPath"/>, one id per line (the world
    /// town wear scope). The output names every listed landblock under "words", so a reader can
    /// tell a landblock without buildings from one the export never covered.</summary>
    public static int ExportWords(string wordsPath, string outDir, string datDir)
    {
        var words = File.ReadAllLines(wordsPath).Select(line => line.Trim()).Where(line => line.Length > 0)
            .Select(line => Program.ParseId(line)).Select(id => id <= 0xFFFF ? id : id >> 16)
            .Distinct().OrderBy(word => word).ToList();
        if (words.Count == 0) { Console.Error.WriteLine($"export-building-portals: {wordsPath} lists no landblocks"); return 1; }
        var header = new Dictionary<string, object> { ["words"] = words.Select(word => $"0x{word:X4}").ToArray() };
        return Write(words, header, "datpipe --dat <dat> export-building-portals --words <file>",
            $"{words.Count} listed landblocks", outDir, datDir, requireBuildings: false);
    }

    private static int Write(IReadOnlyList<uint> words, Dictionary<string, object> header, string command,
        string label, string outDir, string datDir, bool requireBuildings)
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded (needs loadCell=true; close the running client and retry)");
            return 1;
        }
        Directory.CreateDirectory(outDir);
        var table = Dats.Portal.Get<DatRegion>(0x13000000).LandHeightTable;
        var envCache = new Dictionary<uint, DatEnvironment?>();
        var blocks = new SortedDictionary<string, object>();
        int buildingCount = 0, apertureCount = 0;
        foreach (var word in words)
        {
            var buildings = ReadBlock(word, table, envCache, ref apertureCount);
            if (buildings.Count == 0) continue;
            blocks[$"0x{word:X4}"] = new Dictionary<string, object> { ["buildings"] = buildings };
            buildingCount += buildings.Count;
        }
        var document = new Dictionary<string, object>
        {
            ["schema"] = "mattekar.building-portals.v1",
            ["generator"] = "datpipe",
            ["units"] = "landblock-local metres, AC right-handed Z-up",
        };
        foreach (var (key, value) in header) document[key] = value;
        // Provenance travels with the artifact so a regenerated file stays reviewable:
        // the DATs it was read from and the exact command that produces it.
        document["provenance"] = new Dictionary<string, object>
        {
            ["command"] = command,
            ["dat_dir"] = Path.GetFileName(Path.GetFullPath(datDir).TrimEnd(Path.DirectorySeparatorChar)),
            ["client_cell_1_sha256"] = FileSha256(Path.Combine(datDir, "client_cell_1.dat")),
            ["client_portal_sha256"] = FileSha256(Path.Combine(datDir, "client_portal.dat")),
        };
        document["blocks"] = blocks;
        var path = Path.Combine(outDir, "building_portals.json");
        File.WriteAllText(path, JsonSerializer.Serialize(document, Json));
        Console.WriteLine($"export-building-portals: {label} -> {blocks.Count} blocks, {buildingCount} buildings, {apertureCount} apertures");
        Console.WriteLine($"  -> {path}");
        return blocks.Count > 0 || !requireBuildings ? 0 : 1;
    }

    private static string FileSha256(string path)
    {
        if (!File.Exists(path)) return "missing";
        using var stream = File.OpenRead(path);
        return Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(stream)).ToLowerInvariant();
    }

    private static List<object> ReadBlock(uint word, IReadOnlyList<float> table,
        Dictionary<uint, DatEnvironment?> envCache, ref int apertureCount)
    {
        var result = new List<object>();
        var infoId = (word << 16) | 0xFFFE;
        if (!Dats.Cell!.Contains(infoId)) return result;
        var info = Dats.Cell!.Get<DatLandblockInfo>(infoId);
        var terrainZ = EnvCells.BuildHeightSampler(word, table);
        // The same stable ids the ACPL manifest carries, so a building joins landblock_objects.bin.
        var placements = LandblockObjects.ReadLandblock(word) ?? new List<ScenePlacement>();
        PlacementBin.AssignStableIds(placements);
        var placementIds = placements.Where(p => p.SourceKind == 0)
            .ToDictionary(p => p.SourceOrdinal, p => p.placement_id);
        // Steps are often their own static beside the building, so every placement's level faces count.
        List<Tread>? treads = null;
        for (int bi = 0; bi < info.Buildings.Count; bi++)
        {
            var b = info.Buildings[bi];
            var apertures = new List<object>();
            for (int pi = 0; pi < b.Portals.Count; pi++)
            {
                var portal = b.Portals[pi];
                var aperture = ReadAperture(word, portal.OtherCellId, portal.OtherPortalId, envCache, terrainZ);
                if (aperture is not null)
                {
                    treads ??= LevelTreads(placements);
                    var access = GroundAccess(aperture, treads, terrainZ);
                    if (access is not null)
                    {
                        var (point, down) = access.Value;
                        aperture["ground_access"] = new[] { point.X, point.Y };
                        aperture["ground_access_outward"] = new[] { down.X, down.Y };
                    }
                }
                var record = new Dictionary<string, object?>
                {
                    ["index"] = pi,
                    ["other_cell"] = $"0x{portal.OtherCellId:X4}",
                    ["other_portal"] = portal.OtherPortalId,
                    ["flags"] = PortalFlagNames(portal.Flags),
                    ["exact_match"] = portal.ExactMatch,
                    ["portal_side"] = portal.PortalSide,
                    ["stabs"] = portal.StabList.Select(s => $"0x{s:X4}").ToArray(),
                };
                if (aperture is not null)
                {
                    foreach (var (key, value) in aperture) record[key] = value;
                    apertureCount++;
                }
                apertures.Add(record);
            }
            var o = b.Frame.Origin;
            var q = b.Frame.Orientation;
            result.Add(new Dictionary<string, object?>
            {
                ["ordinal"] = bi,
                ["placement_id"] = placementIds.TryGetValue((uint)bi, out var pid) ? pid : null,
                ["model"] = $"0x{b.ModelId:X8}",
                ["pos"] = new[] { o.X, o.Y, o.Z },
                ["rot"] = new[] { q.W, q.X, q.Y, q.Z },
                ["num_leaves"] = b.NumLeaves,
                ["portals"] = apertures,
            });
        }
        return result;
    }

    /// <summary>The referenced aperture polygon in landblock-local metres, or null when the cell,
    /// environment, portal index, or polygon is absent (reported as a data gap, never guessed).</summary>
    private static Dictionary<string, object?>? ReadAperture(uint word, ushort cellId, ushort portalIndex,
        Dictionary<uint, DatEnvironment?> envCache, Func<float, float, float> terrainZ)
    {
        var cellKey = (word << 16) | cellId;
        if (cellId < 0x0100 || !Dats.Cell!.Contains(cellKey)) return null;
        var ec = Dats.Cell!.Get<DatEnvCell>(cellKey);
        if (!envCache.TryGetValue(ec.EnvironmentId, out var env))
        {
            try { env = Dats.Portal.Get<DatEnvironment>(ec.EnvironmentId); }
            catch { env = null; }
            envCache[ec.EnvironmentId] = env;
        }
        if (env is null || !env.Cells.TryGetValue(ec.CellStructure, out var cs) || cs is null) return null;
        if (portalIndex >= cs.Portals.Count) return null;
        var polygonId = cs.Portals[portalIndex];
        if (!cs.Polygons.TryGetValue(polygonId, out var poly) || poly.VertexIds.Count < 3) return null;
        var o = ec.Position.Origin;
        var q = ec.Position.Orientation;
        var vertices = new List<Vector3>(poly.VertexIds.Count);
        foreach (var id in poly.VertexIds)
        {
            // A polygon naming a vertex the cell lacks is a data gap for this aperture, not a
            // reason to abort the regional export.
            if (!cs.VertexArray.Vertices.TryGetValue((ushort)id, out var vertex)) return null;
            vertices.Add(Vector3.Transform(vertex.Origin, q) + o);
        }
        var centre = vertices.Aggregate(Vector3.Zero, (a, v) => a + v) / vertices.Count;
        var normal = Vector3.Cross(vertices[1] - vertices[0], vertices[2] - vertices[0]);
        if (normal.Length() < 1e-6f) return null;
        normal = Vector3.Normalize(normal);
        // Outward = away from the interior cell's vertex centroid. Cell geometry is the interior
        // shell, so its centroid lies inside the room the aperture opens from.
        var cellVertices = cs.VertexArray.Vertices.Values.Select(v => Vector3.Transform(v.Origin, q) + o).ToList();
        var cellCentroid = cellVertices.Aggregate(Vector3.Zero, (a, v) => a + v) / Math.Max(1, cellVertices.Count);
        var outward = Vector3.Dot(normal, centre - cellCentroid) >= 0 ? normal : -normal;
        var horizontal = new Vector2(outward.X, outward.Y);
        if (horizontal.Length() > 1e-6f) horizontal = Vector2.Normalize(horizontal);
        // Width along the aperture plane's horizontal axis; height along Z.
        var across = Vector3.Cross(normal, Vector3.UnitZ);
        float width = 0f;
        if (across.Length() > 1e-6f)
        {
            across = Vector3.Normalize(across);
            var spans = vertices.Select(v => Vector3.Dot(v, across)).ToList();
            width = spans.Max() - spans.Min();
        }
        float bottom = vertices.Min(v => v.Z), top = vertices.Max(v => v.Z);
        return new Dictionary<string, object?>
        {
            ["cell_shape"] = $"0x{((ec.EnvironmentId & 0xFFFF) << 16) | ec.CellStructure:X8}",
            ["polygon"] = polygonId,
            ["vertices"] = vertices.Select(v => new[] { v.X, v.Y, v.Z }).ToArray(),
            ["center"] = new[] { centre.X, centre.Y, centre.Z },
            ["normal"] = new[] { normal.X, normal.Y, normal.Z },
            ["outward"] = new[] { horizontal.X, horizontal.Y },
            ["width_m"] = width,
            ["height_m"] = top - bottom,
            ["bottom_z_m"] = bottom,
            ["terrain_z_m"] = terrainZ(centre.X, centre.Y),
        };
    }

    // A raised aperture's ground access: its sill stands this far above the terrain, and the
    // search climbs down the building shell's level surfaces one stair rise at a time, across
    // gaps no wider than a tread edge, until a surface within one rise of the terrain.
    private const float RaisedSillMeters = 0.45f;
    private const float StairRiseMeters = 0.45f;
    private const float TreadGapMeters = 0.3f;
    private const float LevelNormalZ = 0.9f;
    private const float ThresholdReachMeters = 0.5f;

    /// <summary>A level face of a building's shell, landblock-local metres.</summary>
    private readonly record struct Tread(Vector2 Min, Vector2 Max, float Z)
    {
        public Vector2 Centre => (Min + Max) * 0.5f;

        public bool Near(Tread other, float gap) =>
            Min.X - gap <= other.Max.X && other.Min.X - gap <= Max.X &&
            Min.Y - gap <= other.Max.Y && other.Min.Y - gap <= Max.Y;

        public bool Holds(Vector2 point) =>
            point.X >= Min.X && point.X <= Max.X && point.Y >= Min.Y && point.Y <= Max.Y;
    }

    /// <summary>The level faces of every building shell and static on the landblock.</summary>
    private static List<Tread> LevelTreads(IReadOnlyList<ScenePlacement> placements)
    {
        var treads = new List<Tread>();
        var models = new Dictionary<uint, IReadOnlyList<Vector3>?>();
        foreach (var placement in placements)
        {
            var modelId = Convert.ToUInt32(placement.model.Substring(2), 16);
            if (!models.TryGetValue(modelId, out var corners))
            {
                try { corners = BiomeProductionSource.ModelVertices(modelId); }
                catch (InvalidDataException) { corners = null; }
                models[modelId] = corners;
            }
            if (corners is null) continue;
            var o = new Vector3(placement.pos[0], placement.pos[1], placement.pos[2]);
            // ScenePlacement.rot is (w, x, y, z).
            var q = new Quaternion(placement.rot[1], placement.rot[2], placement.rot[3], placement.rot[0]);
            var scale = placement.scale > 0 ? placement.scale : 1.0f;
            AddTreads(treads, corners, o, q, scale);
        }
        return treads;
    }

    private static void AddTreads(List<Tread> treads, IReadOnlyList<Vector3> corners, Vector3 o, Quaternion q,
        float scale)
    {
        for (int i = 0; i + 2 < corners.Count; i += 3)
        {
            var a = Vector3.Transform(corners[i] * scale, q) + o;
            var b = Vector3.Transform(corners[i + 1] * scale, q) + o;
            var c = Vector3.Transform(corners[i + 2] * scale, q) + o;
            var normal = Vector3.Cross(b - a, c - a);
            if (normal.Length() < 1e-6f || MathF.Abs(normal.Z) / normal.Length() < LevelNormalZ) continue;
            treads.Add(new Tread(
                new Vector2(MathF.Min(a.X, MathF.Min(b.X, c.X)), MathF.Min(a.Y, MathF.Min(b.Y, c.Y))),
                new Vector2(MathF.Max(a.X, MathF.Max(b.X, c.X)), MathF.Max(a.Y, MathF.Max(b.Y, c.Y))),
                (a.Z + b.Z + c.Z) / 3.0f));
        }
    }

    /// <summary>Where a raised aperture's visitors reach the ground: the centre of the first level
    /// face within one stair rise of the terrain, found by stepping down from the face under its
    /// threshold (a porch deck, a landing) one rise at a time, and the horizontal direction the
    /// last step descends (from the face above it). Null for an aperture at ground level, or when
    /// no such descent exists (a ladder, an EnvCell stair).</summary>
    private static (Vector2 Point, Vector2 Down)? GroundAccess(Dictionary<string, object?> aperture,
        List<Tread> treads, Func<float, float, float> terrainZ)
    {
        var centre = (float[])aperture["center"]!;
        var outward = (float[])aperture["outward"]!;
        var sill = (float)aperture["bottom_z_m"]!;
        if (sill - (float)aperture["terrain_z_m"]! < RaisedSillMeters) return null;
        var threshold = new Vector2(centre[0] + outward[0] * ThresholdReachMeters,
            centre[1] + outward[1] * ThresholdReachMeters);
        var queue = new Queue<int>();
        var parent = new int[treads.Count];
        Array.Fill(parent, -2);
        for (int i = 0; i < treads.Count; i++)
        {
            if (treads[i].Holds(threshold) && MathF.Abs(treads[i].Z - sill) <= StairRiseMeters)
            {
                parent[i] = -1;
                queue.Enqueue(i);
            }
        }
        while (queue.Count > 0)
        {
            var index = queue.Dequeue();
            var tread = treads[index];
            var ground = terrainZ(tread.Centre.X, tread.Centre.Y);
            // Within one rise of the terrain either way: a face buried below it is no access.
            if (MathF.Abs(tread.Z - ground) <= StairRiseMeters)
            {
                return (tread.Centre, DescentDirection(treads, parent, index, threshold));
            }
            for (int i = 0; i < treads.Count; i++)
            {
                if (parent[i] != -2 || MathF.Abs(treads[i].Z - tread.Z) > StairRiseMeters || !tread.Near(treads[i], TreadGapMeters)) continue;
                parent[i] = index;
                queue.Enqueue(i);
            }
        }
        return null;
    }

    /// <summary>The horizontal direction from the nearest face above the bottom tread (the next
    /// step up, or the deck) to the bottom tread; from the threshold when no face above differs.</summary>
    private static Vector2 DescentDirection(List<Tread> treads, int[] parent, int bottom, Vector2 threshold)
    {
        var from = threshold;
        for (int index = parent[bottom]; index >= 0; index = parent[index])
        {
            if (treads[index].Z - treads[bottom].Z > 0.05f)
            {
                from = treads[index].Centre;
                break;
            }
        }
        var down = treads[bottom].Centre - from;
        return down.Length() > 1e-3f ? Vector2.Normalize(down) : Vector2.Zero;
    }

    /// <summary>The stored portal flag bits by name, as the town data records them: bit 0 is
    /// ExactMatch, bit 1 PortalSide (the raw bit, which <c>PortalSide</c> reads inverted).</summary>
    private static string PortalFlagNames(ushort flags)
    {
        var names = new List<string>();
        if ((flags & 0x1) != 0)
        {
            names.Add("ExactMatch");
        }
        if ((flags & 0x2) != 0)
        {
            names.Add("PortalSide");
        }
        var rest = flags & ~0x3;
        if (rest != 0 || names.Count == 0)
        {
            names.Add(rest.ToString(System.Globalization.CultureInfo.InvariantCulture));
        }
        return string.Join(", ", names);
    }
}
