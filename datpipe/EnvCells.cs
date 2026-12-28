using System.Text.Json;
using System.Text.Json.Serialization;
using Clipper2Lib;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Exports dungeon/interior geometry + placements (ADR 0003 P3). Indoor space is DatEnvCell records in
/// client_cell_1.dat (cell index 0x0100..0xFFFD): each references an Environment (0x0D) CellStruct =
/// the 3D mesh (walls/floors/ceilings), placed by a landblock-local Frame, with Surfaces (textures),
/// StaticObjects (furniture; 0x01 GfxObj / 0x02 Setup models), and VisibleCells (the cell's precomputed
/// PVS). The unique SHAPE geometry is exported ONCE as glTF; a per-landblock manifest lists each cell's
/// shape key + frame + surface list + statics + visible set, so the runtime streams interiors by
/// visibility (render only cells in the player's PVS).
///
/// Mirrors LandblockObjects (export-objects): same AC frame convention (origin + quaternion, landblock-
/// local meters; the UE consumer applies C=(x,-y,z) / FQuat(x,-y,z,-w)) and the same referenced-GfxObj
/// export for static objects.
///
/// Shape key (u32) = ((EnvironmentId &amp; 0xFFFF) &lt;&lt; 16) | CellStructure. Only 3,145 distinct shapes
/// exist world-wide, but 17,133 (shape, surfaces) tileset variants: the same room shape is reused
/// across dungeons with different Surfaces lists. Materials are deduped project-wide (shared MICs at
/// /Game/AcAssets/Shared/Materials/surface_0x{id:X8}), so we export ONE mesh per shape and let the UE
/// runtime retexture per cell via material overrides -- each cell's full surface list rides along in
/// the manifest/bin.
///
/// Slot classes: primitives cannot simply be grouped by the canonical variant's RESOLVED surface ids --
/// 403 shapes have a variant that DISTINGUISHES surface indices the canonical variant maps to the same
/// id (see SlotAudit). Instead, the surface indices actually used by the shape's polygons are grouped
    /// into variant-aware equivalence classes: indices i,j share a class iff EVERY variant list gives
    /// surfaces[i] == surfaces[j]. Normally each class becomes one glTF primitive with a real,
    /// mesh-unique surface id as its material name. That name binds a shared MIC, and UE Interchange
    /// keeps one slot per distinct material name. envcell_shapes.json records each slot's
