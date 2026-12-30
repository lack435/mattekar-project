using System.Collections.Concurrent;
using System.Drawing;
using System.Drawing.Imaging;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Bakes AC landblock ground textures, replicating the client's terrain texture merge.
///
/// The per-cell layer selection follows the client: CLandBlockStruct::GetCellRotation (0x532EB0) packs the
/// cell's corner terrain types and road bits into a surface code, and TexMerge::FillTempTexBuffer (0x504EB0)
/// turns it into a base terrain texture plus up to three terrain overlays and two road overlays, each drawn
/// through an alpha map (TexMerge::GetTerrain 0x504820, FindTerrainAlpha 0x504160, FindRoadAlpha 0x504060)
/// turned by a quarter-turn rotation. Coverage is 1 - alpha (ImgTex::MergeTexture 0x53F5D0).
///
/// The runtime path bakes control maps (layer types and blend weights) from that selection; the older
/// debug path blends colour with the client's merge arithmetic. Each of the 8x8 cells is CellTex x CellTex
/// in a (8*CellTex)^2 landblock image; the landblock mesh UVs run 0..1 across the block.
/// </summary>
internal sealed class TerrainBaker
{
    public const int CellDim = 8;        // cells per landblock side
    public const int VertexDim = 9;      // vertices per side
    public int CellTex { get; }          // baked pixels per cell side (8*CellTex = landblock texture size)
    public int Size => CellDim * CellTex;

    private readonly DatTexMerge _tm;
    private readonly bool _strictAlpha;
    // TexGID -> decoded pixels. Base/overlay: RGB (3 bytes/px). Alpha: 1 byte/px mask.
    private readonly Dictionary<uint, (byte[]? px, int w, int h)> _rgbCache = new();
    private readonly ConcurrentDictionary<uint, (byte[]? a, int w, int h)> _alphaCache = new();
    // Surface code and pixels per side -> a cell's control texels (idx RG and wt RG per texel). A cell's
    // texels follow from its surface code alone, and the world repeats a few thousand codes (issue #8044).
    private readonly ConcurrentDictionary<(uint Pcode, int CellPx), byte[]> _controlCells = new();
    private const long ControlCellBudgetBytes = 64L << 20;   // past it, a world of rarer codes bakes them each time
    private long _controlCellBytes;

    public TerrainBaker(int cellTex = 64, bool strictAlpha = false)
    {
        CellTex = cellTex;
        _strictAlpha = strictAlpha;
        _tm = Dats.Portal.Get<DatRegion>(0x13000000).TexMerge;
    }

    /// <summary>Bake landblock 0xXXYY's fully-blended ground texture to a PNG (the older "baked" path,
    /// retained for debugging / the bake-landblock command). Returns the file path.</summary>
    public string Bake(uint lbWord, string outPath)
    {
        var fileId = (lbWord << 16) | 0xFFFF;
        var cell = Dats.Cell!.Get<DatLandblock>(fileId);

        var img = new byte[Size * Size * 4]; // RGBA, row-major
        for (var cx = 0; cx < CellDim; cx++)
            for (var cy = 0; cy < CellDim; cy++)
            {
                var pcode = BuildPcode(cell, cx, cy);
                var cellRgba = BlendCell(pcode);            // CellTex^2 RGBA
                Blit(img, cellRgba, cx * CellTex, cy * CellTex);
            }

        SavePng(img, Size, Size, outPath);
        return outPath;
    }

    public const int RoadType = 0x20;

    /// <summary>Debug: report road presence for a landblock -- raw road bits in Terrain[], per-cell
    /// road overlays selected, and the min/max road-alpha sampled. Used to chase "roads missing".</summary>
    public void RoadDebug(uint lbWord)
    {
        var cell = Dats.Cell!.Get<DatLandblock>((lbWord << 16) | 0xFFFF);
        int roadVerts = 0;
        for (var i = 0; i < VertexDim * VertexDim; i++)
            if ((cell.Terrain[i] & 0x3) != 0) roadVerts++;
        Console.WriteLine($"0x{lbWord:X4}: {roadVerts}/81 vertices have road bits; RoadMaps={_tm.RoadMaps.Count}");

        int cellsWithRoadOverlay = 0;
        for (var cx = 0; cx < CellDim; cx++)
            for (var cy = 0; cy < CellDim; cy++)
            {
                var pcode = BuildPcode(cell, cx, cy);
                var m = BuildMerge(pcode);
                int roadOv = m.Overlays.Count(o => o.IsRoad);
                if (roadOv > 0)
                {
                    cellsWithRoadOverlay++;
                    if (cellsWithRoadOverlay <= 4)
                    {
                        var ro = m.Overlays.First(o => o.IsRoad);
                        var al = LoadAlpha(ro.AlphaGID);
                        double mn = 1, mx = 0;
                        if (al.a != null)
                            foreach (var b in al.a) { double d = b / 255.0; mn = Math.Min(mn, d); mx = Math.Max(mx, d); }
                        Console.WriteLine($"  cell({cx},{cy}) pcode=0x{pcode:X8} roadOverlays={roadOv} " +
                                          $"alphaGID=0x{ro.AlphaGID:X8} rawAlpha=[{mn:0.##}..{mx:0.##}] (loaded={al.a != null})");
                    }
                }
            }
        Console.WriteLine($"0x{lbWord:X4}: {cellsWithRoadOverlay}/64 cells got a road overlay");
    }

    /// <summary>The terrain types whose base texture exists (sorted), so UE can build a fixed-index
    /// texture set. Index == TerrainType value (0..0x20); road is 0x20.</summary>
    public IEnumerable<uint> TerrainTypes()
    {
        foreach (var d in _tm.TerrainDesc)
            if (d.TerrainTex.TexGid != 0) yield return d.TerrainType;
    }

