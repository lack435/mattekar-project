using System.Numerics;
using System.Diagnostics;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Collects every exported EnvCell's portals during export-envcells and writes them as the
/// landblock_envcell_portals.bin sidecar the runtime groups dungeon cells into spaces with (#3398).
///
/// A portal is the opening polygon of the cell's CellStruct that its EnvCell links to another cell
/// (OtherCellId) or to the outside (0xFFFF). The polygon is shape geometry, so its cell-local box is
/// stored once per shape; each cell stores only (polygon id, other cell) pairs.
///
/// landblock_envcell_portals.bin -- magic "ACEP", version 6, little-endian:
///   magic "ACEP" (4 bytes), version u32 = 6, shapeCount u32, blockCount u32
///   shapes: shapeCount x { shapeKey u32, polygonCount u16,
///                          polygonCount x { polygonId u16, min f32[3], max f32[3],
///                                           normal f32[3], distance f32 } }
///                                       (cell-local AC metres, right-handed Z-up)
///     The plane (v6, #4483) is the polygon's own: unit normal in its vertex winding, distance
///     normal . point. A zero normal means the polygon is degenerate or not planar within
///     PlanarTolerance; the box alone then stands for it. v5 wrote the box without the plane.
///     then arch profile u8 (0 = absent); otherwise center f32[3], normal f32[2],
///     width/height/depth f32, floor slot u16, style count u8 + u16 slots,
///     mask count u8 + u16 slots. These describe a complete paired opening, not raw mesh data.
///     then region count u8, always 0: regions are derived from the patches at run time (#4449);
///     an older (v3/v4) writer listed kind u8, slot u16, height f32, outline count u8 + f32[2] points.
///     then tunnel part u8 (0 absent, 1 bend, 2 inlet, 3 outlet, 4 straight), mask count u8
///     + u16 surface indices, opening count u8 + u16 recognized opening polygon IDs.
///     then planar patch count u16; each: slot u16, unit inward normal f32[3], plane
///     distance f32, outline count u8 + f32[2] convex CCW points. Frame U is +X
///     for horizontal normals, otherwise normalize(Z cross normal); V = normal cross U.
///   table: blockCount x { word u16, cellCount u32, offset u64 }
///   cells (at offset): cellCount x { cellIdx u16, portalCount u8,
///                                    portalCount x { polygonId u16, otherCell u16 } }
/// A polygon the CellStruct lacks is left out of the shape table, never guessed; the runtime then
/// treats that portal as unknown.
/// </summary>
internal sealed class EnvCellPortals
{
    private const uint Version = 6;
    // AC metres: the farthest a portal polygon's vertex may lie off its plane for the plane to stand for it.
    private const float PlanarTolerance = .02f;
    private readonly Dictionary<uint, (uint EnvironmentId, ushort CellStructure, SortedSet<ushort> Polygons)> shapes = new();
    private readonly SortedDictionary<uint, List<(ushort Cell, List<(ushort Polygon, ushort Other)> Portals)>> blocks = new();

    public void Add(uint word, ushort cellIndex, uint shapeKey, DatEnvCell cell)
    {
        if (!shapes.TryGetValue(shapeKey, out var shape))
            shapes[shapeKey] = shape = (cell.EnvironmentId, cell.CellStructure, new SortedSet<ushort>());
        var portals = new List<(ushort, ushort)>(cell.CellPortals.Count);
        foreach (var portal in cell.CellPortals)
        {
            shape.Polygons.Add(portal.PolygonId);
            portals.Add((portal.PolygonId, portal.OtherCellId));
        }
        if (!blocks.TryGetValue(word, out var cells)) blocks[word] = cells = new();
        cells.Add((cellIndex, portals));
    }

