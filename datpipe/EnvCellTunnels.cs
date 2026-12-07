using System.Numerics;

using DatPipe.Dat;

namespace DatPipe;

// Profile recognition, not a shape-id registry. Geometry remains install-local;
// the product ships the independently authored style pieces that these fit.
internal static class EnvCellTunnels
{
    internal sealed record Tunnel(byte Part, ushort[] MaskSlots, ushort[] Openings);
    private sealed record Opening(ushort Id, Vector3 Center);

    private static Vector3 Ue(Vector3 p) => new(p.X, -p.Y, p.Z);
    private static float HalfWidth(float z) => z <= 2.1f ? 2.3f + z * (.36667f / 2.1f) :
        z <= 3.1f ? 2.66667f - (z - 2.1f) * .36377f : 2.3029f - (z - 3.1f) * (.8529f / .65f);

    private static Vector3[]? Points(DatCellStruct cell, ushort id)
    {
        if (!cell.Polygons.TryGetValue(id, out var polygon) || polygon.VertexIds.Count < 3) return null;
        var result = new List<Vector3>();
        foreach (var index in polygon.VertexIds)
        {
            if (!cell.VertexArray.Vertices.TryGetValue((ushort)index, out var vertex)) return null;
            result.Add(Ue(vertex.Origin));
        }
        return result.ToArray();
    }

    private static Opening? ReadOpening(DatCellStruct cell, ushort id)
    {
        if (Points(cell, id) is not { Length: >= 8 } points) return null;
        var min = points.Aggregate(Vector3.Min);
        var max = points.Aggregate(Vector3.Max);
        var alongY = max.X - min.X < .005f;
        if (!alongY && max.Y - min.Y > .005f) return null;
        var center = (min + max) / 2;
        center.Z = min.Z;
        if (MathF.Abs(min.Z) > .005f || MathF.Abs(max.Z - 3.75f) > .01f) return null;
        float Along(Vector3 p) => alongY ? p.Y - center.Y : p.X - center.X;
        if (points.Any(p => p.Z < -.005f || p.Z > 3.755f ||
            (p.Z > .005f && p.Z < 3.745f
                ? MathF.Abs(MathF.Abs(Along(p)) - HalfWidth(p.Z)) > .015f
                : MathF.Abs(Along(p)) > HalfWidth(p.Z) + .015f))) return null;
        // Every corner of the native profile must exist; an equal bounding box
        // on a rectangular or differently cut doorway is not the same opening.
        foreach (var z in new[] { 0f, 2.1f, 3.1f, 3.75f })
        foreach (var sign in new[] { -1f, 1f })
            if (!points.Any(p => MathF.Abs(p.Z - z) < .015f &&
                MathF.Abs(Along(p) - sign * HalfWidth(z)) < .015f)) return null;
        return new Opening(id, center);
    }

    internal static Tunnel Analyze(DatCellStruct cell)
    {
        var openings = cell.Portals.Select(id => ReadOpening(cell, id)).OfType<Opening>().ToArray();
        var ids = openings.Select(o => o.Id).Order().ToArray();
        Tunnel Native() => new(0, Array.Empty<ushort>(), ids);
        if (openings.Length != 2 || cell.Portals.Count != 2) return Native();
        bool Pair(Vector3 a, Vector3 b) =>
            (Vector3.Distance(openings[0].Center, a) < .03f && Vector3.Distance(openings[1].Center, b) < .03f) ||
            (Vector3.Distance(openings[1].Center, a) < .03f && Vector3.Distance(openings[0].Center, b) < .03f);
        byte part = Pair(new(-3.02f, 0, 0), new(0, 3.02f, 0)) ? (byte)1 :
            Pair(new(-5, 0, 0), new(-3.02f, 0, 0)) ? (byte)2 :
            Pair(new(0, 3.02f, 0), new(0, 5, 0)) ? (byte)3 :
            Pair(new(0, -5, 0), new(0, 5, 0)) ? (byte)4 : (byte)0;
        if (part == 0) return Native();
        var masks = new HashSet<ushort>();
        var hasFloor = false;
        foreach (var (id, polygon) in cell.Polygons)
        {
            var faces = Exporter.CellDrawFaces(polygon).ToArray();
            if (faces.Length == 0) continue;
            if (Points(cell, id) is not { } points) return Native();
            var floor = points.All(p => MathF.Abs(p.Z) < .005f);
            hasFloor |= floor;
            foreach (var p in points)
            {
                if (p.Z < -.005f || p.Z > 3.755f) return Native();
                float q;
                switch (part)
                {
                    case 1:
                        if (p.X < -3.05f || p.Y > 3.05f) return Native();
                        q = new Vector2(p.X + 3.02f, p.Y - 3.02f).Length() - 3.02f;
                        break;
                    case 2:
                        if (p.X < -5.01f || p.X > -2.99f) return Native();
                        q = p.Y; break;
                    case 3:
                        if (p.Y < 2.99f || p.Y > 5.01f) return Native();
                        q = p.X; break;
                    default:
                        if (MathF.Abs(p.Y) > 5.01f) return Native();
                        q = p.X; break;
                }
                var width = HalfWidth(p.Z);
                if (MathF.Abs(q) > width + .04f ||
                    (!floor && p.Z < 3.745f && MathF.Abs(MathF.Abs(q) - width) > .04f)) return Native();
            }
            foreach (var face in faces)
                masks.Add((ushort)(face == Exporter.PolygonDrawFace.Negative ? polygon.NegSurface : polygon.PosSurface));
        }
        return hasFloor && masks.Count > 0 && masks.Count <= 16 ? new(part, masks.Order().ToArray(), ids) : Native();
    }

    internal static void Encode(BinaryWriter writer, Tunnel? tunnel)
    {
        writer.Write(tunnel?.Part ?? (byte)0);
        writer.Write((byte)(tunnel?.MaskSlots.Length ?? 0));
        if (tunnel is not null) foreach (var slot in tunnel.MaskSlots) writer.Write(slot);
        writer.Write((byte)(tunnel?.Openings.Length ?? 0));
        if (tunnel is not null) foreach (var id in tunnel.Openings) writer.Write(id);
    }
}