    /// <summary>Debug: list every terrain type's base texture id, dimensions, and TexTiling (repeats
    /// per 24m cell in the client renderer) -- the ground truth for the UE material's TileScale.</summary>
    public void DumpTypeTiling()
    {
        foreach (var d in _tm.TerrainDesc)
        {
            if (d.TerrainTex.TexGid == 0) continue;
            var rgb = LoadRgb(d.TerrainTex.TexGid);
            Console.WriteLine($"type 0x{d.TerrainType:X2}: tex 0x{d.TerrainTex.TexGid:X8} " +
                              $"{rgb.w}x{rgb.h} tiling={d.TerrainTex.TexTiling} (repeats/cell, cell=24m)");
        }
    }

    /// <summary>Export each terrain type's base ground texture to dir/terrain_0xNN.png (NN = type).
    /// Shared across all landblocks; the UE splat material tiles these at render resolution.</summary>
    public void ExportTypeTextures(string dir)
    {
        Directory.CreateDirectory(dir);
        foreach (var d in _tm.TerrainDesc)
        {
            if (d.TerrainTex.TexGid == 0) continue;
            var rgb = LoadRgb(d.TerrainTex.TexGid);
            if (rgb.px == null) continue;
            SaveRgbPng(rgb.px, rgb.w, rgb.h, Path.Combine(dir, $"terrain_0x{d.TerrainType:X2}.png"));
        }
    }

    public const int BlockRes = 256;     // control-map texels per landblock side (32 per cell ~= 0.75m/texel,
                                         // so the bilinear weight ramps smoothly instead of in ~1.5m steps)

    /// <summary>Bake ONE continuous CONTROL texture pair covering a whole region of landblocks, so the
    /// terrain samples it by WORLD position with no per-block edges (former block boundaries become
    /// ordinary internal cell boundaries -- no seams). Blocks are laid out (LbX-minX) across, (LbY-minY)
    /// down, BlockRes texels each; gaps (ocean) stay water. Two maps:
    ///   idx (point-sampled): R = base terrain type, G = strongest overlay type (slice indices into the
    ///       shared Texture2DArray).
    ///   wt  (bilinear): R = base->overlay blend (total overlay coverage), G = road coverage.</summary>
    public void BakeRegionControl(IEnumerable<(int x, int y)> blocks, int minX, int minY, int nx, int ny,
        string idxPath, string wtPath)
    {
        int bigW = nx * BlockRes, bigH = ny * BlockRes;
        var idx = new byte[bigW * bigH * 4];
        var wt = new byte[bigW * bigH * 4];
        for (var i = 0; i < bigW * bigH; i++)
        {
            idx[i * 4 + 0] = (byte)WaterType; idx[i * 4 + 1] = (byte)WaterType; idx[i * 4 + 3] = 255; // ocean = water
            wt[i * 4 + 3] = 255;
        }
        const int cellPx = BlockRes / CellDim;
        foreach (var (bx, by) in blocks)
        {
            var word = (uint)((bx << 8) | by);
            var cell = Dats.Cell!.Get<DatLandblock>((word << 16) | 0xFFFF);
            int ox = (bx - minX) * BlockRes, oy = (by - minY) * BlockRes;
            for (var cx = 0; cx < CellDim; cx++)
                for (var cy = 0; cy < CellDim; cy++)
                    ControlCellIndexed(BuildMerge(BuildPcode(cell, cx, cy)), idx, wt, bigW, ox, oy, cellPx, cx, cy);
        }
        SavePng(idx, bigW, bigH, idxPath);
        SavePng(wt, bigW, bigH, wtPath);
    }

    public const int WaterType = 0x10;

    /// <summary>Bake ONE landblock's control pair into byte[] (RGBA, row-major), at `res` texels per side
    /// (must be a multiple of CellDim=8). Same per-cell logic as BakeRegionControl, single block at
    /// origin -- used by the full-world terrain export (ADR 0003 P1) to ship per-landblock control the UE
    /// runtime uploads on stream-in (reusing M_AcTerrainSplat). idx is point-sampled (exact type bytes),
    /// wt bilinear (smooth blend/road); res only affects road/blend edge smoothness, not type fidelity.
    /// Safe to call from several threads at once.</summary>
    public (byte[] idx, byte[] wt) BakeBlockControl(uint word, int res)
    {
        // Bound res: <=0 would pass the %CellDim check (0%8==0) and write a structurally-valid but
        // useless blob; >1024 risks huge per-block allocs and overflows the u16 controlRes header field.
        if (res <= 0 || res > 1024 || res % CellDim != 0)
            throw new ArgumentException($"control res {res} must be a multiple of {CellDim} in (0, 1024]");
        int cellPx = res / CellDim;
        var idx = new byte[res * res * 4];
        var wt = new byte[res * res * 4];
        for (var i = 0; i < res * res; i++)
        {
            idx[i * 4 + 0] = (byte)WaterType; idx[i * 4 + 1] = (byte)WaterType; idx[i * 4 + 3] = 255; // ocean = water
            wt[i * 4 + 3] = 255;
        }
        var cell = Dats.Cell!.Get<DatLandblock>((word << 16) | 0xFFFF);
        for (var cx = 0; cx < CellDim; cx++)
            for (var cy = 0; cy < CellDim; cy++)
            {
                var texels = ControlCell(BuildPcode(cell, cx, cy), cellPx);
                for (int py = 0, source = 0; py < cellPx; py++)
                {
                    var target = ((cy * cellPx + py) * res + cx * cellPx) * 4;
                    for (var px = 0; px < cellPx; px++, source += 4, target += 4)
                    {
                        idx[target] = texels[source];
                        idx[target + 1] = texels[source + 1];
                        wt[target] = texels[source + 2];
                        wt[target + 1] = texels[source + 3];
                    }
                }
            }
        return (idx, wt);
    }

    private byte[] ControlCell(uint pcode, int cellPx)
    {
        if (_controlCells.TryGetValue((pcode, cellPx), out var known)) return known;
        var texels = BakeControlCell(pcode, cellPx);
        if (Interlocked.Read(ref _controlCellBytes) < ControlCellBudgetBytes
            && _controlCells.TryAdd((pcode, cellPx), texels))
            Interlocked.Add(ref _controlCellBytes, texels.Length);
        return texels;
    }

