using System.Numerics;
using System.Text.Json.Serialization;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// One placed model: stable placement id + model id + landblock-local AC frame and scale.
/// Shared by the scene-object (buildings/props), scenery, and envcell-static exporters; serializes
/// to the placement-manifest JSON shape ({"placement_id":n,"model":"0x..",...})
/// and to the packed binary record below.
/// </summary>
internal sealed class ScenePlacement
{
    public uint placement_id { get; set; }

    // A world has millions of placements, so one keeps its numbers inline; the text and arrays the JSON
    // manifests carry are made from them on request (issue #8044).
    public string model => $"0x{ModelId:X8}";        // "0x0200XXXX" (Setup) or "0x0100XXXX" (DatGfxObj)

    public float[] pos => [Position.X, Position.Y, Position.Z];               // AC landblock-local meters (x, y, z)
    public float[] rot => [Rotation.W, Rotation.X, Rotation.Y, Rotation.Z];   // AC quaternion (w, x, y, z)
    public float scale { get; set; } = 1.0f;          // per-object scale (1.0 for buildings/stabs)

    [JsonIgnore]
    public uint ModelId { get; init; }

    [JsonIgnore]
    public Vector3 Position { get; set; }

    [JsonIgnore]
    public Quaternion Rotation { get; init; }

    [JsonIgnore]
    public uint SourceKind { get; set; }

    [JsonIgnore]
    public uint SourceOrdinal { get; set; }
}

/// <summary>
/// Packed binary placement manifests -- the whole-world replacement for the single-JSON
/// landblock_objects/scenery/envcells manifests, which do not scale (a whole-world scenery JSON
/// extrapolates to ~2 GB; FJson parsing that at boot is a non-starter). Same philosophy as
/// terrain_world.bin (TerrainWorld.cs): one compact blob with a landblock-word offset table,
/// the UE runtime seeks + parses only the blocks in its streaming window.
///
/// READER CONTRACT: little-endian, byte-PACKED (no struct padding) -- read field-by-field,
/// never memcpy a C struct over it. Validate magic + version before trusting any offset.
///
/// landblock_objects.bin / landblock_scenery.bin -- magic "ACPL", version 2:
///   magic "ACPL" (4 bytes)
///   version u32 = 2
///   blockCount u32
///   table: blockCount x { word u16, count u32, offset u64 }   (offset from file start; 14 bytes)
///   records: per block, count x placement (40 bytes):
///     placementId u32
///     modelId u32
///     pos f32[3]                        (AC landblock-local meters: x, y, z)
///     rot f32[4]                        (AC quaternion: w, x, y, z)
///     scale f32
///
/// landblock_object_cells.bin -- magic "ACOC": which landblock_objects.bin statics stand inside an
/// EnvCell, keyed by placement id (layout in LandblockObjectCells.cs).
///
/// landblock_envcells.bin -- magic "ACEC", version 5:
///   magic "ACEC" (4 bytes)
///   version u32 = 5                     (v5: ACPL v2 placement ids plus v4's seenOutside byte and
///                                        hasBuildings table flag -- surface interiors the overworld
///                                        streams from outside; v3 was per-shape meshes + per-cell
///                                        Surfaces. The reader rejects other versions)
///   blockCount u32
///   table: blockCount x { word u16, cellCount u32, offset u64, hasBuildings u8 }
///                                       (hasBuildings = any cell in the block is seenOutside, so the
///                                        runtime can stream surface interiors without parsing
///                                        dungeon-only blocks it flies over)
///   cells: per block, cellCount x cell (variable):
///     cellIdx u16                       (cell index, low 16 of the cell id)
///     shapeKey u32                      ((EnvironmentId.low16 << 16) | CellStructure -- the
///                                        envcell_0x{shapeKey:X8} mesh; see EnvCells.cs)
///     pos f32[3], rot f32[4]            (EnvCell.Position, AC frame as above)
///     staticCount u16, visibleCount u16
///     seenOutside u8                    (1 = SeenOutside surface cell; 0 = enclosed dungeon cell)
///     statics: staticCount x placement  (40 bytes each, scale always 1.0)
///     visible: visibleCount x u16       (cell indices in this block's PVS)
///     surfaceCount u16
///     surfaces: surfaceCount x u32      (this cell's Surfaces; the runtime maps them onto the
///                                        shape mesh's slots via envcell_shapes.json)
/// </summary>
internal static class PlacementBin
{
    public const uint Version = 2;         // ACPL v2: stable placement id precedes each v1 record
    public const uint EnvCellsVersion = 5; // ACEC v5: ACPL v2 placement ids plus v4 cell metadata
    public const uint TerrainCutVersion = 5;   // ACTX v5 (terrain cutout: word -> zlib clipped grass triangles)
    private const int PlacementBytes = 4 + 4 + 3 * 4 + 4 * 4 + 4; // 40
    private const int TableEntryBytes = 2 + 4 + 8;                 // 14 (ACPL)
    private const int EnvCellsTableEntryBytes = 2 + 4 + 8 + 1;     // 15 (ACEC v4: + hasBuildings u8)

