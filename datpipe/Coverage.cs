using System.Numerics;
using System.Text.Json;
using Clipper2Lib;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Baked sky-coverage export (ADR 0016 P1). The weather surface response (wet/puddles) must NOT wet the
/// ground that lives UNDER a roof or overhang -- the terrain heightmesh is drawn coplanar under surface
/// buildings (SeenOutside cells keep the landscape; see EnvCells/TerrainClip), so without a coverage gate
/// the floor of every building would darken and puddle in the rain. This bakes, per landblock, a signed
/// distance field of the roof footprint so the terrain material can gate wetness by "sky openness".
///
/// Two roof sources, both knowable offline:
///   * EnvCell roofs  -- the SAME SeenOutside interior cells the cutout uses, but the INVERSE Z-band:
///     near-horizontal cell surfaces sitting well ABOVE the terrain (ceilings / room roofs), not the
///     +-5 cm coplanar floor band. See EnvCells.ShapeSurfaceTris / BuildHeightSampler.
///   * Building/overhang roofs over open ground -- LandblockInfo (0xXXYYFFFE) Buildings + Objects: their
///     Setup/GfxObj geometry posed by the placement Frame (reusing Exporter.CanonicalFrames' Resting??
///     Default per-part pose, same transform chain the mesh exporter bakes), keeping the near-horizontal
///     polys above the terrain.
/// Roof triangles are projected to XY (landblock-local metres, AC Z-up -- NO glTF Y-up swap, matching
/// BlockFloorPaths2D), Clipper2-unioned into a footprint, rasterised to a supersampled inside/outside mask,
/// and turned into a signed distance field (an SDF bilinear-reconstructs a STRAIGHT edge at any wall angle,
/// where raw coverage curves it -- the same lesson as ADR 0003's terrain cutout).
///
/// File format (little-endian, byte-packed -- see AcWorldStreamer):
///   magic "ACCV" (4), version u32 = 3, coverageRes u16, landblockCount u32          (14-byte header)
///   INDEX: landblockCount fixed 28-byte entries:
///     word u16, kind u8, pad u8 (=0), uniform u8[4] (R G B A), compLen u32, offset u64,
///     roofBaseM f32, roofRangeM f32
///   payload region:
///     kind 0 (UNIFORM): no payload -- every texel = uniform[0..3].
///     kind 1 (ZLIB): compLen bytes at offset; zlib-inflates to exactly coverageRes^2 * 4 bytes, ONE
///       interleaved RGBA plane. R/G are the lower roof layer's independent footprint SDF and
///       absolute AC roof Z; B/A are the upper layer's independent SDF/Z. Both heights share the
///       per-entry roofBaseM/roofRangeM remap. Layers are ordered by absolute height per texel.
/// SPARSE: only landblocks WITH a roof footprint get an entry. A block with no entry is fully sky-open --
/// the runtime binds no coverage texture and the material's Coverage default (R=0) reads as open.
/// </summary>
internal static class Coverage
{
    private const int CoverageRes = 128;     // texels/side (alignment is via normalized UV, so res-independent)
    private const int Super = 4;             // supersample factor for the mask raster (sub-texel edges)
    private const float BlockMeters = 192f;  // 8 cells * 24 m
    // |world normal.z| to count a surface as a roof. LOWER than the cutout's floor threshold (0.5): AC
    // roofs are frequently PITCHED (a 63deg pitch has n.z ~ 0.45), and a pitched roof still shadows the
    // ground under its XY projection, so 0.5 left gaps in the footprint. 0.25 admits pitches up to ~75deg
    // while still rejecting walls/doors (near-vertical, n.z ~ 0), which in any case project to XY slivers.
    private const float RoofMinNz = 0.25f;
    // A roof/ceiling sits well ABOVE the coplanar floor band (+-5 cm) and above shallow steps; anything
    // this far over the terrain height blocks the sky at that (x,y). Buildings flatten their pad to the
    // floor Z, so a genuine roof clusters metres up. Excludes floors, treads, and low platforms.
    private const float RoofMinDzM = 0.6f;
    private const float SdfBandTexels = 1.5f;   // SDF slope: +-this many coverage texels spans R in [0,1]
    private const float LayerMergeEpsilonM = 0.15f; // coplanar overlap is one roof, not two levels
    // A placed model's faces are classified by which way they face; a near-vertical face crosses a
    // vertical sample line only at a grazing sliver and says nothing about inside or outside.
    private const float FacingMinNz = 0.02f;
    // Two faces of one facing at the same sample this close in height are one surface hit twice (the
    // sample lies on the edge they share), not a way in and a way back out.
    private const float SharedEdgeEpsilonM = 0.001f;
    private readonly record struct RoofTri(Vector3 A, Vector3 B, Vector3 C);
    // One face of a placed model, posed into the landblock, with its outward unit normal N; Roof when it
    // passes the roof test on its own (RoofMinNz and RoofMinDzM at its centroid).
    private readonly record struct SolidTri(Vector3 A, Vector3 B, Vector3 C, Vector3 N, bool Roof)
    {
        public bool Down => N.Z < 0f;
        public bool CrossesVertical => MathF.Abs(N.Z) >= FacingMinNz;
    }

    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    /// <summary>Export coverage for a (2*radius+1)^2 region centred on a landblock, or the whole 255x255
    /// world when all=true. center may be a landblock word (0xXXYY) or a full cell id.</summary>
    public static int ExportCoverage(uint center, int radius, string outDir, bool all = false)
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded (needs loadCell=true; close the running client and retry)");
            return 1;
        }
        var c = center <= 0xFFFF ? center : (center >> 16);
        int cx = (int)((c >> 8) & 0xFF), cy = (int)(c & 0xFF);
        Directory.CreateDirectory(outDir);

        var heightTable = Dats.Portal.Get<DatRegion>(0x13000000).LandHeightTable;

        bool InRegion(uint word)
        {
            if (all) return true;
            int x = (int)((word >> 8) & 0xFF), y = (int)(word & 0xFF);
            return Math.Abs(x - cx) <= radius && Math.Abs(y - cy) <= radius;
        }

        // Words that carry static content (0xXXYYFFFE). Surface buildings and their SeenOutside cells
        // only ever live in such blocks, so this bounds the EnvCell read to building blocks (skips the
        // vast wilderness). A word with no LandblockInfo has no roofs -> no coverage entry.
        var infoWords = new SortedSet<uint>();
        foreach (var key in Dats.Cell!.Ids)
            if ((key & 0xFFFF) == 0xFFFE && InRegion(key >> 16))
                infoWords.Add(key >> 16);

        // Bucket each building block's interior cell ids, in directory order (parsed per block below).
        var cellKeysByWord = new Dictionary<uint, List<uint>>();
        foreach (var key in Dats.Cell!.DirectoryOrderIds)
        {
            var idx = key & 0xFFFF;
            if (idx < 0x0100 || idx > 0xFFFD) continue;
            var word = key >> 16;
            if (!infoWords.Contains(word)) continue;   // only building blocks bear surface roofs
            if (!cellKeysByWord.TryGetValue(word, out var list)) cellKeysByWord[word] = list = new();
            list.Add(key);
        }

        // Each block bakes independently, so the blocks fan out across threads (issue #8044); the
        // entries are keyed and sorted by word, so the blob is byte-identical to a serial run.
        using var envCaches = new ThreadLocal<Dictionary<uint, DatEnvironment?>>(() => new());
        var baked = ParallelExport.Map(infoWords.ToArray(), word =>
            BakeWord(word, heightTable, cellKeysByWord.GetValueOrDefault(word), envCaches.Value!));
        var entries = new SortedDictionary<uint, BakedWord>();
        foreach (var entry in baked)
            if (entry is { } e)
                entries[e.Word] = e;

        var binPath = Path.Combine(outDir, "landblock_coverage.bin");
        long bytes = WriteBlob(binPath, entries);
        var manifest = new Dictionary<string, object>
        {
            ["generator"] = "datpipe",
            ["kind"] = "landblock word -> baked sky-coverage SDF (roof footprint) for the weather surface gate",
            ["bin"] = "landblock_coverage.bin",
            ["accv_version"] = 3,
            ["full_world_scan"] = all,
            ["coverageRes"] = CoverageRes,
            ["blockMeters"] = BlockMeters,
            ["roofMinDzM"] = RoofMinDzM,
            ["sdfBandTexels"] = SdfBandTexels,
            ["encoding"] = "RGBA8: lower SDF/height, upper SDF/height",
            ["heightEncoding"] = "G/A = (absoluteAcRoofZM - roofBaseM) / roofRangeM",
            ["heightAggregation"] = "minimum finite supersample per coarse texel",
            ["heightQuantization"] = "floor conservative",
            ["roofBlocks"] = entries.Count,
            ["bytes"] = bytes,
            ["landblock_coverage_sha256"] = Sha256File(binPath),
            ["landblock_coverage_sha1"] = Sha1File(binPath),
        };
        File.WriteAllText(Path.Combine(outDir, "landblock_coverage.json"), JsonSerializer.Serialize(manifest, Json));

        Console.WriteLine($"export-coverage: {(all ? "WHOLE WORLD" : $"center 0x{c:X4} ({cx},{cy}) radius {radius}")} -> " +
                          $"{entries.Count:N0} roofed blocks of {infoWords.Count:N0} building blocks");
        Console.WriteLine($"  -> {binPath} ({bytes:N0} bytes, res {CoverageRes})");
        return entries.Count > 0 ? 0 : 1;
    }

    /// <summary>One entry of the blob. Payload is its zlib-compressed RGBA plane, or null when every texel
    /// is (Ur, Ug, Ub, Ua).</summary>
    private readonly record struct BakedWord(uint Word, byte[]? Payload, byte Ur, byte Ug, byte Ub, byte Ua,
                                             float RoofBaseM, float RoofRangeM);

    /// <summary>One building block's coverage entry, or null when it has no roof footprint.</summary>
    private static BakedWord? BakeWord(uint word, IReadOnlyList<float> heightTable, List<uint>? cellKeys,
                                       Dictionary<uint, DatEnvironment?> envCache)
    {
        var terrainZ = EnvCells.BuildHeightSampler(word, heightTable);
        var roofTris = new List<PathD>();
        var roofHeightTris = new List<RoofTri>();
        var solids = new List<List<SolidTri>>();

        // EnvCell roofs (inverse of the cutout floor band): the block's SeenOutside interior cells.
        if (cellKeys is not null)
        {
            var cutoff = EnvCells.RealCellCutoff(word);
            var shown = EnvCells.RoomsBuildingsShow(word);
            foreach (var key in cellKeys)
            {
                if (cutoff != null && (key & 0xFFFF) >= cutoff) continue;   // orphan cell -- never instantiated
                if (!shown.Contains((ushort)key)) continue;   // no building shows it: it has no roof outdoors (#9355)
                var ec = Dats.Cell!.Get<DatEnvCell>(key);
                if (!ec.SeenOutside) continue;            // dungeon cell -> hides terrain -> no gate needed
                var tris = EnvCells.ShapeSurfaceTris(ec.EnvironmentId, ec.CellStructure, envCache, ec.CellPortals);
                AddRoofTris(roofTris, roofHeightTris, tris, ec.Position.Orientation, ec.Position.Origin, terrainZ);
            }
        }

        // Building / overhang roofs over open ground (LandblockInfo Buildings + Objects).
        var infoId = (word << 16) | 0xFFFE;
        if (Dats.Cell!.Contains(infoId))
        {
            var info = Dats.Cell!.Get<DatLandblockInfo>(infoId);
            // A building shell has no floor of its own (the terrain is its floor), so its walls would
            // read as a solid's: its roof faces shelter as they are. Every other placed object is a solid.
            foreach (var b in info.Buildings)
                AddPlacementRoofTris(roofTris, roofHeightTris, null, b.ModelId, b.Frame, terrainZ);
            foreach (var s in info.Objects)
                AddPlacementRoofTris(roofTris, roofHeightTris, solids, s.Id, s.Frame, terrainZ);
        }

        if (roofTris.Count == 0 || !TerrainClip.HasFootprint(roofTris)) return null;

        var (rgba, uniform, ur, ug, ub, ua, roofBaseM, roofRangeM) = BakeBlock(roofHeightTris, solids, terrainZ);
        // A footprint that rasterised to NO covered texels (a degenerate sub-texel roof) bakes to a
        // uniform fully-open plane. Emitting it would bind a coverageRes^2 texture identical to no
        // entry -- so skip it: a missing entry already reads as open (R below the material's edge).
        if (uniform && ur < 128) return null;
        return new BakedWord(word, uniform ? null : ZlibPayload.Compress(rgba), ur, ug, ub, ua, roofBaseM, roofRangeM);
    }

    /// <summary>Keep the near-horizontal triangles of a posed shape that sit above the terrain roof band,
    /// appending their XY footprint (landblock-local metres) to roofTris. rot/pos pose the shape into the
    /// landblock frame (AC Z-up); dz is measured against the terrain height at the triangle centroid.</summary>
    private static void AddRoofTris(List<PathD> roofTris, List<RoofTri> heightTris, Vector3[] tris,
                                    Quaternion rot, Vector3 pos, Func<float, float, float> terrainZ)
    {
        for (int t = 0; t + 2 < tris.Length; t += 3)
        {
            var a = Vector3.Transform(tris[t], rot) + pos;
            var b = Vector3.Transform(tris[t + 1], rot) + pos;
            var cc = Vector3.Transform(tris[t + 2], rot) + pos;
            var n = Vector3.Cross(b - a, cc - a);
            if (n.Length() < 1e-6f) continue;
            n = Vector3.Normalize(n);
            if (MathF.Abs(n.Z) < RoofMinNz) continue;   // vertical wall / door -- not a roof
            float cx = (a.X + b.X + cc.X) / 3f, cy = (a.Y + b.Y + cc.Y) / 3f, cz = (a.Z + b.Z + cc.Z) / 3f;
            float dz = cz - terrainZ(cx, cy);
            if (dz <= RoofMinDzM) continue;                    // floor / step / coplanar -- not a roof
            roofTris.Add(new PathD { new(a.X, a.Y), new(b.X, b.Y), new(cc.X, cc.Y) });
            heightTris.Add(new RoofTri(a, b, cc));
        }
    }

    /// <summary>Add a placed Setup (0x02) or GfxObj (0x01) at a landblock-local Frame. With solids, every
    /// face joins one solid with its outward normal and whether it passes the roof test, so the raster can
    /// tell a model's own top from a roof over open air (RasterRoofLayers); without, its roof faces go to
    /// heightTris as plain roofs. Either way its roof faces' footprint goes to roofTris. The Setup parts are posed by Exporter.CanonicalFrames (Resting ??
    /// Default), the same at-rest pose the mesh exporter bakes, then the whole model is posed by the
    /// placement Frame -- all in AC Z-up landblock-local metres (no glTF Y-up swap).</summary>
    private static void AddPlacementRoofTris(List<PathD> roofTris, List<RoofTri> heightTris,
                                             List<List<SolidTri>>? solids,
                                             uint modelId, DatFrame frame,
                                             Func<float, float, float> terrainZ)
    {
        var hi = (byte)(modelId >> 24);
        if (hi != 0x01 && hi != 0x02) return;                 // 0xFFFFFFFF and other placeholders
        if (Markers.IsMarker(modelId)) return;                // client-hidden markers (see Markers.cs)
        var bq = frame.Orientation;
        var bp = frame.Origin;
        var solid = new List<SolidTri>();
        bool anyRoof = false;
        void EmitGfx(DatGfxObj g, (Quaternion rot, Vector3 scale, Vector3 trans)? part)
        {
            var verts = g.VertexArray.Vertices;
            // A mirroring part scale reverses the winding, and with it which way each face looks.
            bool mirrored = part is { } m && m.scale.X * m.scale.Y * m.scale.Z < 0f;
            foreach (var poly in g.Polygons.Values)
            {
                var ids = poly.VertexIds;
                if (ids.Count < 3) continue;
                Vector3 Pose(int vid)
                {
                    var v = verts[(ushort)vid].Origin;
                    if (part is { } p) v = Vector3.Transform(v * p.scale, p.rot) + p.trans;  // part -> setup
                    return Vector3.Transform(v, bq) + bp;                                    // setup -> landblock
                }
                var v0 = Pose(ids[0]);
                for (int k = 1; k < ids.Count - 1; k++)        // fan (0, k, k+1), matching the exporter
                {
                    var a = v0; var b = Pose(ids[k]); var cc = Pose(ids[k + 1]);
                    var n = Vector3.Cross(b - a, cc - a);
                    if (n.Length() < 1e-6f) continue;
                    n = Vector3.Normalize(n);
                    float cx = (a.X + b.X + cc.X) / 3f, cy = (a.Y + b.Y + cc.Y) / 3f, cz = (a.Z + b.Z + cc.Z) / 3f;
                    bool roof = MathF.Abs(n.Z) >= RoofMinNz && cz - terrainZ(cx, cy) > RoofMinDzM;
                    // The fan's right-handed normal points out of the model (a rock's top reads up).
                    if (solids is not null) solid.Add(new SolidTri(a, b, cc, mirrored ? -n : n, roof));
                    if (!roof) continue;
                    anyRoof = true;
                    if (solids is null) heightTris.Add(new RoofTri(a, b, cc));
                    roofTris.Add(new PathD { new(a.X, a.Y), new(b.X, b.Y), new(cc.X, cc.Y) });
                }
            }
        }

        try
        {
            if (hi == 0x01)
            {
                if (Dats.Portal.Contains(modelId))
                    EmitGfx(Dats.Portal.Get<DatGfxObj>(modelId), null);
            }
            else
            {
                var setup = Dats.Portal.Get<DatSetup>(modelId);
                var frames = Exporter.CanonicalFrames(setup);
                for (int i = 0; i < setup.Parts.Count; i++)
                {
                    var partId = setup.Parts[i];
                    if ((partId >> 24) != 0x01 || !Dats.Portal.Contains(partId)) continue;
                    var g = Dats.Portal.Get<DatGfxObj>(partId);
                    var scale = i < setup.DefaultScale.Count ? setup.DefaultScale[i] : Vector3.One;
                    var pf = frames is not null && i < frames.Count ? frames[i] : null;
                    (Quaternion rot, Vector3 scale, Vector3 trans)? part =
                        pf is not null ? (pf.Orientation, scale, pf.Origin)
                        : scale != Vector3.One ? (Quaternion.Identity, scale, Vector3.Zero)
                        : null;
                    EmitGfx(g, part);
                }
            }
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine($"  coverage: skip model 0x{modelId:X8}: {ex.Message}");
        }
        if (anyRoof && solids is not null) solids.Add(solid);
    }

    /// <summary>Rasterise roof triangles into the two lowest distinct height layers at every sample,
    /// compute an independent signed-distance footprint for each layer, and quantise them to RGBA8.
    /// Returns the interleaved bytes, uniform texel, and the shared height remap.</summary>
    private static (byte[] rgba, bool uniform, byte ur, byte ug, byte ub, byte ua,
                    float roofBaseM, float roofRangeM)
        BakeBlock(List<RoofTri> heightTris, List<List<SolidTri>>? solids = null,
                  Func<float, float, float>? terrainZ = null)
    {
        const int fine = Fine;
        var scratch = t_scratch ??= new BakeScratch();
        var (fineLower, fineUpper) = (scratch.Lower, scratch.Upper);
        RasterRoofLayers(heightTris, solids ?? new(), terrainZ ?? ((_, _) => 0f), fine, fineLower, fineUpper);
        var lowerSdf = SignedDistanceTexels(fineLower, fine, scratch);
        var upperSdf = SignedDistanceTexels(fineUpper, fine, scratch);

        var coarseLower = new float[CoverageRes * CoverageRes];
        var coarseUpper = new float[CoverageRes * CoverageRes];
        Array.Fill(coarseLower, float.NaN);
        Array.Fill(coarseUpper, float.NaN);
        float minHeight = float.PositiveInfinity, maxHeight = float.NegativeInfinity;
        for (int ty = 0; ty < CoverageRes; ty++)
            for (int tx = 0; tx < CoverageRes; tx++)
            {
                // A coarse texel can straddle a pitched roof. Averaging its supersamples can put
                // the encoded roof plane above the roof surface itself, so that roof incorrectly
                // classifies part of its own texel as covered. Retain the lowest sampled plane:
                // it is conservative for self-coverage while still representing the first roof
                // encountered by terrain and objects below.
                float lowerMin = float.PositiveInfinity, upperMin = float.PositiveInfinity;
                for (int sy = 0; sy < Super; sy++)
                    for (int sx = 0; sx < Super; sx++)
                    {
                        int fineIndex = (ty * Super + sy) * fine + tx * Super + sx;
                        float lower = fineLower[fineIndex];
                        float upper = fineUpper[fineIndex];
                        if (float.IsFinite(lower)) { lowerMin = MathF.Min(lowerMin, lower); }
                        if (float.IsFinite(upper)) { upperMin = MathF.Min(upperMin, upper); }
                    }
                int coarseIndex = ty * CoverageRes + tx;
                if (float.IsFinite(lowerMin))
                {
                    float height = lowerMin;
                    coarseLower[coarseIndex] = height;
                    minHeight = MathF.Min(minHeight, height);
                    maxHeight = MathF.Max(maxHeight, height);
                }
                if (float.IsFinite(upperMin))
                {
                    float height = upperMin;
                    coarseUpper[coarseIndex] = height;
                    minHeight = MathF.Min(minHeight, height);
                    maxHeight = MathF.Max(maxHeight, height);
                }
            }

        // One byte is enough within a landblock when remapped by per-entry base/range. Keep a non-zero
        // range so flat roofs decode without a divide-by-zero special case in the material.
        if (!float.IsFinite(minHeight)) { minHeight = 0f; maxHeight = 0f; }
        float roofBaseM = minHeight;
        float roofRangeM = MathF.Max(maxHeight - minHeight, 0.1f);

        var rgba = new byte[CoverageRes * CoverageRes * 4];
        for (int ty = 0; ty < CoverageRes; ty++)
            for (int tx = 0; tx < CoverageRes; tx++)
            {
                int i = ty * CoverageRes + tx;
                int e = i * 4;
                rgba[e] = EncodeSdf(lowerSdf[i]);
                rgba[e + 1] = EncodeHeight(coarseLower[i], roofBaseM, roofRangeM);
                rgba[e + 2] = EncodeSdf(upperSdf[i]);
                rgba[e + 3] = EncodeHeight(coarseUpper[i], roofBaseM, roofRangeM);
            }

        byte r0 = rgba[0], g0 = rgba[1], b0 = rgba[2], a0 = rgba[3];
        bool uniform = true;
        for (int i = 0; uniform && i < rgba.Length; i += 4)
            if (rgba[i] != r0 || rgba[i + 1] != g0 || rgba[i + 2] != b0 || rgba[i + 3] != a0)
                uniform = false;
        return (rgba, uniform, r0, g0, b0, a0, roofBaseM, roofRangeM);
    }

    /// <summary>coverage-self-test: a watch deck under a tower roof stays sheltered when two lower
    /// layers (room ceiling, deck floor) share its column (issue #2443), independent of triangle order.</summary>
    internal static int SelfTest()
    {
        static RoofTri[] Square(float half, float z) => new[]
        {
            new RoofTri(new(96 - half, 96 - half, z), new(96 + half, 96 - half, z), new(96 + half, 96 + half, z)),
            new RoofTri(new(96 - half, 96 - half, z), new(96 + half, 96 + half, z), new(96 - half, 96 + half, z)),
        };
        // Room ceiling, deck floor, and a roof whose eaves overhang the shaft.
        var tower = Square(6, 10).Concat(Square(6, 15)).Concat(Square(8, 25)).ToList();
        var (rgba, _, _, _, _, _, roofBaseM, roofRangeM) = BakeBlock(tower);
        var reversed = Enumerable.Reverse(tower).ToList();
        if (!BakeBlock(reversed).rgba.SequenceEqual(rgba))
            return Fail("layer selection depends on triangle order");
        // Roof sheets within the merge epsilon of each other: every order bakes the same layers.
        var sheets = new[] { Square(8, 25f), Square(8, 25.14f), Square(8, 25.28f) };
        byte[]? firstOrder = null;
        foreach (var order in new[] { new[] { 0, 1, 2 }, new[] { 2, 1, 0 }, new[] { 1, 0, 2 }, new[] { 0, 2, 1 } })
        {
            var stack = Square(6, 10).Concat(order.SelectMany(i => sheets[i])).ToList();
            var baked = BakeBlock(stack).rgba;
            firstOrder ??= baked;
            if (!baked.SequenceEqual(firstOrder))
                return Fail("near-epsilon roof sheets bake differently by triangle order");
        }
        // A coplanar overlap is one layer.
        var coplanar = BakeBlock(Square(6, 10).Concat(Square(6, 10.1f)).ToList()).rgba;
        if (coplanar[(64 * CoverageRes + 64) * 4 + 2] >= 128)
            return Fail("coplanar overlap baked as two layers");
        float Height(int texel, int channel) => roofBaseM + rgba[texel * 4 + channel] / 255f * roofRangeM;
        bool Inside(int texel, int channel) => rgba[texel * 4 + channel] >= 128;
        int Texel(float x, float y) => (int)(y / BlockMeters * CoverageRes) * CoverageRes + (int)(x / BlockMeters * CoverageRes);
        float quantum = roofRangeM / 255f;

        var center = Texel(96, 96);
        if (!Inside(center, 0) || MathF.Abs(Height(center, 1) - 10) > quantum)
            return Fail($"tower lower layer is {Height(center, 1)}, expected the 10 m ceiling");
        if (!Inside(center, 2) || MathF.Abs(Height(center, 3) - 25) > quantum)
            return Fail($"tower upper layer is {Height(center, 3)}, expected the 25 m roof over the deck");
        // Under the eaves only the roof is present: it is the lower layer and nothing sits above it.
        var eave = Texel(96 + 7, 96);
        if (!Inside(eave, 0) || MathF.Abs(Height(eave, 1) - 25) > quantum || Inside(eave, 2))
            return Fail("eave texel should carry the roof alone");
        // A placed solid (issue #8943): its top only shelters what is under its raised underside.
        static List<SolidTri> Box(float half, float bottom, float top, bool floor = true, bool walls = true)
        {
            var middle = new Vector3(96, 96, (bottom + top) / 2f);
            var faces = new List<SolidTri>();
            void Quad(params Vector3[] q)
            {
                foreach (var (a, b, c) in new[] { (q[0], q[1], q[2]), (q[0], q[2], q[3]) })
                {
                    var n = Vector3.Normalize(Vector3.Cross(b - a, c - a));
                    var centroid = (a + b + c) / 3f;
                    if (Vector3.Dot(n, centroid - middle) < 0f) n = -n;   // outward
                    bool roof = MathF.Abs(n.Z) >= RoofMinNz && centroid.Z > RoofMinDzM;
                    faces.Add(new SolidTri(a, b, c, n, roof));
                }
            }
            Vector3 P(float x, float y, float z) => new(96 + x, 96 + y, z);
            float h = half;
            Quad(P(-h, -h, top), P(h, -h, top), P(h, h, top), P(-h, h, top));
            if (floor) Quad(P(-h, -h, bottom), P(h, -h, bottom), P(h, h, bottom), P(-h, h, bottom));
            if (walls)
            {
                Quad(P(-h, -h, bottom), P(h, -h, bottom), P(h, -h, top), P(-h, -h, top));
                Quad(P(h, -h, bottom), P(h, h, bottom), P(h, h, top), P(h, -h, top));
                Quad(P(h, h, bottom), P(-h, h, bottom), P(-h, h, top), P(h, h, top));
                Quad(P(-h, h, bottom), P(-h, -h, bottom), P(-h, -h, top), P(-h, h, top));
            }
            return faces;
        }
        var noOpen = new List<RoofTri>();
        static float Ground(float x, float y) => 0f;
        var grounded = BakeBlock(noOpen, new() { Box(6, -0.5f, 5f) }, Ground);
        if (grounded.rgba[center * 4] >= 128)
            return Fail("a closed box resting on the ground sheltered its own top");
        var shell = BakeBlock(noOpen, new() { Box(6, -0.5f, 5f, floor: false) }, Ground);
        if (shell.rgba[center * 4] >= 128)
            return Fail("a bottomless shell resting on the ground sheltered its own top");
        var raised = BakeBlock(noOpen, new() { Box(6, 3f, 3.5f) }, Ground);
        foreach (var solid in new[] { Box(6, 3f, 3.5f), Box(6, -0.5f, 5f, floor: false), Box(6, 3f, 4f, floor: false, walls: false) })
        {
            var forward = BakeBlock(noOpen, new() { solid }, Ground).rgba;
            var backward = BakeBlock(noOpen, new() { Enumerable.Reverse(solid).ToList() }, Ground).rgba;
            if (!forward.SequenceEqual(backward))
                return Fail("a solid bakes differently by face order");
        }
        float RaisedHeight(int texel) => raised.roofBaseM + raised.rgba[texel * 4 + 1] / 255f * raised.roofRangeM;
        if (raised.rgba[center * 4] < 128 || MathF.Abs(RaisedHeight(center) - 3f) > raised.roofRangeM / 255f + 1e-4f)
            return Fail($"a raised slab should shelter below its 3 m underside, got {RaisedHeight(center)}");
        var sheet = Box(6, 3f, 4f, floor: false, walls: false);
        var oneSided = BakeBlock(noOpen, new() { sheet }, Ground);
        float SheetHeight(int texel) => oneSided.roofBaseM + oneSided.rgba[texel * 4 + 1] / 255f * oneSided.roofRangeM;
        if (oneSided.rgba[center * 4] < 128 || MathF.Abs(SheetHeight(center) - 4f) > oneSided.roofRangeM / 255f + 1e-4f)
            return Fail("a one-sided roof sheet lost its shelter");
        // The distance field reads as the exact one once encoded, on scattered roofs that also touch the edges.
        var random = new Random(8044);
        var layer = new float[Fine * Fine];
        for (int trial = 0; trial < 4; trial++)
        {
            Array.Fill(layer, float.NaN);
            var covered = new List<(int X, int Y)>();
            for (int roof = 0; roof < 3 + trial; roof++)
            {
                int left = random.Next(Fine), top = random.Next(Fine), size = 1 + random.Next(12);
                for (int y = top; y < Math.Min(Fine, top + size); y++)
                    for (int x = left; x < Math.Min(Fine, left + size); x++)
                        if (random.Next(5) > 0) layer[y * Fine + x] = 1f;
            }
            for (int i = 0; i < layer.Length; i++) if (float.IsFinite(layer[i])) covered.Add((i % Fine, i / Fine));
            var field = SignedDistanceTexels(layer, Fine, new BakeScratch());
            for (int texel = 0; texel < field.Length; texel++)
            {
                float sum = 0f;
                for (int sample = 0; sample < Super * Super; sample++)
                {
                    int x = texel % CoverageRes * Super + sample % Super, y = texel / CoverageRes * Super + sample / Super;
                    int best = int.MaxValue;
                    if (float.IsFinite(layer[y * Fine + x]))
                    {
                        for (int oy = Math.Max(0, y - 20); oy < Math.Min(Fine, y + 21); oy++)
                            for (int ox = Math.Max(0, x - 20); ox < Math.Min(Fine, x + 21); ox++)
                                if (!float.IsFinite(layer[oy * Fine + ox]))
                                    best = Math.Min(best, (ox - x) * (ox - x) + (oy - y) * (oy - y));
                        sum += MathF.Sqrt(best);
                    }
                    else
                    {
                        foreach (var (ox, oy) in covered)
                            best = Math.Min(best, (ox - x) * (ox - x) + (oy - y) * (oy - y));
                        sum -= MathF.Sqrt(best);
                    }
                }
                if (EncodeSdf(sum * (1f / (Super * Super)) / Super) != EncodeSdf(field[texel]))
                    return Fail($"the distance field differs from the exact one at texel {texel}");
            }
        }
        Console.WriteLine("coverage-self-test: ok (stacked tower keeps its roof over the deck; solids shelter below their underside)");
        return 0;
    }

    private static int Fail(string message)
    {
        Console.Error.WriteLine($"coverage-self-test: FAIL: {message}");
        return 1;
    }

    private static byte EncodeSdf(float distance)
    {
        float value = 0.5f + distance / (2f * SdfBandTexels);
        return (byte)Math.Clamp((int)MathF.Round(Math.Clamp(value, 0f, 1f) * 255f), 0, 255);
    }

    private static byte EncodeHeight(float height, float roofBaseM, float roofRangeM)
        => float.IsFinite(height) ?
            // Decode must never place a conservative minimum roof plane above the sampled roof.
            (byte)Math.Clamp((int)MathF.Floor((height - roofBaseM) / roofRangeM * 255f), 0, 255) :
            (byte)0;

    /// <summary>Rasterise roof triangles at supersample resolution and retain the lowest and the highest
    /// distinct absolute AC Z values at every sample. The shader treats a point as sheltered when any
    /// stored layer lies above it, so the topmost layer must survive: keeping the two LOWEST let a
    /// tower's interior ceiling and watch-deck floor fill both slots and drop the roof over the deck
    /// (issue #2443). Intermediate layers add no shelter that the topmost one does not already give.
    ///
    /// A placed model is walked as a solid (issue #8943): up each sample line its faces alternate
    /// between a way in (a down-facing face) and a way out. Only the surface that first meets the
    /// sky from below shelters anything: the underside of a lump that hangs above the ground, or a
    /// one-sided sheet. The top of a rock or a log resting on the ground covers nothing but the
    /// model itself, and recording it there left a remastered replacement that sits a little lower
    /// than the retail top bare of snow and dry in the rain.</summary>
    private static void RasterRoofLayers(List<RoofTri> tris, List<List<SolidTri>> solids,
                                         Func<float, float, float> terrainZ,
                                         int res, float[] lower, float[] upper)
    {
        Array.Fill(lower, float.NaN);
        Array.Fill(upper, float.NaN);
        float scale = res / BlockMeters;
        void Contribute(int idx, float z)
        {
            // Plain extrema keep the result independent of triangle order.
            if (!float.IsFinite(lower[idx]) || z < lower[idx]) { lower[idx] = z; }
            if (!float.IsFinite(upper[idx]) || z > upper[idx]) { upper[idx] = z; }
        }
        foreach (var tri in tris)
            RasterTri(tri.A, tri.B, tri.C, res, scale, (idx, z) => Contribute(idx, z));

        var crossings = new List<(int Idx, float Z, bool Down, bool Roof)>();
        var merged = new List<(int Idx, float Z, bool Down, bool Roof)>();
        foreach (var solid in solids)
        {
            crossings.Clear();
            ShellProbe? shell = null;
            foreach (var tri in solid)
                if (tri.CrossesVertical)
                    RasterTri(tri.A, tri.B, tri.C, res, scale, (idx, z) => crossings.Add((idx, z, tri.Down, tri.Roof)));
            // Bottom up per sample; at one height a way in sorts before a way out, so a face the
            // sample grazes on a seam does not close the solid before it opens.
            crossings.Sort((p, q) => p.Idx != q.Idx ? p.Idx.CompareTo(q.Idx)
                                   : p.Z != q.Z ? p.Z.CompareTo(q.Z)
                                   : q.Down.CompareTo(p.Down));
            int start = 0;
            while (start < crossings.Count)
            {
                int idx = crossings[start].Idx;
                int end = start;
                while (end < crossings.Count && crossings[end].Idx == idx) end++;
                float px = (idx % res + 0.5f) / scale, py = (idx / res + 0.5f) / scale;
                float ground = terrainZ(px, py);
                // One surface met twice on a shared edge is one hit at its lowest height, a roof when
                // either face is, so the result does not depend on which face came first.
                merged.Clear();
                for (int i = start; i < end; i++)
                {
                    var c = crossings[i];
                    if (merged.Count > 0 && merged[^1] is var last && last.Down == c.Down &&
                        c.Z - last.Z <= SharedEdgeEpsilonM)
                    {
                        merged[^1] = last with { Roof = last.Roof || c.Roof };
                        continue;
                    }
                    merged.Add(c);
                }
                int depth = 0;
                float entryZ = 0f;
                bool entryRoof = false;
                foreach (var c in merged)
                {
                    if (c.Down)
                    {
                        if (depth++ == 0) { entryZ = c.Z; entryRoof = c.Roof; }
                    }
                    else if (depth == 0)
                    {
                        // An up-facing face met from below with no way in under it: the top of a
                        // bottomless shell (most rocks and logs) when the ground under it lies inside
                        // the model's walls, else a one-sided sheet such as an eave.
                        float probeZ = MathF.Min(ground + ShellProbeRiseM, c.Z - ShellProbeRiseM);
                        if (c.Roof && !(shell ??= new ShellProbe(solid, res)).IsInside(idx % res, idx / res,
                                new Vector3(px, py, probeZ)))
                            Contribute(idx, c.Z);
                    }
                    else if (--depth == 0 && (entryRoof || (c.Roof && entryZ - ground > RoofMinDzM)))
                    {
                        Contribute(idx, entryZ);                   // the underside of a raised lump
                    }
                }
                if (depth > 0 && entryRoof) Contribute(idx, entryZ);  // an unclosed shell keeps its underside
                start = end;
            }
        }
        // Coplanar overlap is one roof, not two levels.
        for (int i = 0; i < upper.Length; i++)
            if (float.IsFinite(upper[i]) && upper[i] - lower[i] <= LayerMergeEpsilonM)
                upper[i] = float.NaN;
    }

    /// <summary>Visit every sample (centre of a 1/scale m pixel) inside a triangle's XY projection with
    /// the triangle's height there.</summary>
    private static void RasterTri(Vector3 a, Vector3 b, Vector3 c, int res, float scale, Action<int, float> visit)
    {
        float minX = MathF.Min(a.X, MathF.Min(b.X, c.X));
        float maxX = MathF.Max(a.X, MathF.Max(b.X, c.X));
        float minY = MathF.Min(a.Y, MathF.Min(b.Y, c.Y));
        float maxY = MathF.Max(a.Y, MathF.Max(b.Y, c.Y));
        int x0 = Math.Clamp((int)MathF.Floor(minX * scale), 0, res - 1);
        int x1 = Math.Clamp((int)MathF.Ceiling(maxX * scale), 0, res - 1);
        int y0 = Math.Clamp((int)MathF.Floor(minY * scale), 0, res - 1);
        int y1 = Math.Clamp((int)MathF.Ceiling(maxY * scale), 0, res - 1);
        float den = (b.Y - c.Y) * (a.X - c.X) + (c.X - b.X) * (a.Y - c.Y);
        if (MathF.Abs(den) < 1e-8f) return;
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
            {
                float px = (x + 0.5f) / scale, py = (y + 0.5f) / scale;
                float wa = ((b.Y - c.Y) * (px - c.X) + (c.X - b.X) * (py - c.Y)) / den;
                float wb = ((c.Y - a.Y) * (px - c.X) + (a.X - c.X) * (py - c.Y)) / den;
                float wc = 1f - wa - wb;
                if (wa < -1e-5f || wb < -1e-5f || wc < -1e-5f) continue;
                visit(y * res + x, wa * a.Z + wb * b.Z + wc * c.Z);
            }
    }

    /// <summary>Tells whether a sample's probe point lies inside a placed model's shell: along the four
    /// horizontal axes, most of the first faces hit look away from the point (are met from their back). A
    /// bottomless shell has no face under its top, but its walls still enclose the space beneath it. A
    /// dense model asks this at thousands of samples, and an axis line through a sample only meets faces
    /// that span its row or its column, so each row and column finds its faces once (issue #8044).</summary>
    private sealed class ShellProbe
    {
        private readonly record struct Face(SolidTri Tri, float MinZ, float MaxZ);
        private readonly List<SolidTri> _solid;
        private readonly Face[]?[] _rows, _columns;   // by sample row and column, in the solid's face order

        public ShellProbe(List<SolidTri> solid, int res)
        {
            _solid = solid;
            _rows = new Face[res][];
            _columns = new Face[res][];
        }

        public bool IsInside(int column, int row, Vector3 point)
        {
            Span<float> nearest = stackalloc float[4];
            Span<bool> back = stackalloc bool[4];
            nearest.Fill(float.PositiveInfinity);
            Probe(_rows[row] ??= Spanning(point.Y, static v => v.Y), point, 0, nearest, back);
            Probe(_columns[column] ??= Spanning(point.X, static v => v.X), point, 2, nearest, back);
            int inside = 0, outside = 0;
            for (int d = 0; d < nearest.Length; d++)
            {
                if (float.IsFinite(nearest[d])) { if (back[d]) inside++; else outside++; }
            }
            return inside > outside;
        }

        /// <summary>The faces whose extent on one axis holds a coordinate.</summary>
        private Face[] Spanning(float at, Func<Vector3, float> axis)
        {
            var faces = new List<Face>();
            foreach (var tri in _solid)
            {
                float a = axis(tri.A), b = axis(tri.B), c = axis(tri.C);
                if (at < MathF.Min(a, MathF.Min(b, c)) || at > MathF.Max(a, MathF.Max(b, c))) continue;
                faces.Add(new Face(tri, MathF.Min(tri.A.Z, MathF.Min(tri.B.Z, tri.C.Z)),
                                   MathF.Max(tri.A.Z, MathF.Max(tri.B.Z, tri.C.Z))));
            }
            return faces.ToArray();
        }

        /// <summary>Look along a pair of opposite directions, from firstDirection on.</summary>
        private static void Probe(Face[] faces, Vector3 point, int firstDirection,
                                  Span<float> nearest, Span<bool> back)
        {
            foreach (ref readonly var face in faces.AsSpan())
            {
                if (point.Z < face.MinZ || point.Z > face.MaxZ) continue;   // wholly above or below
                for (int d = firstDirection; d < firstDirection + 2; d++)
                {
                    var dir = ShellProbeDirections[d];
                    float t = RayHit(point, dir, face.Tri);
                    if (t < nearest[d]) { nearest[d] = t; back[d] = Vector3.Dot(face.Tri.N, dir) > 0f; }
                }
            }
        }
    }

    private static readonly Vector3[] ShellProbeDirections =
        { Vector3.UnitX, -Vector3.UnitX, Vector3.UnitY, -Vector3.UnitY };
    // The inside probe starts this far over the ground (and under the face), clear of both.
    private const float ShellProbeRiseM = 0.25f;

    /// <summary>Distance along dir (a unit vector) to a triangle, or +infinity (Moller-Trumbore).</summary>
    private static float RayHit(Vector3 origin, Vector3 dir, SolidTri tri)
    {
        var e1 = tri.B - tri.A;
        var e2 = tri.C - tri.A;
        var pv = Vector3.Cross(dir, e2);
        float det = Vector3.Dot(e1, pv);
        if (MathF.Abs(det) < 1e-9f) return float.PositiveInfinity;
        float inv = 1f / det;
        var tv = origin - tri.A;
        float u = Vector3.Dot(tv, pv) * inv;
        if (u < 0f || u > 1f) return float.PositiveInfinity;
        var qv = Vector3.Cross(tv, e1);
        float v = Vector3.Dot(dir, qv) * inv;
        if (v < 0f || u + v > 1f) return float.PositiveInfinity;
        float t = Vector3.Dot(e2, qv) * inv;
        return t > 1e-4f ? t : float.PositiveInfinity;
    }

    private const int Fine = CoverageRes * Super;

    /// <summary>One thread's fine-resolution work buffers. A bake used to allocate about 12 MB of
    /// large-object arrays, and across thousands of blocks on every core the collector stalled all
    /// threads (issue #8044); every array here is fully overwritten before it is read.</summary>
    private sealed class BakeScratch
    {
        public readonly float[] Lower = new float[Fine * Fine];
        public readonly float[] Upper = new float[Fine * Fine];
        public readonly int[] ToOpen = new int[Fine * Fine];
        public readonly int[] ToCovered = new int[Fine * Fine];
        public readonly int[] Nearest = new int[Fine * 2];
    }

    [ThreadStatic] private static BakeScratch? t_scratch;

    // Distances are exact up to this many fine pixels and read as this many beyond it. The encoding
    // saturates at SdfBandTexels, and one texel's samples lie within sqrt(2) * (Super - 1) of each other, so
    // a texel with any sample past the reach saturates either way.
    private const int SdfReach = 12;

    /// <summary>Signed distance (in COARSE coverage-texel units) at each coverage texel of a roof layer
    /// (a finite sample is inside): positive inside the footprint (distance to nearest open pixel),
    /// negative outside (distance to nearest covered pixel), or -SdfBandTexels everywhere when the layer
    /// is empty. Euclidean distances on the fine mask, exact within SdfReach, downsampled by averaging each
    /// Super x Super block and dividing by Super (fine pixels -> coarse texels). Texels more than SdfReach
    /// from the footprint's bounds are not measured (issue #8044).</summary>
    private static float[] SignedDistanceTexels(float[] layer, int fine, BakeScratch scratch)
    {
        var outp = new float[CoverageRes * CoverageRes];
        Array.Fill(outp, -SdfBandTexels);
        int minX = fine, maxX = -1, minY = fine, maxY = -1;
        for (int y = 0; y < fine; y++)
        {
            var row = layer.AsSpan(y * fine, fine);
            int first = 0;
            while (first < fine && !float.IsFinite(row[first])) first++;
            if (first == fine) continue;
            int last = fine - 1;
            while (!float.IsFinite(row[last])) last--;
            minX = Math.Min(minX, first);
            maxX = Math.Max(maxX, last);
            minY = Math.Min(minY, y);
            maxY = y;
        }
        if (maxX < 0) return outp;

        // Whole texels around the footprint, wide enough to hold every pixel within reach of it.
        int tx0 = Math.Max(0, minX - SdfReach) / Super, tx1 = Math.Min(fine - 1, maxX + SdfReach) / Super;
        int ty0 = Math.Max(0, minY - SdfReach) / Super, ty1 = Math.Min(fine - 1, maxY + SdfReach) / Super;
        var toOpen = SquaredDistances(layer, fine, seedCovered: false, tx0, tx1, ty0, ty1, scratch.ToOpen, scratch);
        var toCovered = SquaredDistances(layer, fine, seedCovered: true, tx0, tx1, ty0, ty1, scratch.ToCovered, scratch);
        float invCount = 1f / (Super * Super);
        for (int ty = ty0; ty <= ty1; ty++)
            for (int tx = tx0; tx <= tx1; tx++)
            {
                float sum = 0f;
                for (int sy = 0; sy < Super; sy++)
                    for (int sx = 0; sx < Super; sx++)
                    {
                        int i = (ty * Super + sy) * fine + (tx * Super + sx);
                        sum += float.IsFinite(layer[i]) ? MathF.Sqrt(toOpen[i]) : -MathF.Sqrt(toCovered[i]);
                    }
                outp[ty * CoverageRes + tx] = (sum * invCount) / Super;   // fine pixels -> coarse texels
            }
        return outp;
    }

    /// <summary>Squared distance in fine pixels from every sample of a texel range to the nearest seed, at
    /// most SdfReach squared, into result (only that range is written). Seeds are the covered samples or
    /// the open ones. First the distance along each column, then the best of the columns in reach.</summary>
    private static int[] SquaredDistances(float[] layer, int fine, bool seedCovered,
                                          int tx0, int tx1, int ty0, int ty1, int[] result, BakeScratch scratch)
    {
        int x0 = tx0 * Super, width = (tx1 - tx0 + 1) * Super;
        int y0 = ty0 * Super, y1 = ty1 * Super + Super - 1;
        for (int y = y0; y <= y1; y++)
        {
            var row = result.AsSpan(y * fine + x0, width);
            var samples = layer.AsSpan(y * fine + x0, width);
            var above = y > y0 ? result.AsSpan((y - 1) * fine + x0, width) : default;
            for (int x = 0; x < width; x++)
                row[x] = float.IsFinite(samples[x]) == seedCovered ? 0
                    : above.IsEmpty ? SdfReach : Math.Min(SdfReach, above[x] + 1);
        }
        for (int y = y1 - 1; y >= y0; y--)
        {
            var row = result.AsSpan(y * fine + x0, width);
            var below = result.AsSpan((y + 1) * fine + x0, width);
            for (int x = 0; x < width; x++) row[x] = Math.Min(row[x], below[x] + 1);
        }

        var nearest = scratch.Nearest.AsSpan(0, width);
        var column = scratch.Nearest.AsSpan(fine, width);
        for (int y = y0; y <= y1; y++)
        {
            var row = result.AsSpan(y * fine + x0, width);
            for (int x = 0; x < width; x++) column[x] = row[x] * row[x];
            column.CopyTo(nearest);
            for (int step = 1; step < SdfReach && step < width; step++)
            {
                TakeCloser(nearest[step..], column[..^step], step * step);
                TakeCloser(nearest[..^step], column[step..], step * step);
            }
            nearest.CopyTo(row);
        }
        return result;
    }

    /// <summary>Lower each value to the matching one of others plus offset, where that is less.</summary>
    private static void TakeCloser(Span<int> values, ReadOnlySpan<int> others, int offset)
    {
        int i = 0;
        var add = new Vector<int>(offset);
        for (; i <= values.Length - Vector<int>.Count; i += Vector<int>.Count)
            Vector.Min(new Vector<int>(values[i..]), new Vector<int>(others[i..]) + add).CopyTo(values[i..]);
        for (; i < values.Length; i++) values[i] = Math.Min(values[i], others[i] + offset);
    }

    /// <summary>Write the ACCV v3 blob: 14-byte header, 28-byte index (kind 0 uniform / kind 1 zlib),
    /// then the zlib payloads.</summary>
    private static long WriteBlob(string path, SortedDictionary<uint, BakedWord> entries)
    {
        using var f = File.Create(path);
        using var w = new BinaryWriter(f);
        w.Write(new[] { (byte)'A', (byte)'C', (byte)'C', (byte)'V' });
        w.Write((uint)3);
        w.Write((ushort)CoverageRes);
        w.Write((uint)entries.Count);

        long indexPos = f.Position;
        f.SetLength(indexPos + (long)entries.Count * 28);
        f.Position = indexPos + (long)entries.Count * 28;

        var index = new byte[entries.Count * 28];
        int done = 0;
        foreach (var (word, e) in entries)
        {
            int o = done * 28;
            index[o] = (byte)(word & 0xFF);
            index[o + 1] = (byte)((word >> 8) & 0xFF);
            if (e.Payload is not { } payload)
            {
                index[o + 2] = 0;              // kind UNIFORM
                index[o + 4] = e.Ur; index[o + 5] = e.Ug;
                index[o + 6] = e.Ub; index[o + 7] = e.Ua;
            }
            else
            {
                index[o + 2] = 1;              // kind ZLIB
                BitConverter.GetBytes((uint)payload.Length).CopyTo(index, o + 8);
                BitConverter.GetBytes(f.Position).CopyTo(index, o + 12);
                f.Write(payload);
            }
            BitConverter.GetBytes(e.RoofBaseM).CopyTo(index, o + 20);
            BitConverter.GetBytes(e.RoofRangeM).CopyTo(index, o + 24);
            done++;
        }
        long total = f.Position;
        f.Position = indexPos;
        f.Write(index, 0, index.Length);
        return total;
    }

    private static string Sha256File(string path)
    {
        using var sha = System.Security.Cryptography.SHA256.Create();
        using var fs = File.OpenRead(path);
        return Convert.ToHexString(sha.ComputeHash(fs)).ToLowerInvariant();
    }

    private static string Sha1File(string path)
    {
        using var sha = System.Security.Cryptography.SHA1.Create();
        using var fs = File.OpenRead(path);
        return Convert.ToHexString(sha.ComputeHash(fs)).ToLowerInvariant();
    }
}