    private byte[] BakeControlCell(uint pcode, int cellPx)
    {
        var idx = new byte[cellPx * cellPx * 4];
        var wt = new byte[idx.Length];
        ControlCellIndexed(BuildMerge(pcode), idx, wt, cellPx, 0, 0, cellPx, 0, 0);
        var texels = new byte[idx.Length];
        for (var i = 0; i < texels.Length; i += 4)
        {
            texels[i] = idx[i];
            texels[i + 1] = idx[i + 1];
            texels[i + 2] = wt[i];
            texels[i + 3] = wt[i + 1];
        }
        return texels;
    }

    // Write one cell's per-texel (type indices, blend weights) into the two big control images at the
    // block's pixel origin (ox,oy); stride is the big image width.
    private void ControlCellIndexed(CellMerge m, byte[] idx, byte[] wt, int stride, int ox, int oy, int cellPx, int cx, int cy)
    {
        int baseType = BaseTypeOf(m);
        bool baseIsRoad = baseType == RoadType;
        var typeOverlays = m.Overlays.Where(o => !o.IsRoad)
            .Select(o => (alpha: LoadAlpha(o.AlphaGID), rot: o.Rotation, type: TypeOf(m, o)))
            .Where(o => o.alpha.a != null).ToList();
        var roadOverlays = m.Overlays.Where(o => o.IsRoad)
            .Select(o => (alpha: LoadAlpha(o.AlphaGID), rot: o.Rotation))
            .Where(o => o.alpha.a != null).ToList();

        // Per-texel "top 2 types": accumulate every type's weight (base + overlays, over-composite),
        // then store the two strongest (idx.R, idx.G) and the blend between them (wt.R). The two indices
        // are point-sampled and the blend is bilinear; where which-type-is-strongest flips the two are
        // equal-weighted, so swapping them is invisible -- no smearing of the wrong type across cell
        // boundaries (the bug with a per-cell base + per-texel overlay), and no arcs.
        Span<int> tBuf = stackalloc int[8];
        Span<double> wBuf = stackalloc double[8];
        for (var py = 0; py < cellPx; py++)
            for (var px = 0; px < cellPx; px++)
            {
                double u = (px + 0.5) / cellPx, v = (py + 0.5) / cellPx;
                int n = 1; tBuf[0] = baseType; wBuf[0] = 1.0;
                foreach (var o in typeOverlays)
                {
                    double c = 1.0 - SampleAlpha(o.alpha, u, v, o.rot); // overlay coverage
                    if (c <= 0.0) continue;
                    for (var i = 0; i < n; i++) wBuf[i] *= (1.0 - c); // existing types recede
                    int fi = -1;
                    for (var i = 0; i < n; i++) if (tBuf[i] == o.type) { fi = i; break; }
                    if (fi < 0 && n < tBuf.Length) { tBuf[n] = o.type; wBuf[n] = 0.0; fi = n++; }
                    if (fi >= 0) wBuf[fi] += c;
                }
                int t0 = baseType, t1 = baseType; double w0 = -1.0, w1 = -1.0;
                for (var i = 0; i < n; i++)
                {
                    double w = wBuf[i];
                    if (w > w0) { t1 = t0; w1 = w0; t0 = tBuf[i]; w0 = w; }
                    else if (w > w1) { t1 = tBuf[i]; w1 = w; }
                }
                if (w1 < 0) w1 = 0;
                double blend = (w0 + w1) > 0 ? w1 / (w0 + w1) : 0.0;
                double road = baseIsRoad ? 1.0 : 0.0;
                foreach (var o in roadOverlays) road = 1.0 - (1.0 - road) * SampleAlpha(o.alpha, u, v, o.rot);

                int gx = ox + cx * cellPx + px, gy = oy + cy * cellPx + py;
                var di = (gy * stride + gx) * 4;
                idx[di + 0] = (byte)t0; idx[di + 1] = (byte)t1; idx[di + 2] = 0; idx[di + 3] = 255;
                wt[di + 0] = ToByte(blend); wt[di + 1] = ToByte(road); wt[di + 2] = 0; wt[di + 3] = 255;
            }
    }

    private int BaseTypeOf(CellMerge m) => m.BaseType;
    private int TypeOf(CellMerge m, Overlay o) => o.Type;

    // ---- the cell's surface code (CLandBlockStruct::GetCellRotation 0x532EB0) ----
    // Terrain[] is column-major: index = VertexDim*x + y. Each entry: bits 0-1 road, bits 2-6 type.

    /// <summary>The land cell's surface code, as GetCellRotation builds it for rotation 0 (the texture-merge
    /// key): road bits at 26, 24, 22 and 20, terrain types at 15, 10, 5 and 0, in SW, SE, NE, NW order.
    /// Bits 28 and up carry the texture size divisor.</summary>
    private static uint BuildPcode(DatLandblock cell, int x, int y, int step = 1)
    {
        uint Corner(int cornerX, int cornerY) => cell.Terrain[VertexDim * cornerX + cornerY];
        static uint Type(uint terrain) => (terrain >> 2) & 0x1F;
        uint southWest = Corner(x, y), southEast = Corner(x + step, y);
        uint northEast = Corner(x + step, y + step), northWest = Corner(x, y + step);
        uint roads = ((southWest & 3) << 6) | ((southEast & 3) << 4) | ((northEast & 3) << 2) | (northWest & 3);
        uint divisor = step == 1 ? 1u : 4u;
        return (divisor << 28) | (roads << 20) | (Type(southWest) << 15) | (Type(southEast) << 10)
            | (Type(northEast) << 5) | Type(northWest);
    }

    // ---- the cell's texture merge (TexMerge::FillTempTexBuffer 0x504EB0) ----

    /// <summary>One merged layer: a terrain texture drawn through an alpha map turned by Rotation quarter turns.
    /// Type is the layer's terrain type (RoadType for a road layer).</summary>
    private sealed class Overlay
    {
        public uint TexGid;
        public uint Tiling;
        public uint AlphaGID;
        public int Rotation;
        public int Type;
        public bool IsRoad;
    }

    /// <summary>The base texture of a cell and the layers merged over it, in merge order.</summary>
    private sealed class CellMerge
    {
        public int BaseType;
        public uint BaseTexGID;
        public uint BaseTiling;
        public List<Overlay> Overlays = new();
    }

