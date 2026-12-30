using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Full-world terrain export (ADR 0003, P1). Instead of baking one glTF heightmesh + control
/// texture per landblock (65,025 of them -- see `terrain-stats`), emit ONE compact binary blob
/// of every landblock's raw surface data. The UE runtime generates the heightmesh per landblock
/// on stream-in from this blob (it already streams a radius-7 landblock window), so there are no
/// per-landblock UE assets.
///
/// A landblock surface is a 9x9 vertex grid (8x8 cells of 24m = a 192m block). Each vertex carries
/// a height byte (index into the region LandHeightTable -> world Z in metres) and a terrain ushort
/// (bits 0-1 road, 2-6 type, 11-15 scenery; see CellLandblock). We ship the height table once in
/// the header and the raw per-vertex bytes per landblock, so the runtime reproduces exactly the
/// vertex math datpipe's glTF path uses (Exporter.BuildLandblock): vert = (x*24, y*24, table[h]).
///
/// File format (little-endian, matches BinaryWriter / UE FMemoryReader on Windows):
///   magic   "ACTW" (4 bytes)
///   version u32 = 1
///   vertexDim u16 = 9
///   cellSizeM f32 = 24.0
///   landblockCount u32
///   heightTableLen u32 (= 256)
///   heightTable f32[heightTableLen]
///   then landblockCount records, each:
///     x u8, y u8                         (landblock coords 0..254; word = (x<<8)|y)
///     height u8[81]                       (column-major: index = x*9 + y)
///     terrain u16[81]                     (same order; raw CellLandblock.Terrain entry)
///
/// READER CONTRACT (P1b): the stream is byte-PACKED -- u16 vertexDim is immediately followed by f32
/// cellSizeM with no alignment padding. Read it field-by-field (sequential FMemoryReader <<), NEVER
/// memcpy a C struct over it: a struct would insert 2 pad bytes after the u16 and desync the whole
/// file. Validate magic == "ACTW" and version == 1 before trusting any offset (guards a stale/wrong
/// blob). Record stride is 2 + 81 + 81*2 = 245 bytes; total = 1046-byte header (with the 256-entry
/// table) + landblockCount*245. The blob is a SUPERSET (includes all-water landblocks); the runtime
/// decides which to mesh. Z(metres) = heightTable[height[i]]; vertex math must mirror
/// Exporter.BuildLandblock exactly: vert = (x*cellSizeM, y*cellSizeM, Z).
/// </summary>
internal static class TerrainWorld
{
    private const int VertexDim = 9;
    private const int Verts = VertexDim * VertexDim; // 81
    private const float CellSizeM = 24f;             // 8 cells * 24m = 192m landblock

    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(string outDir, int controlRes = 128)
    {
        Directory.CreateDirectory(outDir);
        var region = Dats.Portal.Get<DatRegion>(0x13000000);
        IReadOnlyList<float> table = region.LandHeightTable; // 256 floats: height byte -> world Z (m)
        var cellDat = Dats.Cell!;

        // Every landblock that has terrain (CellLandblock record 0xXXYYFFFF), sorted for a stable blob.
        // BOTH blobs iterate this same sorted order, so the Nth control record matches the Nth height
        // record -- the runtime indexes control by the word->index it built from terrain_world.bin.
        var words = new List<uint>();
        foreach (var key in cellDat.Ids)
            if ((key & 0xFFFF) == 0xFFFF) words.Add(key >> 16);
        words.Sort();

        var binPath = Path.Combine(outDir, "terrain_world.bin");
        using (var w = new BinaryWriter(File.Create(binPath)))
        {
            w.Write(new[] { (byte)'A', (byte)'C', (byte)'T', (byte)'W' });
            w.Write((uint)1);
            w.Write((ushort)VertexDim);
            w.Write(CellSizeM);
            w.Write((uint)words.Count);
            w.Write((uint)table.Count);
            foreach (var h in table) w.Write(h);

            foreach (var word in words)
            {
                var cell = Dats.Cell!.Get<DatLandblock>((word << 16) | 0xFFFF);
                w.Write((byte)((word >> 8) & 0xFF));
                w.Write((byte)(word & 0xFF));
                // Height/Terrain are always 81 entries (CellLandblock.Unpack reads exactly 81 each).
                for (int i = 0; i < Verts; i++) w.Write(cell.Height[i]);
                for (int i = 0; i < Verts; i++) w.Write(cell.Terrain[i]);
            }
        }

        long bytes = new FileInfo(binPath).Length;

        // Per-landblock CONTROL pair (idx/wt), baked offline with the same logic as the Holtburg region
        // (TerrainBaker.BakeBlockControl) so the runtime reaches parity by reusing M_AcTerrainSplat with
        // per-landblock control textures it uploads on stream-in. controlRes only affects road/blend edge
        // smoothness (idx point-sampled -> types byte-exact at any res). Same sorted order as the heights.
        //
        // Format v3 (ADR 0003 backlog: sparse uniform blocks + per-record compression, stacked on the
        // v2 RG packing; all little-endian, packed):
        //   magic "ACTC", version u32 = 3, controlRes u16, landblockCount u32       (14-byte header, as v1/v2)
        //   INDEX: landblockCount fixed 20-byte entries:
        //     word u16, kind u8, pad u8 (=0), uniform u8[4] (idxR idxG wtR wtG), compLen u32, offset u64
        //   then the payload region:
        //     kind 0 (UNIFORM): no payload -- every texel of idx equals uniform[0..1] and of wt
        //       uniform[2..3] (much of Dereth is one type with no blend/road: open grass, ocean).
        //       compLen = 0, offset = 0.
        //     kind 1 (ZLIB): compLen bytes at offset; zlib-inflates to exactly
        //       controlRes^2*2 idx RG bytes followed by controlRes^2*2 wt RG bytes.
        //       (idx is near-constant per block and wt a smooth ramp -- both compress hard. zlib
        //       format so UE's FCompression NAME_Zlib inflates it directly.)
        // Lossless by construction: the inflated/expanded texels are byte-identical to v2's. The
        // runtime reads v1 (RGBA), v2 (RG fixed-stride), and v3.
        var baker = new TerrainBaker();
        var ctrlPath = Path.Combine(outDir, "terrain_control.bin");
        long ctrlBytes;
        int uniformBlocks = 0;
        using (var f = File.Create(ctrlPath))
        using (var w = new BinaryWriter(f))
        {
            w.Write(new[] { (byte)'A', (byte)'C', (byte)'T', (byte)'C' });
            w.Write((uint)3);
            w.Write((ushort)controlRes);
            w.Write((uint)words.Count);
            long indexPos = f.Position;
            f.SetLength(indexPos + (long)words.Count * 20);   // reserve the index; payloads follow
            f.Position = indexPos + (long)words.Count * 20;

            var index = new byte[words.Count * 20];
            int done = 0;
            // The blocks bake and compress on every core, a batch at a time so that a batch is all the memory
            // it takes, and are written in the sorted order (issue #8044).
            int batchBlocks = (int)Math.Clamp(ControlBatchBytes / (controlRes * controlRes * 4L), 1, 4096);
            foreach (var batch in words.Chunk(batchBlocks))
            {
                foreach (var record in ParallelExport.Map(batch, word => BakeControlRecord(baker, word, controlRes)))
                {
                    int e = done * 20;
                    index[e] = (byte)(batch[done % batchBlocks] & 0xFF);
                    index[e + 1] = (byte)((batch[done % batchBlocks] >> 8) & 0xFF);
                    if (record.Payload is not { } payload)
                    {
                        index[e + 2] = 0;                       // kind UNIFORM
                        index[e + 4] = record.IdxR; index[e + 5] = record.IdxG;
                        index[e + 6] = record.WtR; index[e + 7] = record.WtG;
                        uniformBlocks++;
                    }
                    else
                    {
                        index[e + 2] = 1;                       // kind ZLIB
                        BitConverter.GetBytes((uint)payload.Length).CopyTo(index, e + 8);
                        BitConverter.GetBytes(f.Position).CopyTo(index, e + 12);
                        f.Write(payload);
                    }
                    if (++done % 5000 == 0) Console.WriteLine($"  control: {done:N0}/{words.Count:N0} baked");
                }
            }
            ctrlBytes = f.Position;
            f.Position = indexPos;
            f.Write(index, 0, index.Length);
        }
        Console.WriteLine($"  control: {uniformBlocks:N0}/{words.Count:N0} uniform blocks (kind 0)");

        // Durable artifact identity (conformance STAGE T1). Full SHA-256 of BOTH blobs + the format
        // versions + dims + a deterministic source identity, so the import gate can fail closed on any
        // content change (including an equal-size interior edit) and verify the staged copy byte-for-byte.
        // Deterministic: identical DATs -> identical blobs -> identical digests.
        var identity = new Dictionary<string, object>
        {
            ["terrain_world_sha256"] = Sha256File(binPath),
            ["terrain_control_sha256"] = Sha256File(ctrlPath),
            ["terrain_world_bytes"] = bytes,
            ["terrain_control_bytes"] = ctrlBytes,
            ["actw_version"] = 1,
            ["actc_version"] = 3,
            ["vertex_dim"] = VertexDim,
            ["control_res"] = controlRes,
            ["landblock_count"] = words.Count,
            ["block_meters"] = (VertexDim - 1) * CellSizeM,
            // Source identity from the DATs the export read (RegionDesc + the height table it embeds):
            // a stable build fingerprint that changes if the retail data ever differs.
            ["source_region_id"] = "0x13000000",
            ["source_height_table_sha256"] = Sha256Floats(table),
        };

        var manifest = new Dictionary<string, object>
        {
            ["bin"] = "terrain_world.bin",
            ["control"] = "terrain_control.bin",
            ["landblockCount"] = words.Count,
            ["vertexDim"] = VertexDim,
            ["cellSizeM"] = CellSizeM,
            ["blockMeters"] = (VertexDim - 1) * CellSizeM, // 192
            ["heightTableLen"] = table.Count,
            ["controlRes"] = controlRes,
            ["bytes"] = bytes,
            ["controlBytes"] = ctrlBytes,
            ["identity"] = identity,
        };
        File.WriteAllText(Path.Combine(outDir, "terrain_world.json"), JsonSerializer.Serialize(manifest, Json));

        Console.WriteLine($"terrain world: {words.Count:N0} landblocks -> {binPath} ({bytes:N0} bytes)");
        Console.WriteLine($"  height table: {table.Count} entries, Z range [{Min(table):0.##}..{Max(table):0.##}] m");
        Console.WriteLine($"terrain control: res {controlRes} -> {ctrlPath} ({ctrlBytes:N0} bytes)");
        return 0;
    }