    internal static void WritePlacement(BinaryWriter w, ScenePlacement p)
    {
        w.Write(p.placement_id);
        w.Write(p.ModelId);
        WriteFrame(w, p.Position, p.Rotation);
        w.Write(p.scale);
    }

    private static void WriteFrame(BinaryWriter w, Vector3 position, Quaternion rotation)
    {
        w.Write(position.X);
        w.Write(position.Y);
        w.Write(position.Z);
        w.Write(rotation.W);
        w.Write(rotation.X);
        w.Write(rotation.Y);
        w.Write(rotation.Z);
    }

    /// <summary>Assign collision-free, deterministic ids within a landblock. The top two bits reserve
    /// a stable source-kind namespace (building, stab, scenery, DatEnvCell static); the remaining bits are
    /// the canonical rank by model and exact transform/scale bits, with source ordinal as the final tie.
    /// Id zero remains the runtime's explicit legacy/missing-identity sentinel.</summary>
    public static void AssignStableIds(IEnumerable<ScenePlacement> placements)
    {
        foreach (var group in placements.GroupBy(p => p.SourceKind).OrderBy(g => g.Key))
        {
            if (group.Key > 3) throw new InvalidDataException($"placement source kind {group.Key} exceeds v2 namespace");
            uint rank = 1;
            foreach (var p in group.OrderBy(p => p.ModelId)
                                   .ThenBy(p => BitConverter.SingleToUInt32Bits(p.Position.X))
                                   .ThenBy(p => BitConverter.SingleToUInt32Bits(p.Position.Y))
                                   .ThenBy(p => BitConverter.SingleToUInt32Bits(p.Position.Z))
                                   .ThenBy(p => BitConverter.SingleToUInt32Bits(p.Rotation.W))
                                   .ThenBy(p => BitConverter.SingleToUInt32Bits(p.Rotation.X))
                                   .ThenBy(p => BitConverter.SingleToUInt32Bits(p.Rotation.Y))
                                   .ThenBy(p => BitConverter.SingleToUInt32Bits(p.Rotation.Z))
                                   .ThenBy(p => BitConverter.SingleToUInt32Bits(p.scale))
                                   .ThenBy(p => p.SourceOrdinal))
            {
                if (rank >= (1u << 30)) throw new InvalidDataException("placement id namespace exhausted");
                p.placement_id = (group.Key << 30) | rank++;
            }
        }
    }

    /// <summary>Write via a temp file + atomic rename: a crash mid-write must never leave a partial
    /// .bin at the real path -- the nightly continues past a failed export step and the importer
    /// copies whatever .bin exists, so a partial file would propagate to the runtime (which would
    /// then reject it and load NO world geometry). With the rename, a killed export leaves the
    /// previous good blob in place.</summary>
    internal static long WriteAtomic(string path, Action<BinaryWriter> write)
    {
        long bytes = 0;
        FileReplace.WriteAtomic(path, temporary =>
        {
            using var w = new BinaryWriter(File.Create(temporary));
            write(w);
            bytes = w.BaseStream.Position;
        });
        return bytes;
    }

    /// <summary>Write a word -> placements map (keys "0xWWWW", as in the JSON manifests) as an
    /// ACPL blob. Offsets are computed up-front (fixed record size), so this is single-pass.</summary>
    public static long WriteScene(string path, SortedDictionary<string, List<ScenePlacement>> blocks)
        => WriteAtomic(path, w =>
    {
        w.Write(new[] { (byte)'A', (byte)'C', (byte)'P', (byte)'L' });
        w.Write(Version);
        w.Write((uint)blocks.Count);
        long offset = 4 + 4 + 4 + (long)blocks.Count * TableEntryBytes;
        foreach (var (key, list) in blocks)
        {
            w.Write((ushort)Convert.ToUInt32(key.AsSpan(2).ToString(), 16));
            w.Write((uint)list.Count);
            w.Write((ulong)offset);
            offset += (long)list.Count * PlacementBytes;
        }
        foreach (var (_, list) in blocks)
            foreach (var p in list)
                WritePlacement(w, p);
    });

    /// <summary>One EnvCell for the ACEC blob (mirrors EnvCells' JSON Cell, binary-friendly).</summary>
    public class BinCell
    {
        protected static readonly List<ScenePlacement> NoStatics = [];

        public ushort CellIdx;
        public uint ShapeKey;                           // (EnvironmentId.low16 << 16) | CellStructure (see EnvCells.cs)
        public Vector3 Position;
        public Quaternion Rotation;
        public List<ScenePlacement> Statics = NoStatics;
        public ushort[] Visible = Array.Empty<ushort>();
        public uint[] Surfaces = Array.Empty<uint>();   // this cell's Surfaces list (tileset)
        public bool SeenOutside;                         // SeenOutside flag (surface cell vs enclosed dungeon)

        [JsonIgnore]
        public int Bytes => 2 + 4 + 3 * 4 + 4 * 4 + 2 + 2 + 1 + Statics.Count * PlacementBytes + Visible.Length * 2
                            + 2 + Surfaces.Length * 4;
    }