    /// <summary>TexMerge::GetTerrainTex (0x5043A0): the first terrain description of the type, else the first
    /// description; null when there are none.</summary>
    private DatTerrainDesc? TerrainDescOf(uint type)
    {
        foreach (DatTerrainDesc desc in _tm.TerrainDesc)
            if (desc.TerrainType == type) return desc;
        return _tm.TerrainDesc.Count > 0 ? _tm.TerrainDesc[0] : null;
    }

    /// <summary>The layers of a surface code as FillTempTexBuffer composes them: the base terrain texture (the
    /// road texture when all four corners are road), then, unless the whole cell is road, the terrain overlays
    /// of GetTerrain with their alpha maps, then up to two road overlays.</summary>
    private CellMerge BuildMerge(uint pcode, bool retail = false)
    {
        var merge = new CellMerge();
        var terrainLayers = new List<(uint Code, uint Type)>(3);
        uint baseType = SelectTerrain(pcode, terrainLayers);
        bool allRoad = RoadCodes(pcode, out uint firstRoad, out uint secondRoad);
        DatTerrainDesc? road = TerrainDescOf(RoadType);
        if (allRoad && road != null)
        {
            baseType = RoadType;
        }
        DatTerrainDesc? baseDesc = baseType == RoadType ? road : TerrainDescOf(baseType);
        merge.BaseType = (int)baseType;
        merge.BaseTexGID = baseDesc?.TerrainTex.TexGid ?? 0;
        merge.BaseTiling = baseDesc?.TerrainTex.TexTiling ?? 1;
        if (allRoad) return merge;

        foreach (var (code, type) in terrainLayers)
        {
            // FindTerrainAlpha failing fails the client's whole fill; keep the base alone.
            if (!FindTerrainAlpha(code, out uint alpha, out int rotation, retail ? pcode : null))
            {
                if (retail) throw new InvalidDataException($"No terrain mask for surface 0x{pcode:X8}, code {code}");
                merge.Overlays.Clear();
                return merge;
            }
            DatTerrainDesc? desc = TerrainDescOf(type);
            merge.Overlays.Add(new Overlay
            {
                TexGid = desc?.TerrainTex.TexGid ?? 0,
                Tiling = desc?.TerrainTex.TexTiling ?? 1,
                AlphaGID = alpha,
                Rotation = rotation,
                Type = (int)type,
            });
        }
        if (road == null) return merge;
        foreach (uint code in new[] { firstRoad, secondRoad })
        {
            if (code == 0) break;
            if (!FindRoadAlpha(code, pcode, out uint alpha, out int rotation)) continue;
            merge.Overlays.Add(new Overlay
            {
                TexGid = road.TerrainTex.TexGid,
                Tiling = road.TerrainTex.TexTiling,
                AlphaGID = alpha,
                Rotation = rotation,
                Type = RoadType,
                IsRoad = true,
            });
        }
        return merge;
    }

    /// <summary>TexMerge::GetTerrain (0x504820): the base terrain type of a surface code, and the overlays
    /// (corner code, terrain type) merged over it. Corner codes are 1 = SW, 2 = SE, 4 = NE, 8 = NW. With four
    /// distinct types the SW type is the base and the other three each overlay their own corner. Otherwise
    /// the first type found at two corners is the base; the first other corner starts an overlay, which the
    /// next corner extends when it has the same type and follows it directly, and any other corner gets a
    /// second overlay of its own.</summary>
    private static uint SelectTerrain(uint pcode, List<(uint Code, uint Type)> layers)
    {
        Span<uint> corner = stackalloc uint[4]
        {
            (pcode >> 15) & 0x1F, (pcode >> 10) & 0x1F, (pcode >> 5) & 0x1F, pcode & 0x1F,
        };
        int repeated = -1;
        for (int first = 0; first < 3 && repeated < 0; first++)
            for (int second = first + 1; second < 4; second++)
                if (corner[first] == corner[second])
                {
                    repeated = first;
                    break;
                }
        if (repeated < 0)
        {
            layers.Add((2, corner[1]));
            layers.Add((4, corner[2]));
            layers.Add((8, corner[3]));
            return corner[0];
        }

        uint baseType = corner[repeated];
        uint openCode = 0, openType = 0;
        for (int index = 0; index < 4; index++)
        {
            uint type = corner[index];
            if (type == baseType) continue;
            uint code = 1u << index;
            if (openCode == 0)
            {
                openCode = code;
                openType = type;
                continue;
            }
            if (type == openType && openCode == code >> 1)
            {
                layers.Add((openCode + code, openType));
                return baseType;
            }
            layers.Add((openCode, openType));
            layers.Add((code, type));
            return baseType;
        }
        if (openCode != 0) layers.Add((openCode, openType));
        return baseType;
    }

    /// <summary>The road codes of a surface code (TexMerge's road classifier at 0x503E50). The road corners form
    /// a mask (1 = SW, 2 = SE, 4 = NE, 8 = NW); all four is an all-road cell (true, no codes); three corners
    /// split into two two-corner codes; any other mask is its own code.</summary>
    private static bool RoadCodes(uint pcode, out uint first, out uint second)
    {
        uint mask = ((pcode & 0x0C000000) != 0 ? 1u : 0) | ((pcode & 0x03000000) != 0 ? 2u : 0)
                    | ((pcode & 0x00C00000) != 0 ? 4u : 0) | ((pcode & 0x00300000) != 0 ? 8u : 0);
        (first, second) = mask switch
        {
            7 => (3u, 6u),
            11 => (9u, 3u),
            13 => (9u, 12u),
            14 => (6u, 12u),
            15 => (0u, 0u),
            _ => (mask, 0u),
        };
        return mask == 15;
    }

    /// <summary>The surface code's draw for a map index: a 32-bit wrapping hash of the code mapped to [0,1)
    /// (exact 2^-32, in the client's 53-bit x87 precision), scaled by the map count and floored.</summary>
    private static uint MapIndex(uint pcode, double count)
    {
        uint hash = unchecked(pcode * 0x523AA99Eu - 0x51C9E74Au);
        return unchecked((uint)(long)Math.Floor(hash * (1.0 / 4294967296.0) * count));
    }

