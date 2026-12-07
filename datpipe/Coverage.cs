using System.Numerics;
using System.Text.Json;
using Clipper2Lib;
using LibTessDotNet;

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
    private readonly record struct RoofTri(Vector3 A, Vector3 B, Vector3 C);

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

        // Bucket each building block's SeenOutside interior cells (the roof-bearing envcells).
        var envCellsByWord = new Dictionary<uint, List<(uint EnvId, ushort Cs, Vector3 Pos, Quaternion Rot,
            IReadOnlyList<DatCellPortal> Portals)>>();
        var cutoffCache = new Dictionary<uint, uint?>();
        foreach (var key in Dats.Cell!.DirectoryOrderIds)
        {
            var idx = key & 0xFFFF;
            if (idx < 0x0100 || idx > 0xFFFD) continue;
            var word = key >> 16;
            if (!infoWords.Contains(word)) continue;   // only building blocks bear surface roofs
            if (!cutoffCache.TryGetValue(word, out var cutoff)) cutoffCache[word] = cutoff = EnvCells.RealCellCutoff(word);
            if (cutoff != null && idx >= cutoff) continue;   // orphan cell -- never instantiated
            var ec = Dats.Cell!.Get<DatEnvCell>(key);
            if (!ec.SeenOutside) continue;                    // dungeon cell -> hides terrain -> no gate needed
            if (!envCellsByWord.TryGetValue(word, out var list)) envCellsByWord[word] = list = new();
            list.Add((ec.EnvironmentId, ec.CellStructure, ec.Position.Origin, ec.Position.Orientation, ec.CellPortals));
        }

        var envCache = new Dictionary<uint, DatEnvironment?>();

        // Accumulate coverage entries (sorted by word, like the terrain blobs).
        var entries = new SortedDictionary<uint, (byte[] rgba, byte ur, byte ug, byte ub, byte ua,
                                                   bool uniform, float roofBaseM, float roofRangeM)>();
        int roofBlocks = 0, scanned = 0;
        foreach (var word in infoWords)
        {
            if (all && ++scanned % 8192 == 0)
                Console.WriteLine($"  scan: {scanned:N0}/{infoWords.Count:N0} building blocks ({roofBlocks:N0} roofed so far)");

            var terrainZ = EnvCells.BuildHeightSampler(word, heightTable);
            var roofTris = new List<PathD>();
            var roofHeightTris = new List<RoofTri>();

            // EnvCell roofs (inverse of the cutout floor band).
            if (envCellsByWord.TryGetValue(word, out var cells))
                foreach (var cell in cells)
                {
                    var tris = EnvCells.ShapeSurfaceTris(cell.EnvId, cell.Cs, envCache, cell.Portals);
                    AddRoofTris(roofTris, roofHeightTris, tris, cell.Rot, cell.Pos, terrainZ);
                }

            // Building / overhang roofs over open ground (LandblockInfo Buildings + Objects).
            var infoId = (word << 16) | 0xFFFE;
            if (Dats.Cell!.Contains(infoId))
            {
                var info = Dats.Cell!.Get<DatLandblockInfo>(infoId);
                foreach (var b in info.Buildings)
                    AddPlacementRoofTris(roofTris, roofHeightTris, b.ModelId, b.Frame, terrainZ);
                foreach (var s in info.Objects)
                    AddPlacementRoofTris(roofTris, roofHeightTris, s.Id, s.Frame, terrainZ);
            }

            if (roofTris.Count == 0) continue;
            var footprint = TerrainClip.BuildFootprint(roofTris);
            if (footprint.Count == 0) continue;

            var (rgba, uniform, ur, ug, ub, ua, roofBaseM, roofRangeM) = BakeBlock(footprint, roofHeightTris);
            // A footprint that rasterised to NO covered texels (a degenerate sub-texel roof) bakes to a
            // uniform fully-open plane. Emitting it would bind a coverageRes^2 texture identical to no
            // entry -- so skip it: a missing entry already reads as open (R below the material's edge).
            if (uniform && ur < 128) continue;
            entries[word] = (rgba, ur, ug, ub, ua, uniform, roofBaseM, roofRangeM);
            roofBlocks++;
        }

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

    /// <summary>Add the roof triangles of a placed Setup (0x02) or GfxObj (0x01) at a landblock-local Frame.
    /// The Setup parts are posed by Exporter.CanonicalFrames (Resting ?? Default), the same at-rest pose the
    /// mesh exporter bakes, then the whole model is posed by the building placement Frame -- all in AC Z-up
    /// landblock-local metres (no glTF Y-up swap).</summary>
    private static void AddPlacementRoofTris(List<PathD> roofTris, List<RoofTri> heightTris,
                                             uint modelId, DatFrame frame,
                                             Func<float, float, float> terrainZ)
    {
        var hi = (byte)(modelId >> 24);
        if (hi != 0x01 && hi != 0x02) return;                 // 0xFFFFFFFF and other placeholders
        if (Markers.IsMarker(modelId)) return;                // client-hidden markers (see Markers.cs)
        var bq = frame.Orientation;
        var bp = frame.Origin;
        void EmitGfx(DatGfxObj g, (Quaternion rot, Vector3 scale, Vector3 trans)? part)
        {
            var verts = g.VertexArray.Vertices;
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
                    if (MathF.Abs(n.Z) < RoofMinNz) continue;
                    float cx = (a.X + b.X + cc.X) / 3f, cy = (a.Y + b.Y + cc.Y) / 3f, cz = (a.Z + b.Z + cc.Z) / 3f;
                    float dz = cz - terrainZ(cx, cy);
                    if (dz <= RoofMinDzM) continue;
                    roofTris.Add(new PathD { new(a.X, a.Y), new(b.X, b.Y), new(cc.X, cc.Y) });
                    heightTris.Add(new RoofTri(a, b, cc));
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
    }

    /// <summary>Rasterise roof triangles into the two lowest distinct height layers at every sample,
    /// compute an independent signed-distance footprint for each layer, and quantise them to RGBA8.
    /// Returns the interleaved bytes, uniform texel, and the shared height remap.</summary>
    private static (byte[] rgba, bool uniform, byte ur, byte ug, byte ub, byte ua,
                    float roofBaseM, float roofRangeM)
        BakeBlock(PathsD footprint, List<RoofTri> heightTris)
    {
        int fine = CoverageRes * Super;
        _ = footprint; // The caller's union rejects degenerate footprints before this layer bake.
        var (fineLower, fineUpper) = RasterRoofLayers(heightTris, fine);
        var lowerMask = fineLower.Select(float.IsFinite).ToArray();
        var upperMask = fineUpper.Select(float.IsFinite).ToArray();
        var lowerSdf = lowerMask.Any(v => v) ? SignedDistanceTexels(lowerMask, fine)
            : Enumerable.Repeat(-SdfBandTexels, CoverageRes * CoverageRes).ToArray();
        var upperSdf = upperMask.Any(v => v) ? SignedDistanceTexels(upperMask, fine)
            : Enumerable.Repeat(-SdfBandTexels, CoverageRes * CoverageRes).ToArray();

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
        var (rgba, _, _, _, _, _, roofBaseM, roofRangeM) = BakeBlock(new PathsD(), tower);
        var reversed = Enumerable.Reverse(tower).ToList();
        if (!BakeBlock(new PathsD(), reversed).rgba.SequenceEqual(rgba))
            return Fail("layer selection depends on triangle order");
        // Roof sheets within the merge epsilon of each other: every order bakes the same layers.
        var sheets = new[] { Square(8, 25f), Square(8, 25.14f), Square(8, 25.28f) };
        byte[]? firstOrder = null;
        foreach (var order in new[] { new[] { 0, 1, 2 }, new[] { 2, 1, 0 }, new[] { 1, 0, 2 }, new[] { 0, 2, 1 } })
        {
            var stack = Square(6, 10).Concat(order.SelectMany(i => sheets[i])).ToList();
            var baked = BakeBlock(new PathsD(), stack).rgba;
            firstOrder ??= baked;
            if (!baked.SequenceEqual(firstOrder))
                return Fail("near-epsilon roof sheets bake differently by triangle order");
        }
        // A coplanar overlap is one layer.
        var coplanar = BakeBlock(new PathsD(), Square(6, 10).Concat(Square(6, 10.1f)).ToList()).rgba;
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
        Console.WriteLine("coverage-self-test: ok (stacked tower keeps its roof over the deck)");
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
    /// (issue #2443). Intermediate layers add no shelter that the topmost one does not already give.</summary>
    private static (float[] lower, float[] upper) RasterRoofLayers(List<RoofTri> tris, int res)
    {
        var lower = new float[res * res];
        var upper = new float[res * res];
        Array.Fill(lower, float.NaN);
        Array.Fill(upper, float.NaN);
        float scale = res / BlockMeters;
        foreach (var tri in tris)
        {
            float minX = MathF.Min(tri.A.X, MathF.Min(tri.B.X, tri.C.X));
            float maxX = MathF.Max(tri.A.X, MathF.Max(tri.B.X, tri.C.X));
            float minY = MathF.Min(tri.A.Y, MathF.Min(tri.B.Y, tri.C.Y));
            float maxY = MathF.Max(tri.A.Y, MathF.Max(tri.B.Y, tri.C.Y));
            int x0 = Math.Clamp((int)MathF.Floor(minX * scale), 0, res - 1);
            int x1 = Math.Clamp((int)MathF.Ceiling(maxX * scale), 0, res - 1);
            int y0 = Math.Clamp((int)MathF.Floor(minY * scale), 0, res - 1);
            int y1 = Math.Clamp((int)MathF.Ceiling(maxY * scale), 0, res - 1);
            float den = (tri.B.Y - tri.C.Y) * (tri.A.X - tri.C.X) +
                        (tri.C.X - tri.B.X) * (tri.A.Y - tri.C.Y);
            if (MathF.Abs(den) < 1e-8f) continue;
            for (int y = y0; y <= y1; y++)
                for (int x = x0; x <= x1; x++)
                {
                    float px = (x + 0.5f) / scale, py = (y + 0.5f) / scale;
                    float wa = ((tri.B.Y - tri.C.Y) * (px - tri.C.X) +
                                (tri.C.X - tri.B.X) * (py - tri.C.Y)) / den;
                    float wb = ((tri.C.Y - tri.A.Y) * (px - tri.C.X) +
                                (tri.A.X - tri.C.X) * (py - tri.C.Y)) / den;
                    float wc = 1f - wa - wb;
                    if (wa < -1e-5f || wb < -1e-5f || wc < -1e-5f) continue;
                    float z = wa * tri.A.Z + wb * tri.B.Z + wc * tri.C.Z;
                    int idx = y * res + x;
                    // Plain extrema keep the result independent of triangle order.
                    if (!float.IsFinite(lower[idx]) || z < lower[idx]) { lower[idx] = z; }
                    if (!float.IsFinite(upper[idx]) || z > upper[idx]) { upper[idx] = z; }
                }
        }
        // Coplanar overlap is one roof, not two levels.
        for (int i = 0; i < upper.Length; i++)
            if (float.IsFinite(upper[i]) && upper[i] - lower[i] <= LayerMergeEpsilonM)
                upper[i] = float.NaN;
        return (lower, upper);
    }

    /// <summary>Point-in-footprint mask at fine x fine, from LibTess-triangulated footprint scan-converted
    /// per triangle (the footprint is Clipper2-unioned outers+holes; positive-winding tessellation yields
    /// the filled region as triangles, which rasterise without an even-odd test).</summary>
    private static bool[] RasterInside(PathsD footprint, int fine)
    {
        var mask = new bool[fine * fine];
        float s = fine / BlockMeters;   // metres -> fine pixels

        var tess = new Tess();
        int contours = 0;
        foreach (var p in footprint)
        {
            if (p.Count < 3) continue;
            var cv = new ContourVertex[p.Count];
            for (int i = 0; i < p.Count; i++)
                cv[i] = new ContourVertex { Position = new Vec3 { X = (float)p[i].x, Y = (float)p[i].y, Z = 0f } };
            tess.AddContour(cv, ContourOrientation.Original);
            contours++;
        }
        if (contours == 0) return mask;
        tess.Tessellate(WindingRule.Positive, ElementType.Polygons, 3);
        for (int e = 0; e < tess.ElementCount; e++)
        {
            int i0 = tess.Elements[e * 3], i1 = tess.Elements[e * 3 + 1], i2 = tess.Elements[e * 3 + 2];
            if (i0 == Tess.Undef || i1 == Tess.Undef || i2 == Tess.Undef) continue;
            var p0 = tess.Vertices[i0].Position;
            var p1 = tess.Vertices[i1].Position;
            var p2 = tess.Vertices[i2].Position;
            RasterTri(mask, fine, p0.X * s, p0.Y * s, p1.X * s, p1.Y * s, p2.X * s, p2.Y * s);
        }
        return mask;
    }

    /// <summary>Fill one triangle (fine-pixel coords) into the mask via half-plane tests over its bbox.</summary>
    private static void RasterTri(bool[] mask, int fine, float ax, float ay, float bx, float by, float cx, float cy)
    {
        int minX = Math.Max(0, (int)MathF.Floor(Math.Min(ax, Math.Min(bx, cx))));
        int maxX = Math.Min(fine - 1, (int)MathF.Ceiling(Math.Max(ax, Math.Max(bx, cx))));
        int minY = Math.Max(0, (int)MathF.Floor(Math.Min(ay, Math.Min(by, cy))));
        int maxY = Math.Min(fine - 1, (int)MathF.Ceiling(Math.Max(ay, Math.Max(by, cy))));
        float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (MathF.Abs(area) < 1e-9f) return;
        float inv = 1f / area;
        for (int y = minY; y <= maxY; y++)
        {
            float py = y + 0.5f;
            for (int x = minX; x <= maxX; x++)
            {
                float px = x + 0.5f;
                float w0 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) * inv;
                float w1 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) * inv;
                float w2 = 1f - w0 - w1;
                if (w0 >= 0f && w1 >= 0f && w2 >= 0f) mask[y * fine + x] = true;
            }
        }
    }

    /// <summary>Signed distance (in COARSE coverage-texel units) at each coverage texel: positive inside the
    /// footprint (distance to nearest open pixel), negative outside (distance to nearest covered pixel). Two
    /// exact Euclidean distance transforms on the fine mask, downsampled by averaging each Super x Super
    /// block and dividing by Super (fine pixels -> coarse texels).</summary>
    private static float[] SignedDistanceTexels(bool[] inside, int fine)
    {
        var distOut = Edt(inside, fine, seedWhenInside: false);  // distance to nearest OPEN pixel
        var distIn = Edt(inside, fine, seedWhenInside: true);    // distance to nearest COVERED pixel
        var signedFine = new float[fine * fine];
        for (int i = 0; i < signedFine.Length; i++)
            signedFine[i] = inside[i] ? MathF.Sqrt(distOut[i]) : -MathF.Sqrt(distIn[i]);

        var outp = new float[CoverageRes * CoverageRes];
        float invCount = 1f / (Super * Super);
        for (int ty = 0; ty < CoverageRes; ty++)
            for (int tx = 0; tx < CoverageRes; tx++)
            {
                float sum = 0f;
                for (int sy = 0; sy < Super; sy++)
                    for (int sx = 0; sx < Super; sx++)
                        sum += signedFine[(ty * Super + sy) * fine + (tx * Super + sx)];
                outp[ty * CoverageRes + tx] = (sum * invCount) / Super;   // fine pixels -> coarse texels
            }
        return outp;
    }

    /// <summary>Exact squared Euclidean distance transform (Felzenszwalb-Huttenlocher). Seeds (distance 0)
    /// are the pixels where inside == seedWhenInside; every other pixel gets the squared distance to the
    /// nearest seed, in fine-pixel units. Returns squared distances.</summary>
    private static float[] Edt(bool[] inside, int fine, bool seedWhenInside)
    {
        const float INF = 1e20f;
        var f = new float[fine * fine];
        for (int i = 0; i < f.Length; i++) f[i] = (inside[i] == seedWhenInside) ? 0f : INF;

        // Transform along columns, then rows (1D lower-envelope DT on each).
        var col = new float[fine];
        for (int x = 0; x < fine; x++)
        {
            for (int y = 0; y < fine; y++) col[y] = f[y * fine + x];
            var dt = Dt1D(col, fine);
            for (int y = 0; y < fine; y++) f[y * fine + x] = dt[y];
        }
        var row = new float[fine];
        for (int y = 0; y < fine; y++)
        {
            for (int x = 0; x < fine; x++) row[x] = f[y * fine + x];
            var dt = Dt1D(row, fine);
            for (int x = 0; x < fine; x++) f[y * fine + x] = dt[x];
        }
        return f;
    }

    /// <summary>1D squared distance transform of a sampled function (Felzenszwalb-Huttenlocher).</summary>
    private static float[] Dt1D(float[] func, int n)
    {
        var d = new float[n];
        var v = new int[n];
        var z = new float[n + 1];
        int k = 0;
        v[0] = 0; z[0] = -1e20f; z[1] = 1e20f;
        for (int q = 1; q < n; q++)
        {
            float s = ((func[q] + q * q) - (func[v[k]] + v[k] * v[k])) / (2f * q - 2f * v[k]);
            while (s <= z[k])
            {
                k--;
                s = ((func[q] + q * q) - (func[v[k]] + v[k] * v[k])) / (2f * q - 2f * v[k]);
            }
            k++;
            v[k] = q; z[k] = s; z[k + 1] = 1e20f;
        }
        k = 0;
        for (int q = 0; q < n; q++)
        {
            while (z[k + 1] < q) k++;
            float dx = q - v[k];
            d[q] = dx * dx + func[v[k]];
        }
        return d;
    }

    /// <summary>Write the ACCV v3 blob: 14-byte header, 28-byte index (kind 0 uniform / kind 1 zlib),
    /// then the zlib payloads.</summary>
    private static long WriteBlob(string path,
        SortedDictionary<uint, (byte[] rgba, byte ur, byte ug, byte ub, byte ua, bool uniform,
                                float roofBaseM, float roofRangeM)> entries)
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
            if (e.uniform)
            {
                index[o + 2] = 0;              // kind UNIFORM
                index[o + 4] = e.ur; index[o + 5] = e.ug;
                index[o + 6] = e.ub; index[o + 7] = e.ua;
            }
            else
            {
                long offset = f.Position;
                using (var z = new System.IO.Compression.ZLibStream(
                           f, System.IO.Compression.CompressionLevel.Optimal, leaveOpen: true))
                    z.Write(e.rgba, 0, e.rgba.Length);
                uint compLen = (uint)(f.Position - offset);
                index[o + 2] = 1;              // kind ZLIB
                BitConverter.GetBytes(compLen).CopyTo(index, o + 8);
                BitConverter.GetBytes(offset).CopyTo(index, o + 12);
            }
            BitConverter.GetBytes(e.roofBaseM).CopyTo(index, o + 20);
            BitConverter.GetBytes(e.roofRangeM).CopyTo(index, o + 24);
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