/// representative surface index so the runtime can map a cell's Surfaces list onto the mesh's slots.
/// </summary>
internal static class EnvCells
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    private sealed class Cell
    {
        public string cell { get; set; } = "";           // cell index "0x0143" (low 16 of the cell id)
        public string shape { get; set; } = "";          // shape key "0x{(envLow16<<16|cs):X8}" -> envcell mesh
        public string[] surfaces { get; set; } = Array.Empty<string>(); // this cell's Surfaces ("0x{id:X8}")
        public float[] pos { get; set; } = new float[3];  // EnvCell.Position.Origin, landblock-local meters
        public float[] rot { get; set; } = new float[4];  // EnvCell.Position.Orientation (w, x, y, z)
        public List<ScenePlacement> statics { get; set; } = new();
        public int[] visible { get; set; } = Array.Empty<int>();  // VisibleCells: cell indices in this block's PVS
        public bool seen_outside { get; set; }            // SeenOutside flag (EnvCellFlags 0x1): a surface-building
                                                          // cell the outdoor world is visible from (and into) -- vs an
                                                          // enclosed dungeon cell that hides the landscape (SmartBox
                                                          // @0x453B40: landscape drawn iff cell<0x100 || seen_outside).

        [JsonIgnore] public uint ShapeKey;
        [JsonIgnore] public uint[] SurfaceIds = Array.Empty<uint>();
    }

    /// <summary>Per-shape scan record: the ids needed to read the geometry + the ordered list of
    /// DISTINCT variant surface lists seen for this shape (canonical = first seen = [0]).</summary>
    private sealed class ShapeInfo
    {
        public uint EnvironmentId;
        public ushort CellStructure;
        public readonly List<List<uint>> Variants = new();
        public readonly HashSet<string> VariantKeys = new();
    }

    /// <summary>True iff surface indices i and j resolve to the SAME id in every variant list.
    /// Variant lists CAN have different lengths (rare, but real); an index missing from any
    /// variant is treated as unequal, splitting conservatively rather than crashing.</summary>
    private static bool SameClass(int i, int j, List<List<uint>> variants)
    {
        foreach (var v in variants)
        {
            if (i >= v.Count || j >= v.Count) return false;
            if (v[i] != v[j]) return false;
        }
        return true;
    }

    internal static List<(uint repId, int[] memberIndices)>? BuildShapeSlots(
        uint shapeKey, DatCellStruct cell, List<List<uint>> variants)
    {
        // Match both mesh exporters: include the surface index of each drawable face.
        var used = new SortedSet<int>();
        foreach (var polygon in cell.Polygons.Values)
        {
            if (polygon.VertexIds.Count < 3) continue;
            foreach (var face in Exporter.CellDrawFaces(polygon))
            {
                var index = Exporter.DrawSurfaceIndex(polygon, face);
                if (index >= 0) used.Add(index);
            }
        }

        // Each class starts with its minimum index, the representative used for per-cell overrides.
        var classes = new List<List<int>>();
        foreach (var index in used)
        {
            var home = classes.FirstOrDefault(cls => SameClass(cls[0], index, variants));
            if (home is null) classes.Add(new List<int> { index });
            else home.Add(index);
        }

        var candidates = classes.Select(indices => (indices, ids: variants
            .SelectMany(variant => indices.Where(index => index < variant.Count).Select(index => variant[index]))
            .Distinct().ToArray())).ToList();
        var missingIndices = candidates.Where(slot => slot.ids.Length == 0).SelectMany(slot => slot.indices).ToArray();
        candidates.RemoveAll(slot => slot.ids.Length == 0);

        var selected = AssignShapeSlotIds(candidates.Select(slot => slot.ids).ToArray());
        List<(uint repId, int[] memberIndices)> slots;
        if (selected is not null)
        {
            slots = candidates.Select((slot, index) => (selected[index], slot.indices.ToArray())).ToList();
        }
        else
        {
            // Prefer the canonical appearance when variants have to share a material override.
            Console.Error.WriteLine($"  warning: shape 0x{shapeKey:X8}: no unique surface id assignment; " +
                "grouping slots by preferred surface id");
            slots = candidates.GroupBy(slot => slot.ids[0])
                .Select(group => (group.Key, group.SelectMany(slot => slot.indices).ToArray())).ToList();
        }

        if (missingIndices.Length > 0)
        {
            var fallback = slots.Count > 0 ? $"using surface slot {slots[0].memberIndices[0]}"
                : "skipping geometry with no mapped surfaces";
            Console.Error.WriteLine($"  warning: shape 0x{shapeKey:X8}: surface indices " +
                $"[{string.Join(",", missingIndices)}] are absent from every variant; {fallback}");
            if (slots.Count == 0) return null;
            var first = slots[0];
            slots[0] = (first.repId, first.memberIndices.Concat(missingIndices).ToArray());
        }
        return slots;
    }

    private static uint[]? AssignShapeSlotIds(IReadOnlyList<uint[]> candidates)
    {
        var selected = new uint[candidates.Count];
        var owners = new Dictionary<uint, int>();

        void Assign(int slot, uint id)
        {
            selected[slot] = id;
            owners[id] = slot;
        }

        // Look for a chain of alternative IDs ending at an unused one. Each successful return
        // transfers the displaced slot's old ID to its caller. A failed search makes no changes.
        // Only indices that fit a DAT cell's byte-sized surface count can have candidates.
        bool TryReassign(int slot, HashSet<uint> visited)
        {
            foreach (var id in candidates[slot])
            {
                if (!visited.Add(id)) continue;
                if (owners.TryGetValue(id, out var owner) && !TryReassign(owner, visited)) continue;
                Assign(slot, id);
                return true;
            }
            return false;
        }

        for (var slot = 0; slot < candidates.Count; slot++)
        {
            // Preserve the historical output when the first unused ID suffices.
            var ids = candidates[slot];
            var firstUnused = Array.FindIndex(ids, id => !owners.ContainsKey(id));
            if (firstUnused >= 0) Assign(slot, ids[firstUnused]);
            else if (!TryReassign(slot, new HashSet<uint>())) return null;
        }
        return selected;
    }

    /// <summary>The exclusive EnvCell-index cutoff for a landblock: cells with index &gt;= this are
    /// ORPHANS -- present in the cell dat but never instantiated by the retail client. LandblockInfo.NumCells
    /// is the authoritative count of real cells, and the real cells are the contiguous low range
    /// 0x0100 .. 0x0100+NumCells-1 (verified: Holtburg 0xA9B4 NumCells=123 -> orphans 0x017B-0x0189;
    /// 0xA9B3 NumCells=17 -> orphans 0x0111-0x0115; dungeon 0x0066 NumCells=84==present, no orphans).
    /// This is index-based, NOT portal-based: a building can own cells (NumLeaves) with ZERO portals
    /// (e.g. 0x020B NumCells=148, 1 building, 0 portals), so the portal StabLists do NOT enumerate the
    /// real set in general. Exporting orphans makes the runtime spawn phantom structures absent in
    /// acclient (e.g. the stone box at Holtburg-local (35.7,54.5), cells 0x0180-0x0184). Returns null
    /// when there's no LandblockInfo (rare -- keep all), but none are real when a server's overlay deleted it:
    /// outdoors the client loads only the rooms that record's buildings open into, so the rooms the
    /// deletion leaves behind are never loaded (#10038).</summary>
    internal static uint? RealCellCutoff(uint word)
    {
        var infoId = (word << 16) | 0xFFFE;
        if (Dats.Cell!.IsPurged(infoId)) return 0x0100u;
        if (!Dats.Cell!.Contains(infoId)) return null; // no info -> keep all (rare)
        var info = Dats.Cell!.Get<DatLandblockInfo>(infoId);
        return 0x0100u + info.NumCells;
    }

    /// <summary>The rooms of a landblock its buildings show to a viewer outside: each building portal's own
    /// cell and the cells it lists (CBldPortal::add_to_stablist). A SeenOutside room no portal lists does not
    /// exist outdoors, so it neither shelters nor cuts the ground: Dark Destiny removed the Arwic hall at
    /// 0xC5A9 and left its rooms in the DAT (#9343, #9355). The client's copy of the rule is
    /// UAcWorldStreamer::CollectRoomsSeenFromOutside.</summary>
    internal static HashSet<ushort> RoomsBuildingsShow(uint word)
    {
        var infoId = (word << 16) | 0xFFFE;
        return Dats.Cell!.Contains(infoId)
            ? RoomsBuildingsShow(Dats.Cell!.Get<DatLandblockInfo>(infoId).Buildings)
            : new HashSet<ushort>();
    }

    internal static HashSet<ushort> RoomsBuildingsShow(IEnumerable<DatBuilding> buildings)
    {
        var rooms = new HashSet<ushort>();
        foreach (var portal in buildings.SelectMany(building => building.Portals))
        {
            rooms.Add(portal.OtherCellId);
            rooms.UnionWith(portal.StabList);
        }
        return rooms;
    }

    /// <summary>Append one cell's drawable StaticObjects to its manifest record, returning how many
    /// were kept. Two families are dropped because the retail client does not draw them either:
    /// curated spawn/safe-spot markers (Markers.cs), and collision-only barriers whose degrade chain
    /// selects an empty GfxObj at every viewer distance (DegradeVisibility). degradedSkipped counts
    /// the latter for the export summary.</summary>
    private static int AppendCellStatics(DatEnvCell ec, uint idx, Cell cell, SortedSet<uint> gfxObjIds,
                                         Dictionary<uint, bool> degradeCache, ref int degradedSkipped)
    {
        int kept = 0, staticOrdinal = 0;
        foreach (var s in ec.StaticObjects)
        {
            uint sourceOrdinal = (idx << 16) | (uint)staticOrdinal++;
            var hi = (byte)(s.Id >> 24);
            if (hi != 0x01 && hi != 0x02) continue;   // skip non-model placeholders
            if (Markers.IsMarker(s.Id)) continue;     // client-hidden spawn/safe-spot markers (see Markers.cs)
            if (DegradeVisibility.IsNeverRendered(s.Id, degradeCache)) { degradedSkipped++; continue; }
            if (hi == 0x01) gfxObjIds.Add(s.Id);
            // Stab frames are already LANDBLOCK-local, NOT cell-local: ACViewer's R_EnvCell draws each
            // static via R_PhysicsObj.Draw(landblockMatrix) using the static's OWN frame -- the cell frame
            // (EnvCell.Pos) is applied only to the cell GEOMETRY (DrawEnv), never to its statics. So store
            // the stab frame verbatim; composing it with the cell frame double-applies the cell transform
            // and throws statics outside the landblock (it only "worked" for identity/origin cells, where
            // the composition cancels). Same AC convention as scene objects -> the UE side applies
            // C=(x,-y,z) / FQuat(x,-y,z,-w).
            var wp = s.Frame.Origin;
            var wr = s.Frame.Orientation;
            cell.statics.Add(new ScenePlacement
            {
                model = $"0x{s.Id:X8}",
                pos = new[] { wp.X, wp.Y, wp.Z },
                rot = new[] { wr.W, wr.X, wr.Y, wr.Z },
                SourceKind = 3,
                SourceOrdinal = sourceOrdinal,
            });
            kept++;
        }
        return kept;
    }

    // --- Terrain cutout footprint (ADR 0003) ------------------------------------
    // SeenOutside cells retain the landscape. Cut terrain where it intersects their closed volume,
    // including correctly oriented invisible portal faces. This includes descending entrances, while
    // floors and ceilings below terrain cancel out over buried rooms. Retain the tight coplanar-floor
    // tolerance for authored floors that meet the pad within source precision. TerrainClip subtracts
    // the union from each heightmesh triangle and writes exact clipped geometry, not a raster mask.
    private const float FootprintCellSizeM = 24f;   // AC land-cell size (a landblock is 8x8 of these)
    private const int FootprintCellDim = 8;         // land cells per landblock side (block = 192 m)
    private const float HorizontalMinNz = 0.5f;     // |world normal.z| to count a surface as floor (not wall/door)
    // The coplanar surface floor sits within +-2 cm of the terrain height, with a CLEAN gap to the next
    // surfaces (basement ceilings < -0.10 m, room ceilings / roofs > +0.10 m -- measured at Holtburg
    // 0xA9B4, inspect-landblock floor-dz). A tight +-5 cm band isolates exactly the coplanar floor: a
    // wider band (was 1.0 m) pulled in basement ceilings and punched holes above basements (live 2026-07-18).
    private const float FloorZDownTolM = 0.05f;     // clip a floor at most this far BELOW terrain (excl. basements)
    private const float FloorZUpTolM = 0.05f;       // ...and at most this far above (excl. ceilings / roofs)

    private const ushort OutsideCellId = 0xFFFF;   // CellPortal.OtherCellId of a portal onto the landscape

    /// <summary>A placed cell's surface polygons as flattened cell-local triangle vertex triples
    /// (fan-triangulated >=3-vertex polygons), or empty if the environment/cellstruct is absent: the
    /// floors that replace terrain and the roofs that shelter it. A portal onto the landscape is
    /// neither -- the outdoors continues through it. The arch passages under the B370 fort walkway
    /// have one for a floor, so the terrain is their ground (#3780). A portal between the building's
    /// own cells stays: its space continues through it, and the hillside pavilion at 3A11 meets the
    /// terrain at its storey opening. Portal destinations belong to the placed EnvCell.</summary>
    internal static System.Numerics.Vector3[] ShapeSurfaceTris(uint envId, ushort cellStruct,
        Dictionary<uint, DatEnvironment?> envCache,
        IReadOnlyList<DatCellPortal> portals)
    {
        if (ReadCellStruct(envId, cellStruct, envCache) is not { } cs)
            return Array.Empty<System.Numerics.Vector3>();
        var outside = OutsidePortals(portals);
        var tris = new List<System.Numerics.Vector3>();
        foreach (var (polygonId, poly) in cs.Polygons)
            if (!outside.Contains(polygonId))
                AddFan(cs, poly, reverse: false, tris);
        return tris.ToArray();
    }

    private static HashSet<ushort> OutsidePortals(IReadOnlyList<DatCellPortal> portals)
        => portals.Where(p => p.OtherCellId == OutsideCellId).Select(p => p.PolygonId).ToHashSet();

    /// <summary>A placed cell's closed volume for terrain intersection: every polygon, with portal
    /// faces turned inward. Portal orientation belongs to the placed EnvCell, so this is not cached
    /// per shape. An outside portal whose inward side faces world up under the placement rotation is
    /// the cell's open floor onto the landscape; the volume stays open there, so the terrain under an
    /// open passage is kept.</summary>
    internal static System.Numerics.Vector3[] ShapeVolumeTris(uint envId, ushort cellStruct,
        Dictionary<uint, DatEnvironment?> envCache,
        IReadOnlyList<DatCellPortal> portals, System.Numerics.Quaternion orientation)
    {
        if (ReadCellStruct(envId, cellStruct, envCache) is not { } cs)
            return Array.Empty<System.Numerics.Vector3>();
        // PortalSide selects the outside half-space, so reverse those portal faces to
        // close the volume inward. A shared portal has opposite sides in adjacent cells.
        var reversed = portals.Where(p => p.PortalSide).Select(p => p.PolygonId).ToHashSet();
        var outside = OutsidePortals(portals);
        var tris = new List<System.Numerics.Vector3>();
        var face = new List<System.Numerics.Vector3>();
        foreach (var (polygonId, poly) in cs.Polygons)
        {
            face.Clear();
            AddFan(cs, poly, reversed.Contains(polygonId), face);
            if (outside.Contains(polygonId) && IsUpFacing(face, orientation)) continue;
            tris.AddRange(face);
        }
        return tris.ToArray();
    }

    private static DatCellStruct? ReadCellStruct(uint envId, ushort cellStruct,
        Dictionary<uint, DatEnvironment?> envCache)
    {
        // Env reads dominate the cost, so the env is cached per id here.
        if (!envCache.TryGetValue(envId, out var env))
        {
            try { env = Dats.Portal.Get<DatEnvironment>(envId); }
            catch { env = null; }
            envCache[envId] = env;
        }
        return env is not null && env.Cells.TryGetValue(cellStruct, out var cs) ? cs : null;
    }

    private static void AddFan(DatCellStruct cs, DatPolygon poly, bool reverse, List<System.Numerics.Vector3> tris)
    {
        var verts = cs.VertexArray.Vertices;
        var ids = poly.VertexIds;
        if (ids.Count < 3) return;
        var v0 = verts[(ushort)ids[0]].Origin;
        for (int k = 1; k < ids.Count - 1; k++)   // fan (0, k, k+1), matching the mesh exporter
        {
            tris.Add(v0);
            tris.Add(verts[(ushort)ids[reverse ? k + 1 : k]].Origin);
            tris.Add(verts[(ushort)ids[reverse ? k : k + 1]].Origin);
        }
    }

    private static bool IsUpFacing(List<System.Numerics.Vector3> fan, System.Numerics.Quaternion orientation)
    {
        var normal = System.Numerics.Vector3.Zero;
        for (int t = 0; t + 2 < fan.Count; t += 3)
            normal += System.Numerics.Vector3.Cross(fan[t + 1] - fan[t], fan[t + 2] - fan[t]);
        normal = System.Numerics.Vector3.Transform(normal, orientation);
        float length = normal.Length();
        return length > 1e-6f && normal.Z / length >= HorizontalMinNz;
    }

    /// <summary>Union of cell/terrain intersections and coplanar floor footprints in landblock-local
    /// metres. Portal orientation and destinations belong to the placed EnvCell, so neither set of
    /// triangles is cached per shape.</summary>
    internal static PathsD BlockFootprint(
        IEnumerable<DatEnvCell> cells,
        Dictionary<uint, DatEnvironment?> envCache,
        Func<float, float, float> terrainZ, uint word)
    {
        var paths = new List<PathD>();
        var intersections = new PathsD();
        foreach (var c in cells)
        {
            var tris = ShapeSurfaceTris(c.EnvironmentId, c.CellStructure, envCache, c.CellPortals);
            var volumeTris = ShapeVolumeTris(c.EnvironmentId, c.CellStructure, envCache, c.CellPortals,
                c.Position.Orientation);
            var worldTris = volumeTris.Select(v => System.Numerics.Vector3.Transform(v,
                c.Position.Orientation) + c.Position.Origin).ToArray();
            intersections.AddRange(TerrainCellIntersection.Build(worldTris,
                (int)((word >> 8) & 0xFF), (int)(word & 0xFF), terrainZ));
            for (int t = 0; t + 2 < tris.Length; t += 3)
            {
                var a = System.Numerics.Vector3.Transform(tris[t], c.Position.Orientation) + c.Position.Origin;
                var b = System.Numerics.Vector3.Transform(tris[t + 1], c.Position.Orientation) + c.Position.Origin;
                var cc = System.Numerics.Vector3.Transform(tris[t + 2], c.Position.Orientation) + c.Position.Origin;
                var n = System.Numerics.Vector3.Cross(b - a, cc - a);
                if (n.Length() < 1e-6f) continue;
                n = System.Numerics.Vector3.Normalize(n);
                if (MathF.Abs(n.Z) < HorizontalMinNz) continue;      // vertical wall / door
                float cx = (a.X + b.X + cc.X) / 3f, cy = (a.Y + b.Y + cc.Y) / 3f, cz = (a.Z + b.Z + cc.Z) / 3f;
                float dz = cz - terrainZ(cx, cy);
                if (dz < -FloorZDownTolM || dz > FloorZUpTolM) continue; // basement / ceiling / roof
                paths.Add(new PathD { new(a.X, a.Y), new(b.X, b.Y), new(cc.X, cc.Y) });
            }
        }
        // Keep the coplanar tolerance for floors that meet the terrain within source precision.
        // Cell intersections retain their holes; BuildFootprint normalises only floor triangles.
        return Clipper.Union(TerrainClip.BuildFootprint(paths), intersections, FillRule.NonZero, 4);
    }

    /// <summary>Compute one landblock's clipped grass triangles from scratch (reads the block's SeenOutside
    /// cells) -- the 8x8 heightmesh minus the building floor footprint, as flattened 2D triangle coords
    /// (x0,y0,x1,y1,x2,y2 ... landblock-local metres). Empty if the block has no floor footprint. Used by
    /// inspect-landblock; ExportRegion clips from placements collected during its world scan.</summary>
    public static float[] ComputeLandblockClipTris(uint word)
    {
        word &= 0xFFFF;
        if (Dats.Cell is null) return Array.Empty<float>();
        var table = Dats.Portal.Get<DatRegion>(0x13000000).LandHeightTable;
        var terrainZ = BuildHeightSampler(word, table);
        var cutoff = RealCellCutoff(word);
        var shown = RoomsBuildingsShow(word);
        var envCache = new Dictionary<uint, DatEnvironment?>();
        var cells = new List<DatEnvCell>();
        foreach (var key in Dats.Cell!.DirectoryOrderIds)
        {
            if ((key >> 16) != word) continue;
            var idx = key & 0xFFFF;
            if (idx < 0x0100 || idx > 0xFFFD) continue;
            if (cutoff != null && idx >= cutoff) continue;
            var ec = Dats.Cell!.Get<DatEnvCell>(key);
            if (!ec.SeenOutside || !shown.Contains((ushort)idx)) continue;
            cells.Add(ec);
        }
        var footprint = BlockFootprint(cells, envCache, terrainZ, word);
        if (footprint.Count == 0) return Array.Empty<float>();
        int lbX = (int)((word >> 8) & 0xFF), lbY = (int)(word & 0xFF);
        return TerrainClip.ClipBlock(lbX, lbY, footprint).ToArray();
    }

    /// <summary>Bilinear terrain height (metres) at landblock-local (x,y) from a CellLandblock's 9x9 height
    /// indices (column-major i = vx*9+vy) into the region LandHeightTable. Clamped to the block.</summary>
    private static float HeightAt(float x, float y, IReadOnlyList<byte> h, IReadOnlyList<float> table)
    {
        float fx = Math.Clamp(x / FootprintCellSizeM, 0f, FootprintCellDim);
        float fy = Math.Clamp(y / FootprintCellSizeM, 0f, FootprintCellDim);
        int x0 = Math.Min((int)fx, FootprintCellDim - 1), y0 = Math.Min((int)fy, FootprintCellDim - 1);
        float tx = fx - x0, ty = fy - y0;
        int dim = FootprintCellDim + 1; // 9
        float z00 = table[h[x0 * dim + y0]], z10 = table[h[(x0 + 1) * dim + y0]];
        float z01 = table[h[x0 * dim + (y0 + 1)]], z11 = table[h[(x0 + 1) * dim + (y0 + 1)]];
        return (z00 * (1 - tx) + z10 * tx) * (1 - ty) + (z01 * (1 - tx) + z11 * tx) * ty;
    }

    /// <summary>A terrain-height sampler for a landblock (x,y metres -> Z), or a flat 0 sampler if the block
    /// has no CellLandblock. Reused across a block's cells.</summary>
    internal static Func<float, float, float> BuildHeightSampler(uint word, IReadOnlyList<float> table)
    {
        var clbId = (word << 16) | 0xFFFF;
        if (Dats.Cell is null || !Dats.Cell!.Contains(clbId)) return (_, _) => 0f;
        var clb = Dats.Cell!.Get<DatLandblock>(clbId);
        var h = clb.Height; // 81 byte indices, column-major
        return (x, y) => HeightAt(x, y, h, table);
    }

    /// <summary>Diagnostic (inspect-landblock): per horizontal building surface triangle in the block's
    /// SeenOutside cells, the signed offset (metres) of its centroid above the terrain height there. The
    /// coplanar surface floor clusters near 0; basement ceilings sit well below. Reveals where to set the
    /// FloorZDownTolM / FloorZUpTolM band. Ignores the Z band (reports the raw distribution).</summary>
    public static List<float> ComputeLandblockFloorDz(uint word)
    {
        var result = new List<float>();
        word &= 0xFFFF;
        if (Dats.Cell is null) return result;
        var table = Dats.Portal.Get<DatRegion>(0x13000000).LandHeightTable;
        var terrainZ = BuildHeightSampler(word, table);
        var cutoff = RealCellCutoff(word);
        var shown = RoomsBuildingsShow(word);
        var envCache = new Dictionary<uint, DatEnvironment?>();
        foreach (var key in Dats.Cell!.DirectoryOrderIds)
        {
            if ((key >> 16) != word) continue;
            var idx = key & 0xFFFF;
            if (idx < 0x0100 || idx > 0xFFFD) continue;
            if (cutoff != null && idx >= cutoff) continue;
            var ec = Dats.Cell!.Get<DatEnvCell>(key);
            if (!ec.SeenOutside || !shown.Contains((ushort)idx)) continue;
            var tris = ShapeSurfaceTris(ec.EnvironmentId, ec.CellStructure, envCache, ec.CellPortals);
            var o = ec.Position.Origin; var q = ec.Position.Orientation;
            for (int t = 0; t + 2 < tris.Length; t += 3)
            {
                var a = System.Numerics.Vector3.Transform(tris[t], q) + o;
                var b = System.Numerics.Vector3.Transform(tris[t + 1], q) + o;
                var c = System.Numerics.Vector3.Transform(tris[t + 2], q) + o;
                var n = System.Numerics.Vector3.Cross(b - a, c - a);
                if (n.Length() < 1e-6f) continue;
                n = System.Numerics.Vector3.Normalize(n);
                if (MathF.Abs(n.Z) < HorizontalMinNz) continue;
                float cx = (a.X + b.X + c.X) / 3f, cy = (a.Y + b.Y + c.Y) / 3f, cz = (a.Z + b.Z + c.Z) / 3f;
                result.Add(cz - terrainZ(cx, cy));
            }
        }
        return result;
    }

    /// <summary>
    /// Emit the baked mesh for one shape, with its slot map and its runtime ACSM record.
    /// Returns false when the bake failed, which takes the shape out of the corpus.
    /// </summary>
    private static bool BakeShapeMesh(
        uint shapeKey,
        DatEnvironment env,
        ShapeInfo si,
        DatCellStruct? cs,
        IReadOnlyList<(uint repId, int[] memberIndices)> slots,
        string outDir,
        bool writeGltf,
        SortedDictionary<string, Dictionary<string, int>> shapesJson,
        List<RuntimeContentRecord>? runtimeShapeRecords,
        SortedSet<uint>? runtimeShapeSurfaces,
        ref int geomCount)
    {
        try
        {
            if (!Exporter.ExportEnvCellShape(shapeKey, env, si.CellStructure, slots, outDir, writeGltf))
            {
                runtimeShapeRecords?.Add(RuntimeContentArchive.UnsupportedStaticMesh(
                    shapeKey, RuntimeContentUnsupportedReason.NoDrawableTriangles));
                return false;
            }
        }
        catch (Exception ex)
        {
            runtimeShapeRecords?.Add(RuntimeContentArchive.UnsupportedStaticMesh(
                shapeKey, RuntimeContentUnsupportedReason.MalformedSource));
            Console.Error.WriteLine($"  shape 0x{shapeKey:X8} export failed: {ex.Message}");
            return false;
        }
        geomCount++;
        // Name-key each slot by the material name we baked ("surface_0x{repId:X8}"): this is the
        // exact slot name UE Interchange imports, and the runtime looks slots up by it.
        var slotMap = new Dictionary<string, int>(slots.Count);
        foreach (var (repId, memberIndices) in slots)
            slotMap[$"surface_0x{repId:X8}"] = memberIndices[0];
        shapesJson[$"0x{shapeKey:X8}"] = slotMap;

        // The runtime ACSM for this shape sections by the same slot rep ids the glTF baked.
        if (runtimeShapeRecords != null && cs != null)
        {
            try
            {
                var shapePayload = RuntimeContentArchive.BuildEnvCellShapePayload(
                    shapeKey, cs, slots, out _, out _, out _, out var shapeSurfaces);
                runtimeShapeRecords.Add(new RuntimeContentRecord(
                    RuntimeContentKind.StaticMesh, shapeKey, 0, shapePayload));
                runtimeShapeSurfaces!.UnionWith(shapeSurfaces);
            }
            catch (EmptyRuntimeMeshException)
            {
                // A degenerate shape (no drawable triangles) has no runtime geometry; the glTF
                // path drops it the same way. Preserve an explicit negative record so the
                // runtime distinguishes deliberate zero-geometry from an incomplete corpus.
                runtimeShapeRecords.Add(RuntimeContentArchive.UnsupportedStaticMesh(
                    shapeKey, RuntimeContentUnsupportedReason.NoDrawableTriangles));
            }
            catch (Exception ex)
            {
                // A malformed shape (InvalidDataException: missing vertices, runtime bounds, or
                // an over-budget mesh) must omit only itself so the rest of the corpus still
                // builds and that shape falls back to cooked.
                runtimeShapeRecords.Add(RuntimeContentArchive.UnsupportedStaticMesh(
                    shapeKey, RuntimeContentUnsupportedReason.MalformedSource));
                Console.Error.WriteLine(
                    $"  shape 0x{shapeKey:X8} runtime ACSM failed: {ex.Message}");
            }
        }
        return true;
    }

    /// <summary>all=true exports every interior cell in the DAT (center/radius ignored); the JSON
    /// manifest is then skipped (~2 GB at world scale) and only landblock_envcells.bin is written.</summary>
    /// <summary>exportShapes=false skips pass 2 (the per-shape glTF meshes, envcell_shapes.json, the
    /// surface carrier, and the referenced-GfxObj static meshes) and writes ONLY the per-cell manifest
    /// artifacts (landblock_envcells.bin, and the region JSON). Use it to regenerate the bin alone when
    /// only per-cell fields changed (e.g. the ACEC v4 seenOutside byte) -- the shape geometry is
    /// identical, so re-exporting + re-importing thousands of unchanged meshes is wasted work.</summary>
    public static int ExportRegion(uint center, int radius, string outDir, bool all = false,
                                   bool exportShapes = true, string? runtimeAcsmOut = null,
                                   bool writeGltf = true)
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded (needs loadCell=true; close the running client and retry)");
            return 1;
        }
        var c = center <= 0xFFFF ? center : (center >> 16);
        int cx = (int)((c >> 8) & 0xFF), cy = (int)(c & 0xFF);
        Directory.CreateDirectory(outDir);

        // Stale outputs from the per-(shape, surfaces) VARIANT scheme (16-hex u64 geom ids) would
        // otherwise import alongside the new per-shape files (this scheme IS the 8-hex one).
        foreach (var stale in Directory.GetFiles(outDir, "envcell_0x*.*")
                     .Where(f => Path.GetFileNameWithoutExtension(f).Length == "envcell_0x".Length + 16))
            FileReplace.Delete(stale); // must go: a stale mesh left here would be imported

        // Pass 1: scan every cell, collecting per-cell records + per-shape variant surface lists.
        var manifest = new SortedDictionary<string, List<Cell>>();
        var shapes = new Dictionary<uint, ShapeInfo>();
        var gfxObjIds = new SortedSet<uint>(); // 0x01 static-object models to export alongside (0x02 already done)
        // EVERY distinct surface any cell references (canonical + per-cell tileset variants). The
        // per-shape meshes bake only the canonical surface per slot; a variant cell retextures at
        // runtime to cell.Surfaces[i], which needs a shared MIC for that surface. Variant surfaces are
        // never baked into a mesh, so we emit them all into envcell_surfaces.gltf for the harvest.
        var allSurfaces = new SortedSet<uint>();
        int cellCount = 0, staticCount = 0, orphanSkipped = 0, degradedSkipped = 0;
        // Statics whose degrade chain selects nothing at every viewer distance -- retail's way of
        // authoring collision-only barriers (DegradeVisibility). Cached per id: a dungeon repeats
        // the same barrier setup dozens of times.
        var degradeCache = new Dictionary<uint, bool>();
        var cutoffCache = new Dictionary<uint, uint?>(); // landblock word -> orphan cutoff (null = keep all)
        var shownCache = new Dictionary<uint, HashSet<ushort>>(); // landblock word -> rooms its buildings show
        // Keep placed cells, including portal sides, for the terrain intersection pass.
        var buildingCells = new Dictionary<uint, List<DatEnvCell>>();
        var portals = new EnvCellPortals();

        foreach (var key in Dats.Cell!.DirectoryOrderIds)
        {
            var idx = key & 0xFFFF;
            if (idx < 0x0100 || idx > 0xFFFD) continue;   // EnvCells only
            var word = key >> 16;
            int x = (int)((word >> 8) & 0xFF), y = (int)(word & 0xFF);
            if (!all && (Math.Abs(x - cx) > radius || Math.Abs(y - cy) > radius)) continue;
            // Skip ORPHAN cells (index >= 0x0100+NumCells) -- present in the dat but never instantiated by
            // the client; exporting them spawns phantom structures. Dungeons keep all (NumCells==present).
            if (!cutoffCache.TryGetValue(word, out var cutoff)) cutoffCache[word] = cutoff = RealCellCutoff(word);
            if (cutoff != null && idx >= cutoff) { orphanSkipped++; continue; }
            if (all && cellCount > 0 && cellCount % 65536 == 0)
                Console.WriteLine($"  scan: {cellCount:N0} cells ({shapes.Count:N0} shapes, {staticCount:N0} statics so far)");

            var ec = Dats.Cell!.Get<DatEnvCell>(key);
            uint shapeKey = ((ec.EnvironmentId & 0xFFFF) << 16) | ec.CellStructure;
            if (!shapes.TryGetValue(shapeKey, out var si))
                shapes[shapeKey] = si = new ShapeInfo
                {
                    EnvironmentId = ec.EnvironmentId,
                    CellStructure = ec.CellStructure,
                };
            var surfacesJoined = string.Join(",", ec.Surfaces.Select(s => s.ToString("X8")));
            if (si.VariantKeys.Add(surfacesJoined)) si.Variants.Add(new List<uint>(ec.Surfaces));
            foreach (var s in ec.Surfaces) allSurfaces.Add(s);

            var o = ec.Position.Origin;
            var q = ec.Position.Orientation;
            var cell = new Cell
            {
                cell = $"0x{idx:X4}",
                shape = $"0x{shapeKey:X8}",
                ShapeKey = shapeKey,
                surfaces = ec.Surfaces.Select(s => $"0x{s:X8}").ToArray(),
                SurfaceIds = ec.Surfaces.ToArray(),
                pos = new[] { o.X, o.Y, o.Z },
                rot = new[] { q.W, q.X, q.Y, q.Z },
                visible = ec.VisibleCells.Select(v => (int)v).ToArray(),
                seen_outside = ec.SeenOutside,
            };
            staticCount += AppendCellStatics(ec, idx, cell, gfxObjIds, degradeCache, ref degradedSkipped);
            portals.Add(word, (ushort)idx, shapeKey, ec);

            // SeenOutside cells keep the landscape visible; collect their volume for geometric clipping.
            if (!shownCache.TryGetValue(word, out var shown)) shownCache[word] = shown = RoomsBuildingsShow(word);
            if (ec.SeenOutside && shown.Contains((ushort)idx))
            {
                if (!buildingCells.TryGetValue(word, out var cellList))
                    buildingCells[word] = cellList = new();
                cellList.Add(ec);
            }

            if (!manifest.TryGetValue($"0x{word:X4}", out var list)) manifest[$"0x{word:X4}"] = list = new List<Cell>();
            list.Add(cell);
            cellCount++;
        }

        // Pass 2: per shape, compute the variant-aware slot classes over the surface indices the
        // polygons actually use, pick a mesh-unique representative surface id per class, and export
        // ONE glTF per shape. See the class doc for why classes (not resolved ids) are required.
        int geomCount = 0;
      if (exportShapes)
      {
        // shape key -> { material slot NAME ("surface_0x{repId:X8}") -> representative surface INDEX
        // into the cell's Surfaces list }. Keyed by NAME, not slot position: UE Interchange orders a
        // StaticMesh's material slots alphabetically by material name, NOT by glTF primitive order, so
        // the runtime must look each slot up by name (GetMaterialIndex) rather than trust index j. The
        // name is mesh-unique, so the map is unambiguous.
        var shapesJson = new SortedDictionary<string, Dictionary<string, int>>(StringComparer.Ordinal);
        var wrappedSlotsJson = new SortedDictionary<string, int[]>(StringComparer.Ordinal);
        // ADR 0033 P3 envcells: collect one runtime ACSM record per shape from the SAME (cs, slots)
        // the glTF uses, so the runtime section->surface map stays in lockstep with envcell_shapes.json.
        // Also gather every distinct section surface so the corpus can bind their ACMB/ACTX deps (the
        // runtime static-mesh cache requires a material binding per section).
        var runtimeShapeRecords = runtimeAcsmOut != null ? new List<RuntimeContentRecord>() : null;
        var runtimeShapeSurfaces = runtimeAcsmOut != null ? new SortedSet<uint>() : null;
        foreach (var (shapeKey, si) in shapes.OrderBy(kv => kv.Key))
        {
            DatEnvironment env;
            DatCellStruct? cs;
            try
            {
                env = Dats.Portal.Get<DatEnvironment>(si.EnvironmentId);
                if (!env.Cells.TryGetValue(si.CellStructure, out cs) || cs is null)
                {
                    runtimeShapeRecords?.Add(RuntimeContentArchive.UnsupportedStaticMesh(
                        shapeKey, RuntimeContentUnsupportedReason.MissingCellStructure));
                    continue;
                }
            }
            catch (Exception ex)
            {
                runtimeShapeRecords?.Add(RuntimeContentArchive.UnsupportedStaticMesh(
                    shapeKey, RuntimeContentUnsupportedReason.MalformedSource));
                Console.Error.WriteLine($"  shape 0x{shapeKey:X8}: environment read failed: {ex.Message}");
                continue;
            }

            var slots = BuildShapeSlots(shapeKey, cs, si.Variants);
            if (slots is null || slots.Count == 0)
            {
                runtimeShapeRecords?.Add(RuntimeContentArchive.UnsupportedStaticMesh(
                    shapeKey, slots is null ? RuntimeContentUnsupportedReason.MalformedSource
                        : RuntimeContentUnsupportedReason.NoDrawableTriangles));
                continue;
            }

            if (!BakeShapeMesh(shapeKey, env, si, cs, slots, outDir, writeGltf,
                    shapesJson, runtimeShapeRecords, runtimeShapeSurfaces, ref geomCount))
            {
                continue;
            }
            // The room mesh sets the address bit when a positive face uses the slot with
            // a positive signed stippling byte. Keep wrap if a baked section joins such slots.
            var wrappedSurfaceIndices = cs.Polygons.Values
                .Where(poly => unchecked((sbyte)poly.Stippling) > 0)
                .Select(poly => (int)poly.PosSurface).ToHashSet();
            wrappedSlotsJson[$"0x{shapeKey:X8}"] = slots
                .Where(slot => slot.memberIndices.Any(wrappedSurfaceIndices.Contains))
                .Select(slot => slot.memberIndices[0]).ToArray();
        }

        // Slot map sidecar: shapeKey -> { material slot name -> representative surface index }. The
        // runtime maps each mesh material slot (found by name, GetMaterialIndex) to the shared MIC for
        // cell.Surfaces[index] -- NAME-keyed because UE Interchange does not preserve glTF primitive
        // order in the imported StaticMaterials array (it sorts slots by material name).
        var shapesPath = Path.Combine(outDir, "envcell_shapes.json");
        File.WriteAllText(shapesPath, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["kind"] = "envcell shape key -> { material slot name (surface_0x{repId:X8}) -> " +
                       "representative surface index into the cell's Surfaces list }",
            ["shapes"] = shapesJson,
            ["wrapped_slots"] = wrappedSlotsJson,
        }, Json));
        Console.WriteLine($"  -> {shapesPath} ({shapesJson.Count:N0} shapes)");

        // Harvest carrier for EVERY surface any cell uses (canonical + variants), so the shared-material
        // import lands a MIC for each -- variant surfaces are never baked into a shape mesh, and without
        // a MIC the runtime falls back to the wrong baked (canonical) tileset (see ExportEnvCellSurfaceCarrier).
        if (writeGltf && Exporter.ExportEnvCellSurfaceCarrier(allSurfaces, outDir))
            Console.WriteLine($"  -> {Path.Combine(outDir, "envcell_surfaces.gltf")} ({allSurfaces.Count:N0} distinct surfaces)");

        // A3 in-world surface textures: bind EVERY referenced surface (canonical + variants), the same
        // allSurfaces set the editor carrier harvests -- not just runtimeShapeSurfaces (the canonical
        // per-slot ids the shape meshes bake). A variant cell retextures its slots to cell.Surfaces[i] at
        // runtime, so the corpus must carry an ACMB + ACTX for each variant surface or ResolveSurfaceMIC
        // finds no runtime material and the cell keeps the wrong baked (canonical) tileset. allSurfaces is
        // a superset of runtimeShapeSurfaces (each canonical id is referenced by its own canonical cell),
        // so the shape meshes still resolve; the extra records are the variant surfaces. Guard that
        // invariant: a baked section surface missing from allSurfaces would ship an untextured shape mesh.
        if (runtimeShapeRecords != null)
        {
            if (!runtimeShapeSurfaces!.IsSubsetOf(allSurfaces))
                throw new InvalidDataException(
                    "envcell runtime corpus: a baked shape-section surface is absent from allSurfaces; " +
                    "the surface-binding set no longer covers the shape meshes' own sections");
            RuntimeContentArchive.WriteEnvCellShapeCorpus(
                runtimeShapeRecords, allSurfaces, runtimeAcsmOut!);
        }
      }

        // Packed binary always (offset table per landblock word; the runtime seeks + parses only the
        // player's block). JSON only for region runs -- ~2 GB at whole-world scale.
        foreach (var cells in manifest.Values)
            PlacementBin.AssignStableIds(cells.SelectMany(c => c.statics));
        var bin = new SortedDictionary<string, List<PlacementBin.BinCell>>();
        foreach (var (blockKey, cells) in manifest)
            bin[blockKey] = cells.Select(cl => new PlacementBin.BinCell
            {
                CellIdx = (ushort)Convert.ToUInt32(cl.cell.AsSpan(2).ToString(), 16),
                ShapeKey = cl.ShapeKey,
                Pos = cl.pos,
                Rot = cl.rot,
                Statics = cl.statics,
                Visible = cl.visible.Select(v => (ushort)v).ToArray(),
                Surfaces = cl.SurfaceIds,
                SeenOutside = cl.seen_outside,
            }).ToList();
        var binPath = Path.Combine(outDir, "landblock_envcells.bin");
        var binBytes = PlacementBin.WriteEnvCells(binPath, bin);
        var portalPath = Path.Combine(outDir, "landblock_envcell_portals.bin");
        var portalBytes = portals.Write(portalPath);

        // Terrain cutout blob (ADR 0003): for each surface-building block, clip the 8x8
        // heightmesh to the building floor outline (Clipper2 union of the coplanar floor polys, then the
        // terrain minus that, triangulated) and export the resulting 2D grass triangles. The runtime
        // reconstructs each vertex's height/normal/UV and renders them; the building floor fills the hole
        // exactly coplanar -- no z-fight, no seam, at any wall angle. Independent of --no-shapes.
        var cutTris = new SortedDictionary<uint, float[]>();
        var clipEnvCache = new Dictionary<uint, DatEnvironment?>();
        var heightTable = Dats.Portal.Get<DatRegion>(0x13000000).LandHeightTable;
        foreach (var (blockWord, cells) in buildingCells)
        {
            var terrainZ = BuildHeightSampler(blockWord, heightTable);
            var footprint = BlockFootprint(cells, clipEnvCache, terrainZ, blockWord);
            if (footprint.Count == 0) continue; // no coplanar floor here -> no cut (full terrain)
            int lbX = (int)((blockWord >> 8) & 0xFF), lbY = (int)(blockWord & 0xFF);
            var tris = TerrainClip.ClipBlock(lbX, lbY, footprint);
            if (tris.Count > 0) cutTris[blockWord] = tris.ToArray();
        }
        var cutPath = Path.Combine(outDir, "landblock_terrain_cut.bin");
        var cutBytes = PlacementBin.WriteTerrainCut(cutPath, cutTris);
        var cutBlocks = cutTris.Count;
        if (!all)
        {
            var path = Path.Combine(outDir, "landblock_envcells.json");
            File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
            {
                ["generator"] = "datpipe",
                ["kind"] = "landblock word -> dungeon/interior EnvCells (shape key + frame + surfaces + statics + visible PVS)",
                ["center"] = $"0x{c:X4}", ["radius"] = radius, ["blocks"] = manifest.Count,
                ["cells"] = manifest,
            }, Json));
            Console.WriteLine($"  -> {path}");
        }

        Console.WriteLine($"export-envcells: {(all ? "WHOLE WORLD" : $"center 0x{c:X4} ({cx},{cy}) radius {radius}")} -> {manifest.Count:N0} blocks, " +
                          $"{cellCount:N0} cells ({orphanSkipped:N0} orphan cells skipped -- unreferenced by any building), " +
                          $"{geomCount:N0} shape meshes, {staticCount:N0} static objects " +
                          $"({degradedSkipped:N0} collision-only statics skipped -- degrade chain selects nothing)");
        Console.WriteLine($"  -> {binPath} ({binBytes:N0} bytes)");
        Console.WriteLine($"  -> {portalPath} ({portalBytes:N0} bytes)");
        Console.WriteLine($"  -> {cutPath} ({cutBlocks:N0} landblocks cut, {cutBytes:N0} bytes)");

        if (exportShapes && writeGltf && gfxObjIds.Count > 0)
        {
            Console.WriteLine($"  exporting {gfxObjIds.Count} referenced static-object GfxObj meshes...");
            int gok = 0;
            foreach (var id in gfxObjIds)
            {
                try { if (Exporter.Export(id, outDir) == 0) gok++; }
                catch (Exception ex) { Console.Error.WriteLine($"    skip 0x{id:X8}: {ex.Message}"); }
            }
            Console.WriteLine($"  exported {gok}/{gfxObjIds.Count} GfxObj meshes");
        }
        else if (!exportShapes)
        {
            Console.WriteLine("  --no-shapes: skipped shape meshes / envcell_shapes.json / surface carrier / GfxObj meshes (bin-only regen)");
        }
        return manifest.Count > 0 ? 0 : 1;
    }

    /// <summary>Audit for the per-shape mesh design (see docs/asset-pipeline.md): the exporter
    /// groups polygons into primitives BY RESOLVED SURFACE ID, so if the canonical (first-seen)
    /// variant of a shape maps two surface INDICES to the same id, they merge into ONE mesh slot.
    /// A runtime per-cell material override keyed on the canonical slot then cannot retexture those
    /// indices independently -- correct only if NO other variant of that shape distinguishes them.
    /// This scans every EnvCell world-wide and counts violations of that condition.</summary>
    public static int SlotAudit()
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded");
            return 1;
        }
        // shape -> canonical surface list; shape -> set of distinct variant lists
        var canon = new Dictionary<uint, List<uint>>();
        var variants = new Dictionary<uint, HashSet<string>>();
        var lists = new Dictionary<uint, List<List<uint>>>();
        int cells = 0;
        foreach (var key in Dats.Cell!.DirectoryOrderIds)
        {
            var idx = key & 0xFFFF;
            if (idx < 0x0100 || idx > 0xFFFD) continue;
            var ec = Dats.Cell!.Get<DatEnvCell>(key);
            uint shapeKey = ((ec.EnvironmentId & 0xFFFF) << 16) | ec.CellStructure;
            var joined = string.Join(",", ec.Surfaces.Select(s => s.ToString("X8")));
            if (!canon.ContainsKey(shapeKey))
            {
                canon[shapeKey] = new List<uint>(ec.Surfaces);
                variants[shapeKey] = new HashSet<string>();
                lists[shapeKey] = new List<List<uint>>();
            }
            if (variants[shapeKey].Add(joined))
                lists[shapeKey].Add(new List<uint>(ec.Surfaces));
            cells++;
        }
        int shapesMulti = 0, shapesWithMerges = 0, violations = 0;
        foreach (var (shape, cl) in canon)
        {
            if (lists[shape].Count <= 1) continue;
            shapesMulti++;
            // canonical merge classes: indices with equal ids in the canonical list
            var byId = new Dictionary<uint, List<int>>();
            for (int i = 0; i < cl.Count; i++)
            {
                if (!byId.TryGetValue(cl[i], out var l)) byId[cl[i]] = l = new List<int>();
                l.Add(i);
            }
            var merged = byId.Values.Where(l => l.Count > 1).ToList();
            if (merged.Count == 0) continue;
            shapesWithMerges++;
            // violation: some variant distinguishes two canonically-merged indices
            foreach (var v in lists[shape])
                foreach (var group in merged)
                    if (group.Any(i => i < v.Count && v[i] != v[group[0]]))
                    {
                        violations++;
                        goto nextShape;
                    }
            nextShape: ;
        }
        Console.WriteLine($"envcell-slot-audit: {cells:N0} cells, {canon.Count:N0} shapes, " +
                          $"{shapesMulti:N0} shapes with >1 variant, {shapesWithMerges:N0} of those have " +
                          $"canonically-merged indices, {violations:N0} shapes where a variant distinguishes " +
                          "a canonical merge (0 = name-keyed overrides are safe; exporter can stay per-id)");
        return 0;
    }
}