    /// <summary>Turn a corner code one quarter (TexMerge's rotation step): each corner moves to the next of
    /// SW, SE, NE, NW.</summary>
    private static uint RotateCode(uint code)
    {
        code *= 2;
        return code > 0xF ? code - 0xF : code;
    }

    /// <summary>TexMerge::FindTerrainAlpha (0x504160): the corner map (single-corner codes) or side map for the
    /// code, and the quarter turns that bring the map's own code to the wanted one; false when none does.
    /// The local Original View bake uses the client's MapIndex over the float-rounded list count
    /// (index zero when the draw reaches the count). The published terrain bake retains its first-map pick.</summary>
    private bool FindTerrainAlpha(uint code, out uint alphaGid, out int rotation, uint? retailSurfaceCode = null)
    {
        alphaGid = 0;
        rotation = 0;
        bool corner = code is 1 or 2 or 4 or 8;
        IReadOnlyList<DatAlphaMap> maps = corner ? _tm.CornerTerrainMaps : _tm.SideTerrainMaps;
        if (maps.Count == 0) return false;
        uint index = retailSurfaceCode is uint surfaceCode ? MapIndex(surfaceCode, (float)maps.Count) : 0;
        DatAlphaMap map = maps[index < maps.Count ? (int)index : 0];
        uint mapCode = map.Code;
        while (mapCode != code)
        {
            mapCode = RotateCode(mapCode);
            if (++rotation > 3) return false;
        }
        alphaGid = map.TexGid;
        return true;
    }

    /// <summary>TexMerge::FindRoadAlpha (0x504060): from the drawn start, the first road map (modulo the count)
    /// whose code reaches the wanted one within four quarter turns, and those turns.</summary>
    private bool FindRoadAlpha(uint code, uint pcode, out uint alphaGid, out int rotation)
    {
        alphaGid = 0;
        rotation = 0;
        IReadOnlyList<DatAlphaMap> maps = _tm.RoadMaps;
        uint count = (uint)maps.Count;
        uint start = MapIndex(pcode, count);
        for (uint step = 0; step < count; step++)
        {
            DatAlphaMap map = maps[(int)((step + start) % count)];
            uint mapCode = map.Code;
            for (int turns = 0; turns < 4; turns++)
            {
                if (mapCode == code)
                {
                    alphaGid = map.TexGid;
                    rotation = turns;
                    return true;
                }
                mapCode = RotateCode(mapCode);
            }
        }
        return false;
    }

    /// <summary>DAT-free checks of the merge selection: GetTerrain's layering for each corner pattern, the road
    /// classifier and the quarter-turn code rotation.</summary>
    internal static int MergeSelfTest()
    {
        int failures = 0;
        void Expect(string name, bool condition)
        {
            if (condition) return;
            Console.Error.WriteLine($"terrain merge self-test: {name}");
            failures++;
        }
        static uint Code(uint southWest, uint southEast, uint northEast, uint northWest) =>
            (southWest << 15) | (southEast << 10) | (northEast << 5) | northWest;
        string Layers(uint pcode)
        {
            var layers = new List<(uint Code, uint Type)>();
            uint baseType = SelectTerrain(pcode, layers);
            return $"{baseType}:" + string.Join(",", layers.Select(layer => $"{layer.Code}/{layer.Type}"));
        }

        Expect("four types: SW base, the others overlay their own corners", Layers(Code(1, 2, 3, 4)) == "1:2/2,4/3,8/4");
        Expect("one type everywhere: no overlay", Layers(Code(5, 5, 5, 5)) == "5:");
        Expect("one odd corner: a corner overlay", Layers(Code(6, 5, 5, 5)) == "5:1/6");
        Expect("north pair: one side overlay", Layers(Code(1, 1, 2, 2)) == "1:12/2");
        Expect("east pair: one side overlay", Layers(Code(1, 2, 2, 1)) == "1:6/2");
        Expect("diagonal pair: two corner overlays", Layers(Code(1, 2, 1, 2)) == "1:2/2,8/2");
        Expect("two odd corners: two overlays", Layers(Code(1, 1, 2, 3)) == "1:4/2,8/3");

        static uint Roads(uint southWest, uint southEast, uint northEast, uint northWest) =>
            (southWest << 26) | (southEast << 24) | (northEast << 22) | (northWest << 20);
        Expect("no road", !RoadCodes(0, out uint first, out uint second) && first == 0 && second == 0);
        Expect("one road corner", !RoadCodes(Roads(0, 0, 1, 0), out first, out second) && first == 4 && second == 0);
        Expect("three road corners split in two", !RoadCodes(Roads(1, 1, 1, 0), out first, out second)
            && first == 3 && second == 6);
        Expect("all road", RoadCodes(Roads(1, 2, 3, 1), out first, out second) && first == 0 && second == 0);

        Expect("a quarter turn moves NW to SW", RotateCode(8) == 1);
        Expect("a quarter turn moves a south side east", RotateCode(3) == 6);
        Expect("diagonal road is a single mask", !RoadCodes(Roads(1, 0, 1, 0), out first, out second)
            && first == 5 && second == 0);
        Expect("mask zero takes overlay", MergeChannel(200, 20, 0) == 200);
        Expect("mask 255 keeps the prior byte", MergeChannel(200, 20, 255) == 20);
        Expect("alpha correction starts above 128", MergeChannel(0, 255, 128) == 127
            && MergeChannel(0, 255, 129) == 129);
        if (failures == 0) Console.WriteLine("terrain merge self-test passed: layering, roads, rotation, byte mix");
        return failures == 0 ? 0 : 1;
    }

    // ---- sampling the merge (ImgTex::MergeTexture 0x53F5D0 onto the cell's UVs) ----
    // The merged texture covers the cell with u along +x and v = 1 - y (row 0 is the north edge;
    // CLandBlockStruct::ConstructUVs 0x5336E0 with the corner UVs CLandBlock::init sets). MergeTexture reads
    // the alpha map turned by the overlay's rotation: rotation r puts a map texel at the corner r quarter
    // turns on (SW -> SE -> NE -> NW), matching the code rotation.