    private const long ControlBatchBytes = 64L << 20;   // uncompressed texels baked before their records are written

    /// <summary>One block's control record: its zlib payload, or null and the one value of every texel.</summary>
    private readonly record struct ControlRecord(byte[]? Payload, byte IdxR, byte IdxG, byte WtR, byte WtG);

    private static ControlRecord BakeControlRecord(TerrainBaker baker, uint word, int controlRes)
    {
        var (idx, wt) = baker.BakeBlockControl(word, controlRes);
        var idxRg = PackRg(idx, new byte[controlRes * controlRes * 2]);
        var wtRg = PackRg(wt, new byte[controlRes * controlRes * 2]);
        var payload = IsUniform(idxRg) && IsUniform(wtRg) ? null : ZlibPayload.Compress(idxRg, wtRg);
        return new ControlRecord(payload, idxRg[0], idxRg[1], wtRg[0], wtRg[1]);
    }

    /// <summary>Drop the constant B/A channels of an RGBA control plane (BakeBlockControl writes
    /// data only into R and G), packing into the caller's reusable RG buffer.</summary>
    private static byte[] PackRg(byte[] rgba, byte[] rg)
    {
        for (int i = 0, o = 0; o < rg.Length; i += 4, o += 2)
        {
            rg[o] = rgba[i];
            rg[o + 1] = rgba[i + 1];
        }
        return rg;
    }

