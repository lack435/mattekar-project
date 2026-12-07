using System.Numerics;

using DatPipe.Dat;

namespace DatPipe;

// Complete, paired portal outlines recognize the two authored kits. Split/corner mouths,
// different depths and shells containing other visible geometry deliberately stay native.
internal static class EnvCellArches
{
    internal sealed record Arch(byte Profile, Vector3 Center, Vector2 Normal, float Width,
        float Height, float Depth, ushort Floor, ushort[] StyleSlots, ushort[] MaskSlots);

    private sealed record Outline(Vector3 Center, Vector2 Normal, Vector2 Along,
        float Width, float Height, Vector3[] Points);

    internal static Arch? Analyze(DatCellStruct cell)
    {
        var outlines = new List<Outline>();
        foreach (var id in cell.Portals)
        {
            if (Points(cell, id) is not { } points || OutlineOf(points) is not { } outline) continue;
            outlines.Add(outline);
        }
        if (outlines.Count != 2) return null;
        var a = outlines[0];
        var b = outlines[1];
        if (MathF.Abs(Vector2.Dot(a.Normal, b.Normal)) < .999f ||
            MathF.Abs(a.Width - b.Width) > .02f || MathF.Abs(a.Height - b.Height) > .02f ||
            MathF.Abs(a.Center.Z - b.Center.Z) > .02f) return null;
        var delta = new Vector2(b.Center.X - a.Center.X, b.Center.Y - a.Center.Y);
        var depth = MathF.Abs(Vector2.Dot(delta, a.Normal));
        if (MathF.Abs(Vector2.Dot(delta, a.Along)) > .02f || depth < .1f) return null;
        byte profile = 0;
        if (MathF.Abs(a.Width - 8f) < .02f && MathF.Abs(depth - 3.93334f) < .02f) profile = 1;
        if (MathF.Abs(a.Width - 3.2f) < .02f && MathF.Abs(depth - 2.78128f) < .02f) profile = 2;
        if (profile == 0 || MathF.Abs(a.Height - 5f) > .02f) return null;
        var center = (a.Center + b.Center) / 2;
        var normal = Vector2.Normalize(delta);
        var along = new Vector2(-normal.Y, normal.X);
        var floor = new HashSet<ushort>();
        var style = new HashSet<ushort>();
        var mask = new HashSet<ushort>();
        float floorArea = 0;
        foreach (var (id, polygon) in cell.Polygons)
        {
            if (cell.Portals.Contains(id)) continue;
            var faces = Exporter.CellDrawFaces(polygon).ToArray();
            if (faces.Length == 0) continue;
            if (Points(cell, id) is not { } points) return null;
            var isFloor = points.All(p => MathF.Abs(p.Z - center.Z) < .02f);
            foreach (var p in points)
            {
                var relative = new Vector2(p.X - center.X, p.Y - center.Y);
                if (MathF.Abs(Vector2.Dot(relative, normal)) > depth / 2 + .02f) return null;
                var u = Vector2.Dot(relative, along);
                if (isFloor)
                {
                    if (MathF.Abs(u) > a.Width / 2 + .02f) return null;
                }
                else if (!OnCurve(u, p.Z - center.Z, a.Width / 2, a.Height)) return null;
            }
            if (isFloor)
            {
                for (int i = 1; i + 1 < points.Length; i++)
                    floorArea += Vector3.Cross(points[i] - points[0], points[i + 1] - points[0]).Length() / 2;
            }
            foreach (var face in faces)
            {
                var slot = (ushort)(face == Exporter.PolygonDrawFace.Negative ? polygon.NegSurface : polygon.PosSurface);
                if (isFloor) floor.Add(slot);
                else
                {
                    mask.Add(slot);
                    if (points.Any(p => p.Z - center.Z < a.Height * .5f)) style.Add(slot);
                }
            }
        }
        if (floor.Count != 1 || style.Count == 0 || mask.Count == 0 || mask.Overlaps(floor) ||
            MathF.Abs(floorArea - a.Width * depth) > .02f * a.Width * depth) return null;
        return new Arch(profile, center, normal, a.Width, a.Height, depth, floor.Single(),
            style.Order().ToArray(), mask.Order().ToArray());
    }

    private static bool OnCurve(float u, float z, float radius, float height)
    {
        if (z < -.02f || z > height + .02f) return false;
        var distance = u * u / (radius * radius) + z * z / (height * height);
        return MathF.Abs(distance - 1) < .025f;
    }

    private static Outline? OutlineOf(Vector3[] points)
    {
        if (points.Length < 9) return null;
        var vector = Vector3.Zero;
        for (int i = 1; i + 1 < points.Length; i++)
            vector += Vector3.Cross(points[i] - points[0], points[i + 1] - points[0]);
        if (vector.Length() < .01f) return null;
        vector = Vector3.Normalize(vector);
        if (MathF.Abs(vector.Z) > .001f) return null;
        var normal = Vector2.Normalize(new Vector2(vector.X, vector.Y));
        var along = new Vector2(-normal.Y, normal.X);
        var coordinates = points.Select(p => Vector2.Dot(new Vector2(p.X, p.Y), along)).ToArray();
        var min = coordinates.Min();
        var max = coordinates.Max();
        var bottom = points.Min(p => p.Z);
        var height = points.Max(p => p.Z) - bottom;
        if (height < .1f || max - min < .1f) return null;
        var middle = (min + max) / 2;
        var plane = Vector2.Dot(new Vector2(points[0].X, points[0].Y), normal);
        var center = new Vector3(normal * plane + along * middle, bottom);
        if (points.Any(p => MathF.Abs(Vector2.Dot(new Vector2(p.X, p.Y), normal) - plane) > .01f ||
            !OnCurve(Vector2.Dot(new Vector2(p.X, p.Y), along) - middle, p.Z - bottom, (max - min) / 2, height))) return null;
        return new Outline(center, normal, along, max - min, height, points);
    }

    private static Vector3[]? Points(DatCellStruct cell, ushort id)
    {
        if (!cell.Polygons.TryGetValue(id, out var polygon) || polygon.VertexIds.Count < 3) return null;
        var points = new List<Vector3>();
        foreach (var vertexId in polygon.VertexIds)
        {
            if (!cell.VertexArray.Vertices.TryGetValue((ushort)vertexId, out var vertex)) return null;
            points.Add(vertex.Origin);
        }
        return points.ToArray();
    }

    internal static void Encode(BinaryWriter writer, Arch? arch)
    {
        writer.Write(arch?.Profile ?? (byte)0);
        if (arch is null) return;
        writer.Write(arch.Center.X); writer.Write(arch.Center.Y); writer.Write(arch.Center.Z);
        writer.Write(arch.Normal.X); writer.Write(arch.Normal.Y);
        writer.Write(arch.Width); writer.Write(arch.Height); writer.Write(arch.Depth);
        writer.Write(arch.Floor);
        writer.Write((byte)arch.StyleSlots.Length);
        foreach (var slot in arch.StyleSlots) writer.Write(slot);
        writer.Write((byte)arch.MaskSlots.Length);
        foreach (var slot in arch.MaskSlots) writer.Write(slot);
    }
}