    /// <summary>The alpha map texel position (column fraction, row fraction) for cell point (u, v), u along +x
    /// and v along +y, both 0..1.</summary>
    private static (double Column, double Row) AlphaCoordinates(double u, double v, int rotation) => rotation switch
    {
        1 => (v, u),
        2 => (1.0 - u, v),
        3 => (1.0 - v, 1.0 - u),
        _ => (u, 1.0 - v),
    };

    /// <summary>The alpha (0 = the overlay covers, 1 = the layer below shows) at cell point (u, v): the
    /// nearest texel of the turned map.</summary>
    private double SampleAlpha((byte[]? a, int w, int h) map, double u, double v, int rotation)
    {
        if (map.a == null || map.w <= 0 || map.h <= 0) return 1.0;
        var (column, row) = AlphaCoordinates(u, v, rotation);
        int x = Math.Clamp((int)(column * map.w), 0, map.w - 1);
        int y = Math.Clamp((int)(row * map.h), 0, map.h - 1);
        return map.a[y * map.w + x] / 255.0;
    }

    /// <summary>A terrain texture's texel at cell point (u, v), tiled Tiling times across the cell (as
    /// ImgTex::CopyCSI 0x540030 tiles the base), with the merged texture's v = 1 - y orientation.</summary>
    private static (byte R, byte G, byte B) SampleTiled((byte[]? px, int w, int h) texture, double u, double v,
        uint tiling)
    {
        if (texture.px == null || texture.w <= 0 || texture.h <= 0) return (128, 128, 128);
        double repeats = Math.Max(1u, tiling);
        double column = u * repeats, row = (1.0 - v) * repeats;
        int x = Math.Clamp((int)((column - Math.Floor(column)) * texture.w), 0, texture.w - 1);
        int y = Math.Clamp((int)((row - Math.Floor(row)) * texture.h), 0, texture.h - 1);
        int offset = (y * texture.w + x) * 3;
        return (texture.px[offset], texture.px[offset + 1], texture.px[offset + 2]);
    }

    /// <summary>One cell's merged ground colour at CellTex x CellTex (RGBA, row-major, +y down the rows): the
    /// base texture, then each overlay merged through its alpha as ImgTex::MergeTexture does -- alpha 0 takes
    /// the overlay, 255 keeps the layer below, otherwise (overlay * (256 - a) + below * a) >> 8 with a bumped
    /// by one above 128.</summary>
    private byte[] BlendCell(uint pcode, int size = 0, bool retail = false)
    {
        if (size == 0) size = CellTex;
        CellMerge merge = BuildMerge(pcode, retail);
        var baseTexture = LoadRgb(merge.BaseTexGID);
        if (retail && baseTexture.px == null)
            throw new InvalidDataException($"No base texture for surface 0x{pcode:X8}");
        var layers = merge.Overlays
            .Select(o => (texture: LoadRgb(o.TexGid), alpha: LoadAlpha(o.AlphaGID), o.Tiling, o.Rotation))
            .Where(o => o.texture.px != null && o.alpha.a != null)
            .ToList();
        var rgba = new byte[size * size * 4];
        for (int py = 0; py < size; py++)
            for (int px = 0; px < size; px++)
            {
                double u = (px + 0.5) / size, v = (py + 0.5) / size;
                var (r, g, b) = SampleTiled(baseTexture, u, v, merge.BaseTiling);
                foreach (var layer in layers)
                {
                    int alpha = (int)Math.Round(SampleAlpha(layer.alpha, u, v, layer.Rotation) * 255.0);
                    if (alpha >= 255) continue;
                    var (overR, overG, overB) = SampleTiled(layer.texture, u, v, layer.Tiling);
                    r = MergeChannel(overR, r, alpha);
                    g = MergeChannel(overG, g, alpha);
                    b = MergeChannel(overB, b, alpha);
                }
                int offset = (py * size + px) * 4;
                rgba[offset] = r;
                rgba[offset + 1] = g;
                rgba[offset + 2] = b;
                rgba[offset + 3] = 255;
            }
        return rgba;
    }

    private static byte MergeChannel(byte overlay, byte previous, int alpha)
    {
        int weight = alpha > 128 ? alpha + 1 : alpha;
        return (byte)((overlay * (256 - weight) + previous * weight) >> 8);
    }

    private byte[] BlendOriginalViewCoarseCell(uint code, int size)
    {
        CellMerge merge = BuildMerge(code, retail: true);
        var source = LoadRgb(merge.BaseTexGID);
        if (source.px == null)
            throw new InvalidDataException($"No base texture for surface 0x{code:X8}");

        int pixelCount = size * size;
        var rgba = new byte[pixelCount * 4];
        int tiling = (int)Math.Max(1u, merge.BaseTiling);
        // Retail copies at source dimensions into the destination pitch. Keep the
        // overwritten rows in their original order and bound each copy to the upload.
        for (int tileX = 0; tileX < tiling; ++tileX)
            for (int tileY = 0; tileY < tiling; ++tileY)
                for (int y = 0; y < source.h; ++y)
                {
                    int destination = (tileY * source.h + y) * size + tileX * source.w;
                    if (destination >= pixelCount) break;
                    int length = Math.Min(source.w, pixelCount - destination);
                    for (int x = 0; x < length; ++x)
                    {
                        int input = (y * source.w + x) * 3;
                        int output = (destination + x) * 4;
                        rgba[output] = source.px[input];
                        rgba[output + 1] = source.px[input + 1];
                        rgba[output + 2] = source.px[input + 2];
                        rgba[output + 3] = 255;
                    }
                }

        foreach (Overlay overlay in merge.Overlays)
            ApplyOriginalViewCoarseOverlay(rgba, size, LoadRgb(overlay.TexGid), LoadAlpha(overlay.AlphaGID), overlay.Rotation);
        return rgba;
    }

