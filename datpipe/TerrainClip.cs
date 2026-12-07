using Clipper2Lib;
using LibTessDotNet;

namespace DatPipe;

/// <summary>
/// Exact geometric terrain cutout (ADR 0003). A surface building's floor is coplanar
/// with the landscape pad; drawing both z-fights and (from an open doorway) shows the seam. Rather than a
/// per-pixel material mask (which wanders a few cm around the authored floor edge and z-fights at open
/// thresholds), we CLIP the terrain to the building floor outline: the grass region = the block's 8x8
/// heightmesh MINUS the union of the floor footprints, computed in 2D and triangulated. The building's own
/// floor mesh fills the hole, meeting the grass exactly coplanar at the authored edge -- no z-fight, no
/// lip, no seam, at any wall angle.
///
/// This does the 2D computational geometry only (Clipper2 union/difference + LibTessDotNet triangulation),
/// emitting the grass triangles as 2D (landblock-local metres). The runtime reconstructs each vertex's
/// height / normal / UV from its OWN heightmesh corner data (no terrain-math duplication, no lighting
/// seam). Clipping per SPLIT-triangle (not per cell) keeps every output triangle inside one planar half
/// of a cell, so the runtime's per-vertex height is exact.
/// </summary>
internal static class TerrainClip
{
    private const int CellDim = 8;          // land cells per landblock side
    private const double CellSizeM = 24.0;  // metres per cell
    private const int Precision = 4;        // Clipper decimal precision (0.1 mm) -- near-exact vector edges

    private static PathD Tri(PointD a, PointD b, PointD c) => new() { a, b, c };

    /// <summary>Signed area (shoelace) of a 2D polygon; &gt; 0 is CCW.</summary>
    private static double SignedArea(PathD p)
    {
        double a = 0;
        for (int i = 0; i < p.Count; i++)
        {
            var c = p[i]; var n = p[(i + 1) % p.Count];
            a += c.x * n.y - n.x * c.y;
        }
        return a * 0.5;
    }

    /// <summary>Union the building floor triangles (2D landblock-local metres) into the footprint polygon
    /// set (outers + holes), or empty if there are none. Each input triangle is oriented CCW first: a
    /// floor mesh can project triangles with either winding (the source poly winding is not guaranteed),
    /// and a CW triangle would SUBTRACT under NonZero, punching a hole in the footprint (grass leaking
    /// through the floor). Normalising orientation makes every triangle additive.</summary>
    public static PathsD BuildFootprint(List<PathD> floorTris)
    {
        if (floorTris.Count == 0) return new PathsD();
        var subj = new PathsD();
        foreach (var t in floorTris)
        {
            if (SignedArea(t) < 0) { var r = new PathD(t); r.Reverse(); subj.Add(r); }
            else subj.Add(t);
        }
        var c = new ClipperD(Precision);
        c.AddSubject(subj);
        var sol = new PathsD();
        c.Execute(ClipType.Union, FillRule.NonZero, sol);
        return sol;
    }

    /// <summary>The block's grass triangles (flattened x0,y0,x1,y1,x2,y2 ... in landblock-local metres):
    /// each of the 128 heightmesh split-triangles minus the footprint, triangulated. A split-tri that the
    /// footprint fully covers is dropped; one it doesn't touch is emitted whole.</summary>
    public static List<float> ClipBlock(int lbX, int lbY, PathsD footprint)
    {
        var outTris = new List<float>();
        for (int X = 0; X < CellDim; X++)
            for (int Y = 0; Y < CellDim; Y++)
            {
                double cx0 = X * CellSizeM, cy0 = Y * CellSizeM, cx1 = (X + 1) * CellSizeM, cy1 = (Y + 1) * CellSizeM;
                var ll = new PointD(cx0, cy0); var lr = new PointD(cx1, cy0);
                var tl = new PointD(cx0, cy1); var tr = new PointD(cx1, cy1);
                PathD[] splitTris = !LandSplit.CutsSouthWestToNorthEast(lbX, lbY, X, Y)
                    ? new[] { Tri(ll, lr, tl), Tri(lr, tr, tl) }   // NW-SE
                    : new[] { Tri(ll, lr, tr), Tri(tl, ll, tr) };  // NE-SW
                foreach (var st in splitTris)
                {
                    // Terrain split-tri MINUS the footprint. Fully outside -> returns the tri; fully under a
                    // building -> empty (dropped); boundary -> the clipped polygon(s), retriangulated.
                    var c = new ClipperD(Precision);
                    c.AddSubject(new PathsD { st });
                    c.AddClip(footprint);
                    var diff = new PathsD();
                    c.Execute(ClipType.Difference, FillRule.NonZero, diff);
                    if (diff.Count == 0) continue;
                    Triangulate(diff, outTris);
                }
            }
        return outTris;
    }

    private static void EmitTri(PathD t, List<float> outTris)
    {
        foreach (var p in t) { outTris.Add((float)p.x); outTris.Add((float)p.y); }
    }

    /// <summary>Triangulate a clipped region (outer contours + holes, Clipper-oriented) into the output
    /// triangle list via LibTessDotNet (positive winding = the kept region).</summary>
    private static void Triangulate(PathsD paths, List<float> outTris)
    {
        // A single triangle (the common "fully outside" case Difference returns) needs no tessellation.
        if (paths.Count == 1 && paths[0].Count == 3) { EmitTri(paths[0], outTris); return; }
        var tess = new Tess();
        int contours = 0;
        foreach (var p in paths)
        {
            if (p.Count < 3) continue;
            var cv = new ContourVertex[p.Count];
            for (int i = 0; i < p.Count; i++)
                cv[i] = new ContourVertex { Position = new Vec3 { X = (float)p[i].x, Y = (float)p[i].y, Z = 0f } };
            tess.AddContour(cv, ContourOrientation.Original);
            contours++;
        }
        if (contours == 0) return;
        tess.Tessellate(WindingRule.Positive, ElementType.Polygons, 3);
        for (int e = 0; e < tess.ElementCount; e++)
        {
            int i0 = tess.Elements[e * 3], i1 = tess.Elements[e * 3 + 1], i2 = tess.Elements[e * 3 + 2];
            if (i0 == Tess.Undef || i1 == Tess.Undef || i2 == Tess.Undef) continue; // skip only this element
            foreach (int idx in stackalloc[] { i0, i1, i2 })
            {
                var v = tess.Vertices[idx].Position;
                outTris.Add(v.X); outTris.Add(v.Y);
            }
        }
    }
}