    /// <summary>Write a word -> cells map (keys "0xWWWW") as an ACEC blob (single-pass, sizes
    /// precomputed from the per-cell static/visible counts).</summary>
    public static long WriteEnvCells<CellType>(string path, SortedDictionary<string, List<CellType>> blocks)
        where CellType : BinCell
        => WriteAtomic(path, w =>
    {
        w.Write(new[] { (byte)'A', (byte)'C', (byte)'E', (byte)'C' });
        w.Write(EnvCellsVersion);
        w.Write((uint)blocks.Count);
        long offset = 4 + 4 + 4 + (long)blocks.Count * EnvCellsTableEntryBytes;
        foreach (var (key, cells) in blocks)
        {
            w.Write((ushort)Convert.ToUInt32(key.AsSpan(2).ToString(), 16));
            w.Write((uint)cells.Count);
            w.Write((ulong)offset);
            w.Write((byte)(cells.Any(c => c.SeenOutside) ? 1 : 0)); // hasBuildings: block has >=1 surface cell
            foreach (var c in cells) offset += c.Bytes;
        }
        foreach (var (_, cells) in blocks)
        {
            foreach (var c in cells)
            {
                w.Write(c.CellIdx);
                w.Write(c.ShapeKey);
                WriteFrame(w, c.Position, c.Rotation);
                w.Write((ushort)c.Statics.Count);
                w.Write((ushort)c.Visible.Length);
                w.Write((byte)(c.SeenOutside ? 1 : 0));
                foreach (var p in c.Statics) WritePlacement(w, p);
                foreach (var v in c.Visible) w.Write(v);
                w.Write((ushort)c.Surfaces.Length);
                foreach (var s in c.Surfaces) w.Write(s);
            }
        }
    });

    /// <summary>Write the terrain-cutout blob (ADR 0003). Format "ACTX", version 5:
    ///   magic "ACTX" (4 bytes)
    ///   version u32 = 5
    ///   count u32                       (landblocks with clipped terrain)
    ///   table: count x { word u16, compLen u32, uncompLen u32, offset u64 }   (18 bytes; sorted by word)
    ///   payload: per block, zlib(floatCount u32, then floatCount f32) at offset (uncompLen = inflated size)
    /// The floats are the block's grass triangles as flattened 2D landblock-local coords
    /// (x0,y0,x1,y1,x2,y2 ... ; floatCount = 6 * triangleCount): the 8x8 heightmesh MINUS the building
    /// floor footprint, triangulated (Clipper2 + LibTessDotNet), each triangle inside one heightmesh
    /// split-half. The runtime reconstructs each vertex's height/normal/UV from its own heightmesh and
    /// renders these instead of generating the block's terrain, so the building floor fills the hole
    /// exactly coplanar (no z-fight, no seam). Per-block zlib + an offset table let the runtime stream one
    /// block on spawn. A missing word = no cut (the runtime generates the full heightmesh).</summary>
    public static long WriteTerrainCut(string path, SortedDictionary<uint, float[]> blocks)
        => WriteAtomic(path, w =>
    {
        var nonEmpty = blocks.Where(kv => kv.Value.Length >= 6).OrderBy(kv => kv.Key).ToList();
        var s = w.BaseStream;
        w.Write(new[] { (byte)'A', (byte)'C', (byte)'T', (byte)'X' });
        w.Write(TerrainCutVersion);
        w.Write((uint)nonEmpty.Count);
        long tablePos = s.Position;
        var table = new byte[nonEmpty.Count * 18];  // word u16 + compLen u32 + uncompLen u32 + offset u64
        w.Write(table);                             // reserve; backfilled below
        var floatBytes = new byte[0];
        for (int i = 0; i < nonEmpty.Count; i++)
        {
            var (word, tris) = nonEmpty[i];
            if (floatBytes.Length < tris.Length * 4) floatBytes = new byte[tris.Length * 4];
            Buffer.BlockCopy(tris, 0, floatBytes, 0, tris.Length * 4);
            uint uncompLen = (uint)(4 + tris.Length * 4);      // floatCount u32 + the floats
            long offset = s.Position;
            using (var z = new System.IO.Compression.ZLibStream(
                       s, System.IO.Compression.CompressionLevel.Optimal, leaveOpen: true))
            {
                z.Write(BitConverter.GetBytes((uint)tris.Length), 0, 4);  // floatCount
                z.Write(floatBytes, 0, tris.Length * 4);
            }
            uint compLen = (uint)(s.Position - offset);
            int e = i * 18;
            BitConverter.GetBytes((ushort)word).CopyTo(table, e);
            BitConverter.GetBytes(compLen).CopyTo(table, e + 2);
            BitConverter.GetBytes(uncompLen).CopyTo(table, e + 6);
            BitConverter.GetBytes((ulong)offset).CopyTo(table, e + 10);
        }
        long end = s.Position;
        s.Position = tablePos;
        w.Write(table);
        s.Position = end;
    });
}