    private static void ApplyOriginalViewCoarseOverlay(byte[] rgba, int size, (byte[]? px, int w, int h) source,
        (byte[]? a, int w, int h) mask, int rotation)
    {
        if (source.px == null || mask.a == null) return;
        int repeat = Math.Max(1, size / mask.w);
        int step = Math.Max(1, mask.w / size);
        bool wrap = repeat > 1;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
            {
                int column = x / repeat * step;
                int row = y / repeat * step;
                (int maskX, int maskY) = rotation switch
                {
                    1 => (mask.w - 1 - row, column),
                    2 => (mask.w - 1 - column, mask.h - 1 - row),
                    3 => (row, mask.h - 1 - column),
                    _ => (column, row),
                };
                int alpha = mask.a[Math.Clamp(maskY, 0, mask.h - 1) * mask.w + Math.Clamp(maskX, 0, mask.w - 1)];
                if (alpha == 255) continue;
                int sourceX = wrap ? x % source.w : x;
                int sourceY = wrap ? y % source.h : y;
                int input = (sourceY * source.w + sourceX) * 3;
                if (input >= source.px.Length - 2) continue;
                int output = (y * size + x) * 4;
                for (int channel = 0; channel < 3; ++channel)
                    rgba[output + channel] = MergeChannel(source.px[input + channel], rgba[output + channel], alpha);
            }
    }

    /// <summary>Write an outdoor terrain comparison cache from the player's own DATs.
    /// Each surface code is followed by its BGRA mip chain at the size selected by the code.</summary>
    public void ExportOriginalView(string file, IEnumerable<uint> blocks, int preference, uint center, int radius)
    {
        // Very High and High both use the unshifted merge extent.
        ReadOnlySpan<int> shifts = [0, 0, 1, 2, 4];
        int size = Math.Max(8, (int)(_tm.BaseTexSize >> shifts[preference]));
        var codes = new SortedSet<uint>();
        foreach (uint block in blocks)
        {
            uint cellId = (block << 16) | 0xffff;
            if (!Dats.Cell!.Contains(cellId)) continue;
            var cell = Dats.Cell.Get<DatLandblock>(cellId);
            int distance = Math.Max(Math.Abs((int)(block >> 8) - (int)(center >> 8)),
                                    Math.Abs((int)(block & 255) - (int)(center & 255)));
            // Full-size blends belong to the near field. Keep the coarse keys for every outer stride.
            for (int step = distance <= 2 ? 1 : 2; step <= CellDim; step *= 2)
                for (int x = 0; x < CellDim; x += step)
                    for (int y = 0; y < CellDim; y += step)
                        codes.Add(BuildPcode(cell, x, y, step));
        }
        if (codes.Count == 0) throw new InvalidDataException("The selected blocks contain no terrain");

        string temporary = FileReplace.TemporaryPathFor(file);
        try
        {
            using (var output = new BinaryWriter(File.Open(temporary, FileMode.CreateNew)))
            {
                output.Write("ACOV"u8);
                output.Write(4u);
                output.Write(size);
                output.Write(codes.Count);
                output.Write(center);
                output.Write(radius);
                foreach (uint code in codes)
                {
                    output.Write(code);
                    int divisor = (int)(code >> 28);
                    int tileSize = Math.Max(8, size / divisor);
                    bool coarse = divisor != 1;
                    byte[] rgba = coarse ? BlendOriginalViewCoarseCell(code, tileSize) : BlendCell(code, tileSize, retail: true);
                    WriteOriginalViewMipChain(output, rgba, tileSize, flipRows: !coarse);
                }
            }
            FileReplace.Move(temporary, file);
            Console.WriteLine($"Original View terrain tiles: {codes.Count} full and coarse tiles, full size {size}x{size}");
        }
        finally
        {
            if (File.Exists(temporary)) FileReplace.TryDelete(temporary);
        }
    }

    private static void WriteOriginalViewMipChain(BinaryWriter output, byte[] rgba, int size, bool flipRows)
    {
        for (int index = 0; index < rgba.Length; index += 4)
            (rgba[index], rgba[index + 2]) = (rgba[index + 2], rgba[index]);

        for (int side = size; side > 0; side /= 2)
        {
            int stride = side * 4;
            // The reduced compositor writes in texture order already.
            for (int row = 0; row < side; ++row)
                output.Write(rgba.AsSpan((flipRows ? side - 1 - row : row) * stride, stride));

            // Write each smaller level into the leading part of the same buffer.
            for (int row = 0; row < side / 2; ++row)
                for (int col = 0; col < side / 2; ++col)
                {
                    int source = 2 * row * stride + 8 * col;
                    int destination = (row * (side / 2) + col) * 4;
                    for (int channel = 0; channel < 4; ++channel)
                    {
                        int first = source + channel;
                        int sum = rgba[first] + rgba[first + 4]
                            + rgba[first + stride] + rgba[first + stride + 4];
                        // The reference GPU rounds the 2x2 average's half-integer ties
                        // down, except the ties just below 16, 32, ... 112.
                        int rounding = sum < 510 && (sum & 63) == 62 ? 2 : 1;
                        rgba[destination + channel] = (byte)((sum + rounding) / 4);
                    }
                }
        }
    }

    // ---- pixel decode via ImageDecode (TexGID -> ImgTex.Textures[0] -> RenderSurface) ----
    private (byte[]? px, int w, int h) LoadRgb(uint texGid)
    {
        if (_rgbCache.TryGetValue(texGid, out var c)) return c;
        var bmp = LoadBitmap(texGid);
        (byte[]? px, int w, int h) res = (null, 0, 0);
        if (bmp != null)
        {
            res = (BitmapToRgb(bmp), bmp.Width, bmp.Height);
            bmp.Dispose();
        }
        _rgbCache[texGid] = res;
        return res;
    }