    /// <summary>Writes the sidecar, once; returns its size in bytes.</summary>
    public long Write(string path)
    {
        var clock = Stopwatch.StartNew();
        var shapeBoxes = new SortedDictionary<uint, List<(ushort Id, Vector3 Min, Vector3 Max, Vector3 Normal, float Distance)>>();
        var envCache = new Dictionary<uint, DatEnvironment?>();
        var arches = new Dictionary<uint, EnvCellArches.Arch>();
        var tunnels = new Dictionary<uint, EnvCellTunnels.Tunnel>();
        var patches = new Dictionary<uint, List<EnvCellPatches.Patch>>();
        long patchTicks = 0;
        long tunnelTicks = 0;
        foreach (var (shapeKey, shape) in shapes)
        {
            if (!envCache.TryGetValue(shape.EnvironmentId, out var env))
            {
                try { env = Dats.Portal.Get<DatEnvironment>(shape.EnvironmentId); }
                catch { env = null; }
                envCache[shape.EnvironmentId] = env;
            }
            if (env is null || !env.Cells.TryGetValue(shape.CellStructure, out var cs) || cs is null) continue;
            var boxes = new List<(ushort, Vector3, Vector3, Vector3, float)>();
            foreach (var polygonId in shape.Polygons)
            {
                if (PolygonBox(cs, polygonId) is not { } box) continue;
                var plane = PolygonPlane(cs, polygonId) ?? (Vector3.Zero, 0f);
                boxes.Add((polygonId, box.Min, box.Max, plane.Normal, plane.Distance));
            }
            shapeBoxes[shapeKey] = boxes;
            if (EnvCellArches.Analyze(cs) is { } arch) arches.Add(shapeKey, arch);
            var tunnelBegin = Stopwatch.GetTimestamp();
            tunnels.Add(shapeKey, EnvCellTunnels.Analyze(cs));
            tunnelTicks += Stopwatch.GetTimestamp() - tunnelBegin;
            var patchBegin = Stopwatch.GetTimestamp();
            patches.Add(shapeKey, EnvCellPatches.Analyze(cs));
            patchTicks += Stopwatch.GetTimestamp() - patchBegin;
        }
        Console.WriteLine($"  portal metadata: {clock.ElapsedMilliseconds} ms; arch kits: {arches.Count} recognized shapes " +
            $"(wide {arches.Values.Count(a => a.Profile == 1)}, narrow {arches.Values.Count(a => a.Profile == 2)})");
        Console.WriteLine($"  earth tunnel profiles: {tunnels.Values.Count(t => t.Part != 0)}, " +
            $"{tunnelTicks * 1000.0 / Stopwatch.Frequency:F1} ms; " +
            string.Join(", ", tunnels.Where(t => t.Value.Part != 0).Select(t => $"{t.Key:X8}:{t.Value.Part}")));
        var unplanar = shapeBoxes.Values.Sum(boxes => boxes.Count(box => box.Normal == Vector3.Zero));
        Console.WriteLine($"  portal planes: {shapeBoxes.Values.Sum(boxes => boxes.Count) - unplanar}, {unplanar} not planar");
        Console.WriteLine($"  planar patches: {patches.Values.Sum(p => p.Count)}, {patchTicks * 1000.0 / Stopwatch.Frequency:F1} ms");
        var bytes = PlacementBin.WriteAtomic(path, writer => Encode(writer, shapeBoxes, blocks, arches, tunnels, patches));
        blocks.Clear(); // the world's portals, no longer needed (issue #8044)
        return bytes;
    }

