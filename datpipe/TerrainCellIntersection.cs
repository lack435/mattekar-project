using System.Numerics;
using Clipper2Lib;

namespace DatPipe;

/// <summary>Intersect the terrain with a closed interior cell, including its portal faces.
/// AC cell polygons face inward: projected faces below the terrain add at floors and subtract
/// at ceilings. Positive winding therefore selects exactly the terrain inside the cell volume.
/// A buried room cancels out; a descending entrance does not. Work per terrain split so sloping
/// ground uses the same planes as the runtime, rather than a centroid or bilinear approximation.</summary>
internal static class TerrainCellIntersection
{
    internal static PathsD Build(Vector3[] triangles, int lbX, int lbY,
        Func<float, float, float> terrainHeight)
    {
        var result = new PathsD();
        if (triangles.Length == 0) return result;
        float minX = triangles.Min(v => v.X), maxX = triangles.Max(v => v.X);
        float minY = triangles.Min(v => v.Y), maxY = triangles.Max(v => v.Y);
        if (maxX <= 0 || maxY <= 0 || minX >= 192 || minY >= 192) return result;
        int firstX = Math.Clamp((int)MathF.Floor(minX / 24), 0, 7);
        int lastX = Math.Clamp((int)MathF.Floor(maxX / 24), 0, 7);
        int firstY = Math.Clamp((int)MathF.Floor(minY / 24), 0, 7);
        int lastY = Math.Clamp((int)MathF.Floor(maxY / 24), 0, 7);
        for (int x = firstX; x <= lastX; x++)
        for (int y = firstY; y <= lastY; y++)
        {
            Vector3 Corner(int dx, int dy)
            {
                float px = (x + dx) * 24, py = (y + dy) * 24;
                return new Vector3(px, py, terrainHeight(px, py));
            }
            var ll = Corner(0, 0); var lr = Corner(1, 0);
            var tl = Corner(0, 1); var tr = Corner(1, 1);
            if (!LandSplit.CutsSouthWestToNorthEast(lbX, lbY, x, y))
            {
                AddSplit(triangles, ll, lr, tl, result);
                AddSplit(triangles, lr, tr, tl, result);
            }
            else
            {
                AddSplit(triangles, ll, lr, tr, result);
                AddSplit(triangles, tl, ll, tr, result);
            }
        }
        return Clipper.Union(result, new PathsD(), FillRule.NonZero, 4);
    }

    private static void AddSplit(Vector3[] triangles, Vector3 a, Vector3 b, Vector3 c, PathsD result)
    {
        var normal = Vector3.Cross(b - a, c - a);
        var below = new PathsD();
        for (int i = 0; i + 2 < triangles.Length; i += 3)
        {
            // Sutherland-Hodgman against the terrain plane. Preserve source winding:
            // normalising every projected triangle would also cut above basement ceilings.
            var polygon = new PathD();
            var previous = triangles[i + 2];
            double previousDistance = Vector3.Dot(previous - a, normal);
            for (int j = 0; j < 3; j++)
            {
                var current = triangles[i + j];
                double distance = Vector3.Dot(current - a, normal);
                if ((distance <= 0) != (previousDistance <= 0))
                {
                    double t = previousDistance / (previousDistance - distance);
                    polygon.Add(new PointD(previous.X + (current.X - previous.X) * t,
                        previous.Y + (current.Y - previous.Y) * t));
                }
                if (distance <= 0) polygon.Add(new PointD(current.X, current.Y));
                previous = current;
                previousDistance = distance;
            }
            if (polygon.Count >= 3) below.Add(polygon);
        }
        var section = Clipper.Union(below, new PathsD(), FillRule.Positive, 4);
        var split = new PathsD { new() { new(a.X, a.Y), new(b.X, b.Y), new(c.X, c.Y) } };
        result.AddRange(Clipper.Intersect(section, split, FillRule.NonZero, 4));
    }
}
