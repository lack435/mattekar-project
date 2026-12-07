using System.Numerics;

using DatPipe.Dat;

namespace DatPipe;

// Install-local planar regions. No native geometry is included in authored art payloads.
// Keep each convex drawable polygon, rather than filling a hull across stairs or holes.
internal static class EnvCellPatches
{
    internal sealed record Patch(ushort Slot, Vector3 Normal, float Distance, Vector2[] Outline);

    internal static Vector3 Along(Vector3 normal) => MathF.Abs(normal.Z) > .999f
        ? Vector3.Normalize(Vector3.UnitX - normal * normal.X) : Vector3.Normalize(Vector3.Cross(Vector3.UnitZ, normal));

    internal static List<Patch> Analyze(DatCellStruct cell)
    {
        var result = new List<Patch>();
        var unsupported = new HashSet<ushort>();
        foreach (var polygon in cell.Polygons.OrderBy(p => p.Key).Select(p => p.Value))
        {
            var points = polygon.VertexIds.Select(id => cell.VertexArray.Vertices.TryGetValue((ushort)id, out var vertex)
                ? vertex.Origin : new Vector3(float.NaN)).ToArray();
            foreach (var face in Exporter.CellDrawFaces(polygon))
            {
                bool negative = face == Exporter.PolygonDrawFace.Negative;
                ushort slot = (ushort)(negative ? polygon.NegSurface : polygon.PosSurface);
                var patches = AnalyzeFace(slot, points, negative);
                if (patches is null) unsupported.Add(slot);
                else result.AddRange(patches);
            }
        }
        // A runtime material mask must cover every drawable face of that slot.
        return result.Where(p => !unsupported.Contains(p.Slot)).ToList();
    }

    private static List<Patch>? AnalyzeFace(ushort slot, Vector3[] points, bool negative)
    {
        var oriented = negative ? points.Reverse().ToArray() : points;
        var planar = AnalyzePolygon(slot, oriented);
        if (planar is not null) return new() { planar };
        if (points.Length < 4 || points.Length > 32) return null;

        // Small native wall warps need their actual fan, not a flattened replacement.
        // Keep the original anchor on negative faces too: reversing the whole polygon
        // would choose the other diagonal on a quad and change the surface.
        var triangles = new List<Patch>();
        for (int index = 1; index + 1 < points.Length; index++)
        {
            var (first, second, third) = Exporter.TriangleCorners(index, negative);
            var triangle = AnalyzePolygon(slot, new[] { points[first], points[second], points[third] });
            if (triangle is null) return null;
            triangles.Add(triangle);
        }
        var plane = triangles[0];
        if (points.Any(point => MathF.Abs(Vector3.Dot(plane.Normal, point) - plane.Distance) > .01f) ||
            triangles.Any(triangle => Vector3.Dot(plane.Normal, triangle.Normal) < .9999f)) return null;
        // Kit grids are phased from the cell origin. A tiny tilt far from that origin
        // can shift a paving joint appreciably, despite small geometric deviation.
        var along = Along(plane.Normal);
        var up = Vector3.Cross(plane.Normal, along);
        foreach (var triangle in triangles.Skip(1))
        {
            var otherAlong = Along(triangle.Normal);
            var alongDelta = otherAlong - along;
            var upDelta = Vector3.Cross(triangle.Normal, otherAlong) - up;
            if (points.Any(point => MathF.Abs(Vector3.Dot(point, alongDelta)) > .01f ||
                MathF.Abs(Vector3.Dot(point, upDelta)) > .01f)) return null;
        }
        // Projection is only a convexity check. Never fill a concave opening with a fan.
        var projected = oriented.Select(point => point - plane.Normal *
            (Vector3.Dot(plane.Normal, point) - plane.Distance)).ToArray();
        return AnalyzePolygon(slot, projected) is not null ? triangles : null;
    }

    internal static Patch? AnalyzePolygon(ushort slot, Vector3[] points)
    {
        if (points.Length < 3 || points.Length > 32 || points.Any(p =>
            !float.IsFinite(p.X + p.Y + p.Z) || MathF.Abs(p.X) > 100 || MathF.Abs(p.Y) > 100 || MathF.Abs(p.Z) > 100)) return null;
        Vector3 normal = Vector3.Zero;
        for (int i = 1; i + 1 < points.Length && normal.LengthSquared() < 1e-10f; i++)
            normal = Vector3.Cross(points[i] - points[0], points[i + 1] - points[0]);
        if (normal.LengthSquared() < 1e-10f) return null;
        normal = Vector3.Normalize(normal);
        float distance = Vector3.Dot(normal, points[0]);
        // Native corridor corners can differ by 0.4 mm on an otherwise planar wall.
        // Project that rounding error; visibly bent faces still stay unsupported.
        if (points.Any(p => MathF.Abs(Vector3.Dot(normal, p) - distance) > .0005f)) return null;
        Vector3 along = Along(normal), up = Vector3.Cross(normal, along);
        var outline = points.Select(p => new Vector2(Vector3.Dot(p, along), Vector3.Dot(p, up))).ToList();
        for (int i = outline.Count - 1; i >= 0 && outline.Count >= 3; i--)
        {
            int previous = (i + outline.Count - 1) % outline.Count, next = (i + 1) % outline.Count;
            var a = outline[i] - outline[previous]; var b = outline[next] - outline[i];
            if (a.LengthSquared() < 1e-10f || MathF.Abs(a.X * b.Y - a.Y * b.X) < 1e-7f) outline.RemoveAt(i);
        }
        if (outline.Count < 3) return null;
        for (int i = 0; i < outline.Count; i++)
        {
            var a = outline[(i + 1) % outline.Count] - outline[i];
            var b = outline[(i + 2) % outline.Count] - outline[(i + 1) % outline.Count];
            if (a.X * b.Y - a.Y * b.X <= 1e-7f) return null;
        }
        return new(slot, normal, distance, outline.ToArray());
    }

    internal static void Encode(BinaryWriter writer, IReadOnlyList<Patch>? patches)
    {
        writer.Write((ushort)(patches?.Count ?? 0));
        if (patches is null) return;
        foreach (var patch in patches)
        {
            writer.Write(patch.Slot);
            writer.Write(patch.Normal.X); writer.Write(patch.Normal.Y); writer.Write(patch.Normal.Z);
            writer.Write(patch.Distance); writer.Write((byte)patch.Outline.Length);
            foreach (var point in patch.Outline) { writer.Write(point.X); writer.Write(point.Y); }
        }
    }
}