    private (byte[]? a, int w, int h) LoadAlpha(uint texGid)
    {
        if (_alphaCache.TryGetValue(texGid, out var c)) return c;
        (byte[]? a, int w, int h) res = (null, 0, 0);
        // Terrain/road alpha masks are PFID_CUSTOM_LSCAPE_ALPHA (1 byte/pixel): the mask is the raw
        // SourceData, read directly (ImageDecode would turn it into an opaque grey ramp).
        // Guard on format: only single-byte alpha layouts are 1 byte/pixel grayscale; anything else
        // (RGB / INDEX16 / palette-indexed P8) would copy the wrong bytes, so skip it.
        var tex = ResolveTexture(texGid);
        bool isAlphaFormat = tex != null &&
            (tex.Format == PixelFormatId.PFID_CUSTOM_LSCAPE_ALPHA
             || tex.Format == PixelFormatId.PFID_A8);
        if (tex != null && isAlphaFormat && tex.SourceData != null && tex.Width > 0 && tex.SourceData.Length >= tex.Width * tex.Height)
        {
            var mask = new byte[tex.Width * tex.Height];
            Array.Copy(tex.SourceData, mask, mask.Length); // 1 byte/pixel grayscale = the mask
            res = (mask, tex.Width, tex.Height);
        }
        else if (_strictAlpha)
        {
            throw new InvalidDataException(
                $"terrain alpha SurfaceTexture 0x{texGid:X8} is missing or not a complete single-byte mask");
        }
        _alphaCache[texGid] = res;
        return res;
    }

    // Resolve a SurfaceTexture (0x05) gid to its first *valid* Texture (0x06). AC alpha SurfaceTextures
    // can list a dangling stub at Textures[0] (a 0x0 id not present in the dat) with the real texture at
    // [1], so skip ids that aren't in the portal DAT rather than blindly taking [0].
    private static RenderSurface? ResolveTexture(uint surfTexGid)
    {
        if (surfTexGid == 0 || !Dats.Portal.Contains(surfTexGid)) return null;
        try
        {
            var st = Dats.Portal.Get<ImgTex>(surfTexGid);
            foreach (var tid in st.Textures)
            {
                if (tid == 0 || !Dats.Portal.Contains(tid)) continue;
                return Dats.Portal.Read<RenderSurface>(tid);
            }
        }
        catch { /* fall through */ }
        return null;
    }

    private static Bitmap? LoadBitmap(uint texGid)
    {
        var tex = ResolveTexture(texGid);
        if (tex == null) return null;
        try { return ImageDecode.ToBitmap(tex); }
        catch { return null; }
    }

    /// <summary>Debug: trace each load step for a texture gid (chasing why road alpha fails to load).</summary>
    public static void TexProbe(uint texGid)
    {
        var hi = texGid >> 24;
        Console.WriteLine($"probe 0x{texGid:X8}: inAllFiles={Dats.Portal.Contains(texGid)} hi=0x{hi:X2}");
        if (hi == 0x05)
        {
            var st = Dats.Portal.Get<ImgTex>(texGid);
            Console.WriteLine($"  SurfaceTexture.Textures = [{string.Join(",", st.Textures.Select(t => $"0x{t:X8}"))}]");
            foreach (var t in st.Textures) TexProbe(t);
            return;
        }
        if (hi == 0x06)
        {
            var tex = Dats.Portal.Read<RenderSurface>(texGid);
            int srcLen = tex.SourceData?.Length ?? -1;
            Console.WriteLine($"  Texture: {tex.Width}x{tex.Height} format={tex.Format} sourceData={srcLen} bytes");
        }
    }

    private static byte[] BitmapToRgb(Bitmap bmp)
    {
        var data = bmp.LockBits(new Rectangle(0, 0, bmp.Width, bmp.Height), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
        var n = bmp.Width * bmp.Height;
        var rgb = new byte[n * 3];
        var buf = new byte[data.Stride * bmp.Height];
        System.Runtime.InteropServices.Marshal.Copy(data.Scan0, buf, 0, buf.Length);
        bmp.UnlockBits(data);
        for (var y = 0; y < bmp.Height; y++)
            for (var x = 0; x < bmp.Width; x++)
            {
                var s = y * data.Stride + x * 4; // BGRA
                var d = (y * bmp.Width + x) * 3;
                rgb[d] = buf[s + 2]; rgb[d + 1] = buf[s + 1]; rgb[d + 2] = buf[s + 0];
            }
        return rgb;
    }

    private static byte ToByte(double v) => (byte)Math.Clamp(v * 255.0 + 0.5, 0, 255);

    private void Blit(byte[] dst, byte[] cell, int ox, int oy)
    {
        for (var y = 0; y < CellTex; y++)
            for (var x = 0; x < CellTex; x++)
            {
                var s = (y * CellTex + x) * 4;
                var d = ((oy + y) * Size + (ox + x)) * 4;
                dst[d] = cell[s]; dst[d + 1] = cell[s + 1]; dst[d + 2] = cell[s + 2]; dst[d + 3] = cell[s + 3];
            }
    }

    private static void SaveRgbPng(byte[] rgb, int w, int h, string path)
    {
        var rgba = new byte[w * h * 4];
        for (var i = 0; i < w * h; i++)
        {
            rgba[i * 4] = rgb[i * 3]; rgba[i * 4 + 1] = rgb[i * 3 + 1]; rgba[i * 4 + 2] = rgb[i * 3 + 2]; rgba[i * 4 + 3] = 255;
        }
        SavePng(rgba, w, h, path);
    }

    private static void SavePng(byte[] rgba, int w, int h, string path)
    {
        using var bmp = new Bitmap(w, h, PixelFormat.Format32bppArgb);
        var data = bmp.LockBits(new Rectangle(0, 0, w, h), ImageLockMode.WriteOnly, PixelFormat.Format32bppArgb);
        var buf = new byte[data.Stride * h];
        for (var y = 0; y < h; y++)
            for (var x = 0; x < w; x++)
            {
                var s = (y * w + x) * 4;
                var d = y * data.Stride + x * 4; // BGRA
                buf[d] = rgba[s + 2]; buf[d + 1] = rgba[s + 1]; buf[d + 2] = rgba[s + 0]; buf[d + 3] = rgba[s + 3];
            }
        System.Runtime.InteropServices.Marshal.Copy(buf, 0, data.Scan0, buf.Length);
        bmp.UnlockBits(data);
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        bmp.Save(path, ImageFormat.Png);
    }
}