    internal static void Encode(BinaryWriter writer,
        SortedDictionary<uint, List<(ushort Id, Vector3 Min, Vector3 Max, Vector3 Normal, float Distance)>> shapeBoxes,
        SortedDictionary<uint, List<(ushort Cell, List<(ushort Polygon, ushort Other)> Portals)>> blocks,
        Dictionary<uint, EnvCellArches.Arch>? arches = null,
        Dictionary<uint, EnvCellTunnels.Tunnel>? tunnels = null,
        Dictionary<uint, List<EnvCellPatches.Patch>>? patches = null)
    {
        writer.Write("ACEP"u8.ToArray());
        writer.Write(Version);
        writer.Write((uint)shapeBoxes.Count);
        writer.Write((uint)blocks.Count);
        foreach (var (shapeKey, boxes) in shapeBoxes)
        {
            writer.Write(shapeKey);
            writer.Write((ushort)boxes.Count);
            foreach (var (id, min, max, normal, distance) in boxes)
            {
                writer.Write(id);
                writer.Write(min.X); writer.Write(min.Y); writer.Write(min.Z);
                writer.Write(max.X); writer.Write(max.Y); writer.Write(max.Z);
                writer.Write(normal.X); writer.Write(normal.Y); writer.Write(normal.Z);
                writer.Write(distance);
            }
            EnvCellArches.Encode(writer, arches?.GetValueOrDefault(shapeKey));
            writer.Write((byte)0); // no regions: the runtime derives them from the patches
            var tunnel = tunnels?.GetValueOrDefault(shapeKey);
            // Structure portals can be unused by every placement of this shape.
            // Only mark openings with a box in this sidecar, matching the reader contract.
            if (tunnel is not null)
                tunnel = tunnel with { Openings = tunnel.Openings.Where(id => boxes.Any(box => box.Id == id)).ToArray() };
            EnvCellTunnels.Encode(writer, tunnel);
            EnvCellPatches.Encode(writer, patches?.GetValueOrDefault(shapeKey));
        }
        const int TableEntryBytes = 2 + 4 + 8;
        long offset = writer.BaseStream.Position + (long)blocks.Count * TableEntryBytes;
        foreach (var (word, cells) in blocks)
        {
            writer.Write((ushort)word);
            writer.Write((uint)cells.Count);
            writer.Write((ulong)offset);
            offset += cells.Sum(cell => 3 + 4 * Math.Min(cell.Portals.Count, byte.MaxValue));
        }
        foreach (var cells in blocks.Values)
        {
            foreach (var (cell, portals) in cells)
            {
                writer.Write(cell);
                writer.Write((byte)Math.Min(portals.Count, byte.MaxValue));
                foreach (var (polygon, other) in portals.Take(byte.MaxValue))
                {
                    writer.Write(polygon);
                    writer.Write(other);
                }
            }
        }
    }

    private static (Vector3 Min, Vector3 Max)? PolygonBox(DatCellStruct cs, ushort polygonId)
    {
        if (!cs.Polygons.TryGetValue(polygonId, out var polygon) || polygon.VertexIds.Count < 3) return null;
        var min = new Vector3(float.MaxValue);
        var max = new Vector3(float.MinValue);
        foreach (var id in polygon.VertexIds)
        {
            if (!cs.VertexArray.Vertices.TryGetValue((ushort)id, out var vertex)) return null;
            min = Vector3.Min(min, vertex.Origin);
            max = Vector3.Max(max, vertex.Origin);
        }
        return (min, max);
    }

    /// <summary>The polygon's plane (Newell's normal, in its winding), or null when it is degenerate or a
    /// vertex lies farther than PlanarTolerance off it.</summary>
    internal static (Vector3 Normal, float Distance)? PolygonPlane(DatCellStruct cs, ushort polygonId)
    {
        if (!cs.Polygons.TryGetValue(polygonId, out var polygon) || polygon.VertexIds.Count < 3) return null;
        var points = new List<Vector3>(polygon.VertexIds.Count);
        foreach (var id in polygon.VertexIds)
        {
            if (!cs.VertexArray.Vertices.TryGetValue((ushort)id, out var vertex)) return null;
            points.Add(vertex.Origin);
        }
        var sum = Vector3.Zero;
        var centre = Vector3.Zero;
        for (int i = 0; i < points.Count; i++)
        {
            var a = points[i];
            var b = points[(i + 1) % points.Count];
            sum += new Vector3((a.Y - b.Y) * (a.Z + b.Z), (a.Z - b.Z) * (a.X + b.X), (a.X - b.X) * (a.Y + b.Y));
            centre += a;
        }
        if (sum.Length() < 1e-6f) return null;
        var normal = Vector3.Normalize(sum);
        var distance = Vector3.Dot(normal, centre / points.Count);
        if (points.Any(point => MathF.Abs(Vector3.Dot(normal, point) - distance) > PlanarTolerance)) return null;
        return (normal, distance);
    }
}