    /// <summary>True when every RG texel pair equals the first one (the block is one constant
    /// value across the whole map -- v3 kind-0 candidates).</summary>
    private static bool IsUniform(byte[] rg)
    {
        byte r = rg[0], g = rg[1];
        for (int i = 2; i < rg.Length; i += 2)
            if (rg[i] != r || rg[i + 1] != g) return false;
        return true;
    }

    private static float Min(IReadOnlyList<float> v) { float m = float.MaxValue; foreach (var x in v) if (x < m) m = x; return m; }
    private static float Max(IReadOnlyList<float> v) { float m = float.MinValue; foreach (var x in v) if (x > m) m = x; return m; }

    /// <summary>Full SHA-256 of a file, lowercase hex (matches Python hashlib.sha256().hexdigest()).</summary>
    private static string Sha256File(string path)
    {
        using var sha = System.Security.Cryptography.SHA256.Create();
        using var fs = File.OpenRead(path);
        return Convert.ToHexString(sha.ComputeHash(fs)).ToLowerInvariant();
    }

    /// <summary>SHA-256 of a little-endian float array's raw bytes -- a stable source fingerprint of the
    /// region height table (identical DATs -> identical table -> identical digest).</summary>
    private static string Sha256Floats(IReadOnlyList<float> vals)
    {
        var buf = new byte[vals.Count * 4];
        for (int i = 0; i < vals.Count; i++) BitConverter.GetBytes(vals[i]).CopyTo(buf, i * 4);
        using var sha = System.Security.Cryptography.SHA256.Create();
        return Convert.ToHexString(sha.ComputeHash(buf)).ToLowerInvariant();
    }
}
