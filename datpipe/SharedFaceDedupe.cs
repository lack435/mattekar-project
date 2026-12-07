using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Numerics;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Adjacent EnvCells each carry the FULL wall quad they share, so the wall between two cells is
/// authored twice -- once per cell, facing into its own room. Placed, the two copies land on
/// bit-identical corners.
///
/// Retail draws both and does not visibly fight, and NOT because it culls: the live client sets
/// D3DRS_CULLMODE once to D3DCULL_NONE and never changes it, with DEPTHTEST_LESSEQUAL and zero depth
/// bias (re/offsets/render-depth-state.md). It gets away with it because its depth buffer is
/// D3DFMT_D24S8: the two copies land 0-25 um apart in depth (measured live, issue #1425; exactly
/// tied when the placements share a rotation), which is under one D24 LSB at 10 m, so the whole
/// face resolves to one consistent winner every frame. UE's float32 reversed-Z quantum at the
/// same distance is ~0.9 um, so the same difference is 0-25 LSB: resolved on part of the face,
/// tied on the rest, and the split moves with the view matrix.
///
/// Enabling backface culling would "fix" it while diverging from retail, and AC never enforced a
/// winding convention, so it would also punch holes. This class was written for a different fix,
/// now retired: stop authoring the duplicate, on the theory that one of each coincident pair is
/// redundant because the survivor is rendered two-sided and already serves both rooms.
///
/// SCOPE. A face is dropped only when another coplanar face from a different cell covers ALL of it,
/// compared by AREA rather than by vertex list. Equal coverage is the plain duplicate (one survives,
/// chosen by lowest (cell, polygon) so the result is stable across runs). Strict containment is the
/// same wall authored at two different ceiling heights -- adjacent rooms 4 m and 6 m tall share the
/// plane between them, the taller face covers every square metre of the shorter, and only the shorter
/// is redundant. There the CONTAINER survives whatever its cell id, or the drop would leave a hole.
///
/// Pairs that overlap where NEITHER contains the other are counted and left alone: the survivor would
/// not reach the rest, so removing either one holes the wall. Fixing those needs geometry splitting,
/// which is only worth it against a measured population.
///
/// Faces that merely touch along an edge are not overlaps. Tiled floors and ceilings share edges
/// everywhere -- a first pass that counted edge contacts reported 1,858 "overlaps" in one dungeon
/// landblock where the real number was 10.
/// </summary>
internal static class SharedFaceDedupe
{
    /// <summary>One placed, drawable face in LANDBLOCK-local metres (the cell frame already applied).</summary>
    internal readonly record struct PlacedFace(ushort CellIdx, ushort PolygonId, Vector3[] Verts);

    /// <summary>What a dedupe pass found, for the export summary and for tests.</summary>
    internal sealed class Plan
    {
        /// <summary>cell index -> polygon ids that cell must NOT emit.</summary>
        public readonly SortedDictionary<ushort, SortedSet<ushort>> Drops = new();
        /// <summary>Faces dropped because a face that covers ALL of them survives elsewhere.</summary>
        public int DroppedFaces;
        /// <summary>Coincident groups found (each keeps exactly one face).</summary>
        public int CoincidentGroups;
        /// <summary>Coincident groups whose members all belong to ONE cell (left alone; a shape-level
        /// duplicate would have to be fixed in the shape, not per placement).</summary>
        public int IntraCellGroups;
        /// <summary>Faces dropped because another coplanar face strictly CONTAINS them (adjacent rooms
        /// with different ceiling heights share a wall plane; the taller wall covers the shorter).</summary>
        public int ContainedFaces;
        /// <summary>Drops the geometry allowed but RESIDENCY refused: the survivor is not streamed
        /// everywhere the dropped face is, so removing it would leave a hole from some viewpoint.</summary>
        public int ResidencyBlocked;
        /// <summary>Coplanar pairs that overlap but where neither contains the other. Left alone --
        /// dropping either would leave the part the survivor does not reach as a hole. Reported so a
        /// real population can be sized before anyone tries to split geometry for it.</summary>
        public int PartialOverlaps;
        /// <summary>Cross-cell coplanar pairs that the SHIPPED runtime fix -- the inward shrink of each
        /// shell toward its own mesh-bounds centre (ac.EnvCellDepthNudgeMm) -- separates the right way
        /// round: the two cells' bounds centres straddle the shared plane, so each room's copy moves
        /// toward that room and is the nearer one from inside it.</summary>
        public int NudgeSeparates;
        /// <summary>...and pairs where both bounds centres land on the SAME side of the shared plane, so
        /// both copies move the same way and the cell on the far side is pushed INTO its neighbour
        /// instead of into itself. That is the concave / multi-room cell whose bounds centre lies
        /// across a wall from part of its own volume.</summary>
        public int NudgeMisorders;
        /// <summary>Pairs the shrink barely moves apart at all: the two displacements nearly cancel, so
        /// the separation stays under the float rounding it exists to dominate (measured 0-25 um, see
        /// MinSeparationMmPerMm) and the pair keeps fighting. Ordering is irrelevant when there is nothing
        /// to order.</summary>
        public int NudgeUnderSeparated;
        /// <summary>The same verdict for the ALTERNATIVE separation: a per-vertex inward inset baked
        /// into the shape, each vertex moved along its own area-weighted vertex normal. The direction
        /// is local to the surface instead of coming from a global pivot, so a concave cell cannot
        /// invert it -- a pair separates the right way iff the two copies' face normals are
        /// ANTIPARALLEL, which is a property of the shared wall and not of either room's shape.</summary>
        public int InsetSeparates;
        public int InsetMisorders;
        /// <summary>...and the same separation floor. An inset moves every wall by roughly the inset
        /// regardless of room size, where the shrink scales with 1/radius, so a large hall is the case
        /// where the two should diverge.</summary>
        public int InsetUnderSeparated;

        public bool IsEmpty => DroppedFaces == 0;
        /// <summary>One line per cross-cell coplanar pair (cells, polygons, plane), for the
        /// single-landblock audit listing -- so a live probe can be pointed at a real pair.</summary>
        public readonly List<string> Pairs = new();
    }

    /// <summary>
    /// Below this the two faces merely touch along an edge or a corner. Tiled floors and ceilings share
    /// edges everywhere, and counting those as overlaps buries the real cases (measured: 518 edge
    /// contacts against 10 genuine overlaps in one dungeon landblock).
    /// </summary>
    private const double MinOverlapAreaM2 = 1e-3;

    /// <summary>A face's area is covered to within this fraction before it counts as contained.</summary>
    private const double ContainmentEpsilon = 1e-3;

    /// <summary>Areas this close are the same face for tie-break purposes -- floating-point noise
    /// only, never a real size difference, so the id order can never discard real coverage.</summary>
    private const double AreaTieRelative = 1e-9;

    /// <summary>Heuristic floor for "still fighting". The raw depth difference between the two copies
    /// was MEASURED live (ac.EnvCellDepthProbe, issue #1425) at 0-25 um for rotated placements at
    /// 11-19 m and exactly 0 for same-rotation placements -- not the 0.1 mm this constant was first
    /// written against. 0.1 mm per mm of cvar keeps a 4x margin over the worst case at the default
    /// 0.3 mm; it is a distance-dependent heuristic, not a depth bound. The runtime also has a hard
    /// floor the audit cannot see: below ~0.2 mm same-mesh placements stop separating on the GPU.</summary>
    private const float MinSeparationMmPerMm = 0.1f;

    /// <summary>What ac.EnvCellDepthNudgeMm shrinks one placed cell about: the baked mesh's bounds
    /// centre, placed, and UE's bounding-SPHERE radius (max distance from that centre to a vertex).</summary>
    internal readonly record struct CellShrink(Vector3 Centre, float Radius);

    // --- 2D coverage, for the containment rule -------------------------------------------------
    // Two coplanar faces are compared by AREA, not by vertex list, because adjacent rooms author the
    // wall between them at their own ceiling heights: same plane, same width, one 4 m tall and one
    // 6 m tall. The vertex sets differ, so the exact-match rule never sees them, but the taller face
    // covers every square metre of the shorter one and the shorter one is pure duplicate.

    /// <summary>Drop the dominant axis so a planar face becomes a 2D polygon.</summary>
    private static (double X, double Y)[] Project(IReadOnlyList<Vector3> verts, Vector3 normal)
    {
        var ax = MathF.Abs(normal.X);
        var ay = MathF.Abs(normal.Y);
        var az = MathF.Abs(normal.Z);
        var result = new (double, double)[verts.Count];
        for (var i = 0; i < verts.Count; i++)
        {
            var v = verts[i];
            result[i] = az >= ax && az >= ay ? (v.X, v.Y)
                : (ax >= ay ? (v.Y, v.Z) : (v.X, v.Z));
        }
        return result;
    }

    private static double SignedArea((double X, double Y)[] poly)
    {
        double s = 0;
        for (var i = 0; i < poly.Length; i++)
        {
            var (x1, y1) = poly[i];
            var (x2, y2) = poly[(i + 1) % poly.Length];
            s += x1 * y2 - x2 * y1;
        }
        return s / 2.0;
    }

    /// <summary>Sutherland-Hodgman needs a CONVEX clipper; an authored AC face is normally a convex
    /// quad, but a concave one must fall back to the exact-match rule rather than be clipped wrong.</summary>
    private static bool IsConvex((double X, double Y)[] poly)
    {
        if (poly.Length < 3) return false;
        var sign = 0;
        for (var i = 0; i < poly.Length; i++)
        {
            var (ax, ay) = poly[i];
            var (bx, by) = poly[(i + 1) % poly.Length];
            var (cx, cy) = poly[(i + 2) % poly.Length];
            var cross = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
            if (Math.Abs(cross) < 1e-12) continue;   // collinear vertices are fine
            var s = Math.Sign(cross);
            if (sign == 0) sign = s;
            else if (s != sign) return false;
        }
        return sign != 0;
    }

    /// <summary>Area of the intersection of two convex polygons (Sutherland-Hodgman + shoelace).</summary>
    private static double OverlapArea((double X, double Y)[] subject, (double X, double Y)[] clipper)
    {
        var clip = SignedArea(clipper) > 0 ? clipper : clipper.Reverse().ToArray();
        var output = subject.ToList();
        for (var i = 0; i < clip.Length && output.Count > 0; i++)
        {
            var (ax, ay) = clip[i];
            var (bx, by) = clip[(i + 1) % clip.Length];
            static double Side(double ax, double ay, double bx, double by, (double X, double Y) p)
                => (bx - ax) * (p.Y - ay) - (by - ay) * (p.X - ax);
            var input = output;
            output = new List<(double X, double Y)>();
            for (var j = 0; j < input.Count; j++)
            {
                var cur = input[j];
                var prv = input[(j - 1 + input.Count) % input.Count];
                var dCur = Side(ax, ay, bx, by, cur);
                var dPrv = Side(ax, ay, bx, by, prv);
                if (dCur >= 0)
                {
                    if (dPrv < 0)
                    {
                        var t = dPrv / (dPrv - dCur);
                        output.Add((prv.X + t * (cur.X - prv.X), prv.Y + t * (cur.Y - prv.Y)));
                    }
                    output.Add(cur);
                }
                else if (dPrv >= 0)
                {
                    var t = dPrv / (dPrv - dCur);
                    output.Add((prv.X + t * (cur.X - prv.X), prv.Y + t * (cur.Y - prv.Y)));
                }
            }
        }
        return output.Count < 3 ? 0.0 : Math.Abs(SignedArea(output.ToArray()));
    }

    /// <summary>
    /// True when two faces really do lie on one plane, not merely in one quantised bucket. Normals
    /// must be parallel (either orientation -- the two copies of a shared wall face opposite ways) and
    /// the planes must coincide to within a tenth of the bucket, which is far below any authored AC
    /// surface separation and far above the rotation round-off the bucket exists to absorb.
    /// </summary>
    private static bool SamePlane(Vector3 na, float da, Vector3 nb, float db)
    {
        var dot = Vector3.Dot(na, nb);
        if (MathF.Abs(dot) < 0.9999f) return false;              // not parallel
        var offsetB = dot > 0 ? db : -db;                        // fold nb onto na's orientation
        return MathF.Abs(da - offsetB) <= PlaneCoincidenceM;
    }

    /// <summary>How far apart two planes may sit and still count as one surface (a tenth of the
    /// 1 mm plane-key bucket).</summary>
    private const float PlaneCoincidenceM = 1e-4f;

    /// <summary>The unoriented plane a face lies on, quantised so coplanar faces bucket together.</summary>
    private static (long Nx, long Ny, long Nz, long D)? PlaneKey(IReadOnlyList<Vector3> verts, out Vector3 normal)
    {
        normal = Vector3.Zero;
        // Newell's method: stable for quads and tolerant of a collinear triple that would make a
        // single cross product degenerate.
        var n = Vector3.Zero;
        for (var i = 0; i < verts.Count; i++)
        {
            var a = verts[i];
            var b = verts[(i + 1) % verts.Count];
            n.X += (a.Y - b.Y) * (a.Z + b.Z);
            n.Y += (a.Z - b.Z) * (a.X + b.X);
            n.Z += (a.X - b.X) * (a.Y + b.Y);
        }
        if (n.Length() < 1e-9f) return null;
        n = Vector3.Normalize(n);
        normal = n;
        var o = n;
        // Unoriented: the two cells' copies face opposite ways, so fold the sign away.
        if (o.X < 0 || (o.X == 0 && (o.Y < 0 || (o.Y == 0 && o.Z < 0)))) o = -o;
        var d = Vector3.Dot(o, verts[0]);
        return ((long)Math.Round(o.X * 1000), (long)Math.Round(o.Y * 1000),
                (long)Math.Round(o.Z * 1000), (long)Math.Round(d * 1000));
    }


    /// <summary>
    /// Which cells are on screen together. A face may only be dropped when its survivor is drawn
    /// EVERYWHERE the dropped face is drawn -- otherwise the wall vanishes from the viewpoints that
    /// render one cell and not the other.
    ///
    /// The runtime streams (UAcWorldStreamer::TickEnvCellSystem):
    ///   (b) indoors: the player's cell PLUS its precomputed VisibleCells PVS; and
    ///   (a) outdoors: every SeenOutside cell of each in-range landblock, WITHOUT their PVS.
    /// Each of those is one "render set" here. Two adjacent cells separated by a solid wall need not
    /// see each other, so co-residency is emphatically not implied by adjacency.
    /// </summary>
    internal sealed class CellResidency
    {
        private readonly List<HashSet<ushort>> RenderSets = new();
        private readonly Dictionary<ushort, List<int>> SetsContaining = new();

        /// <summary>Build from each cell's PVS plus its SeenOutside flag.</summary>
        public static CellResidency FromPvs(
            IReadOnlyDictionary<ushort, (IReadOnlyCollection<ushort> Visible, bool SeenOutside)> cells)
        {
            var residency = new CellResidency();
            foreach (var (cellIdx, info) in cells)
            {
                var set = new HashSet<ushort> { cellIdx };
                foreach (var v in info.Visible) set.Add(v);
                residency.RenderSets.Add(set);
            }
            // The outdoor pass streams a block's SeenOutside cells together and without their PVS, so
            // that is its own render set -- a surface cell can be on screen with nothing else resident.
            var seenOutside = new HashSet<ushort>(
                cells.Where(kv => kv.Value.SeenOutside).Select(kv => kv.Key));
            if (seenOutside.Count > 0) residency.RenderSets.Add(seenOutside);

            for (var i = 0; i < residency.RenderSets.Count; i++)
                foreach (var cellIdx in residency.RenderSets[i])
                {
                    if (!residency.SetsContaining.TryGetValue(cellIdx, out var list))
                        residency.SetsContaining[cellIdx] = list = new List<int>();
                    list.Add(i);
                }
            return residency;
        }

        /// <summary>True when <paramref name="survivor"/> is drawn in every render set that draws
        /// <paramref name="dropped"/>. A cell nothing renders cannot be holed, so it passes.</summary>
        public bool SurvivorAlwaysPresent(ushort dropped, ushort survivor)
        {
            if (dropped == survivor) return true;
            if (!SetsContaining.TryGetValue(dropped, out var sets)) return true;
            foreach (var index in sets)
                if (!RenderSets[index].Contains(survivor)) return false;
            return true;
        }
    }

    /// <summary>
    /// The pure rule, DAT-independent so it is testable without the retail files.
    ///
    /// Faces that share a footprint key are coincident. Exactly one survives -- the one with the
    /// lowest (CellIdx, PolygonId), which is a total order over the landblock and therefore stable
    /// across runs and independent of enumeration order. Every other member of the group is dropped.
    ///
    /// Keeping the minimum of a group (rather than dropping the loser of each PAIR independently)
    /// matters once three or more faces coincide: pairwise dropping would be order-sensitive, while
    /// a group minimum always leaves exactly one survivor.
    ///
    /// A group confined to a single cell is reported and NOT dropped: the same polygon authored
    /// twice inside one shape is a property of the shape, and suppressing it per placement would
    /// silently diverge the placements of a shared mesh.
    /// </summary>
    /// <summary>
    /// Verdict on the runtime shrink for one cross-cell coplanar pair, recorded while the pair is in
    /// hand. The shrink displaces a face by (1 - S) * (its cell's bounds centre - the face), so along
    /// the shared plane's normal each copy moves toward its own cell's centre. That orders them
    /// correctly from both rooms exactly when the two centres are on OPPOSITE sides of the plane --
    /// which is stated without reference to either face's winding, because AC's normal convention is
    /// not what decides this.
    /// </summary>
    private static void TallyNudge(Plan plan, IReadOnlyDictionary<ushort, CellShrink> shrink,
        in PlacedFace fi, in PlacedFace fj, Vector3 normal)
    {
        if (!shrink.TryGetValue(fi.CellIdx, out var ci) ||
            !shrink.TryGetValue(fj.CellIdx, out var cj)) return;
        var plane = fi.Verts[0];
        // The runtime picks Scale = 1 - Nudge/Radius, so a face displaces by (Nudge/Radius) * (centre -
        // face) and its movement ALONG THE SHARED NORMAL, in millimetres per millimetre of the cvar,
        // is just dot(centre - plane, n) / radius -- metres over metres, so the units come out right.
        var di = Vector3.Dot(ci.Centre - plane, normal) / ci.Radius;
        var dj = Vector3.Dot(cj.Centre - plane, normal) / cj.Radius;
        // A centre ON the plane separates nothing either, so it counts against the fix, not for it.
        if (di * dj < 0f) plan.NudgeSeparates++; else plan.NudgeMisorders++;
        if (Math.Abs(di - dj) < MinSeparationMmPerMm) plan.NudgeUnderSeparated++;
    }

    /// <summary>
    /// How far a 1 mm vertex-normal inset moves each drawn face along its OWN normal, keyed by polygon
    /// id, computed in cell-local space (the answer is rotation-invariant, so the placement does not
    /// enter). Vertex normals are the area-weighted sum of the faces meeting at that position --
    /// Newell's normal is already proportional to twice the area, so summing them weights itself.
    ///
    /// The value reported per face is its LEAST-moved vertex. An inset is not a rigid motion: a wall
    /// whose top edge is shared with a ceiling moves more there than along a free edge, and it is the
    /// least-moved point that decides whether the whole face clears its twin.
    /// </summary>
    internal static Dictionary<ushort, float> ShapeInsetGain(
        IReadOnlyList<(ushort PolygonId, Vector3[] Verts)> faces)
    {
        var accumulated = new Dictionary<Vector3, Vector3>();
        foreach (var (_, verts) in faces)
        {
            if (PlaneKey(verts, out _) is null) continue;
            var weighted = NewellRaw(verts);
            foreach (var p in verts)
            {
                accumulated.TryGetValue(p, out var acc);
                accumulated[p] = acc + weighted;
            }
        }
        var gain = new Dictionary<ushort, float>();
        foreach (var (polygonId, verts) in faces)
        {
            if (PlaneKey(verts, out var normal) is null) continue;
            var worst = float.MaxValue;
            foreach (var p in verts)
            {
                if (!accumulated.TryGetValue(p, out var vn)) { worst = 0f; break; }
                var len = vn.Length();
                worst = MathF.Min(worst, len > 1e-9f ? Vector3.Dot(vn / len, normal) : 0f);
            }
            gain[polygonId] = worst == float.MaxValue ? 0f : worst;
        }
        return gain;
    }

    /// <summary>Newell's normal WITHOUT normalising -- its length is twice the polygon's area, which is
    /// exactly the weight a vertex normal wants.</summary>
    private static Vector3 NewellRaw(IReadOnlyList<Vector3> verts)
    {
        var n = Vector3.Zero;
        for (var i = 0; i < verts.Count; i++)
        {
            var a = verts[i];
            var b = verts[(i + 1) % verts.Count];
            n.X += (a.Y - b.Y) * (a.Z + b.Z);
            n.Y += (a.Z - b.Z) * (a.X + b.X);
            n.Z += (a.X - b.X) * (a.Y + b.Y);
        }
        return n;
    }

    /// <summary>
    /// Verdict on the BAKED INSET for one cross-cell pair. Both copies move along their own normals,
    /// so when those normals are antiparallel the copies move into opposite half-spaces and each ends
    /// up on its own side -- whatever shape either room is. When they are parallel both move the same
    /// way, which is the inset's only way to get the order wrong.
    /// </summary>
    private static void TallyInset(Plan plan,
        IReadOnlyDictionary<(ushort Cell, ushort Poly), float> gain,
        in PlacedFace fi, in PlacedFace fj, Vector3 ni, Vector3 nj)
    {
        if (!gain.TryGetValue((fi.CellIdx, fi.PolygonId), out var gi) ||
            !gain.TryGetValue((fj.CellIdx, fj.PolygonId), out var gj)) return;
        var opposed = Vector3.Dot(ni, nj) < 0f;
        if (opposed) plan.InsetSeparates++; else plan.InsetMisorders++;
        var separation = opposed ? gi + gj : MathF.Abs(gi - gj);
        if (separation < MinSeparationMmPerMm) plan.InsetUnderSeparated++;
    }

    public static Plan PlanDrops(IReadOnlyList<PlacedFace> faces, CellResidency residency,
        IReadOnlyDictionary<ushort, CellShrink>? cellShrink = null,
        IReadOnlyDictionary<(ushort Cell, ushort Poly), float>? insetGain = null)
    {
        var plan = new Plan();
        if (faces is null || faces.Count < 2) return plan;

        // Bucket by plane. Only faces on the same plane can cover each other, and the bucket keeps the
        // pairwise comparison to the handful of faces that share a wall or a floor.
        var planes = new Dictionary<(long, long, long, long),
                List<(PlacedFace Face, (double X, double Y)[] Poly, double Area, Vector3 Normal, float Offset)>>();
        foreach (var f in faces)
        {
            if (f.Verts is null || f.Verts.Length < 3) continue;
            var key = PlaneKey(f.Verts, out var normal);
            if (key is null) continue;
            var poly = Project(f.Verts, normal);
            var area = Math.Abs(SignedArea(poly));
            if (area <= MinOverlapAreaM2) continue;   // degenerate sliver
            if (!planes.TryGetValue(key.Value, out var list))
                planes[key.Value] = list = new List<(PlacedFace, (double, double)[], double, Vector3, float)>();
            list.Add((f, poly, area, normal, Vector3.Dot(normal, f.Verts[0])));
        }

        foreach (var key in planes.Keys.OrderBy(k => k.Item1).ThenBy(k => k.Item2)
                     .ThenBy(k => k.Item3).ThenBy(k => k.Item4))
        {
            // Deterministic order so the survivor never depends on enumeration.
            var list = planes[key]
                .OrderBy(e => e.Face.CellIdx).ThenBy(e => e.Face.PolygonId).ToList();
            if (list.Count < 2) continue;
            // 0 = keep, 1 = same ground as another face, 2 = strictly inside a larger one.
            var dropReason = new byte[list.Count];
            var sawCrossCell = false;
            var sawAnyPair = false;
            for (var i = 0; i < list.Count; i++)
            {
                for (var j = i + 1; j < list.Count; j++)
                {
                    var (fi, pi, ai, ni, di) = list[i];
                    var (fj, pj, aj, nj, dj) = list[j];
                    // The plane key is quantised to 1 mm, so a bucket can hold planes that are merely
                    // CLOSE. Two identical quads 0.4 mm apart are separate surfaces, not duplicates --
                    // confirm real coplanarity before either can evict the other.
                    if (!SamePlane(ni, di, nj, dj)) continue;
                    if (fi.CellIdx == fj.CellIdx)
                    {
                        // A shape-level duplicate: suppressing it per placement would silently diverge
                        // the other placements of a shared mesh, so only report it.
                        if (!IsConvex(pi) || !IsConvex(pj)) continue;
                        if (OverlapArea(pi, pj) > MinOverlapAreaM2) { sawAnyPair = true; plan.IntraCellGroups++; }
                        continue;
                    }
                    if (!IsConvex(pi) || !IsConvex(pj)) continue;  // cannot clip safely: leave alone
                    var overlap = OverlapArea(pi, pj);
                    if (overlap <= MinOverlapAreaM2) continue;      // edge/corner contact, not coverage
                    sawAnyPair = true;
                    sawCrossCell = true;
                    plan.Pairs.Add(string.Format(CultureInfo.InvariantCulture,
                        "cells 0x{0:X4}/poly {1} <-> 0x{2:X4}/poly {3}  n=({4:F2},{5:F2},{6:F2}) d={7:F3}  dot(ni,nj)={8:F2}  overlap={9:F2} m2",
                        fi.CellIdx, fi.PolygonId, fj.CellIdx, fj.PolygonId, ni.X, ni.Y, ni.Z, di,
                        Vector3.Dot(ni, nj), overlap));
                    if (cellShrink != null) TallyNudge(plan, cellShrink, fi, fj, ni);
                    if (insetGain != null) TallyInset(plan, insetGain, fi, fj, ni, nj);
                    var iCovered = overlap >= ai * (1.0 - ContainmentEpsilon);
                    var jCovered = overlap >= aj * (1.0 - ContainmentEpsilon);
                    if (!iCovered && !jCovered) { plan.PartialOverlaps++; continue; }

                    // Which one is redundant. When BOTH read as covered the epsilon has blurred a
                    // near-equal pair, so decide by AREA first and only fall back to the id order when
                    // the areas are equal too -- dropping the larger of a near-equal pair would shave
                    // off the sliver it alone covers.
                    int loser;
                    byte reason;
                    if (iCovered && jCovered)
                    {
                        // Compare the areas STRICTLY, not against ContainmentEpsilon: a face covered
                        // to within the epsilon still owns the sliver outside it, so the id tie-break
                        // may only decide a pair whose areas are equal to floating-point noise.
                        // Otherwise the larger face always survives.
                        if (Math.Abs(ai - aj) <= Math.Max(ai, aj) * AreaTieRelative)
                        {
                            loser = j; reason = 1;        // the same ground: keep the lower (cell, polygon)
                        }
                        else if (ai < aj) { loser = i; reason = 2; }
                        else { loser = j; reason = 2; }
                    }
                    else if (iCovered) { loser = i; reason = 2; }
                    else { loser = j; reason = 2; }

                    // RESIDENCY: the survivor must be on screen everywhere the loser is, or the wall
                    // disappears from the viewpoints that stream one cell and not the other.
                    var loserFace = list[loser].Face;
                    var keeperFace = list[loser == i ? j : i].Face;
                    if (!residency.SurvivorAlwaysPresent(loserFace.CellIdx, keeperFace.CellIdx))
                    {
                        plan.ResidencyBlocked++;
                        continue;
                    }
                    dropReason[loser] = reason;
                }
            }
            if (sawAnyPair && sawCrossCell) plan.CoincidentGroups++;
            for (var i = 0; i < list.Count; i++)
            {
                if (dropReason[i] == 0) continue;
                var f = list[i].Face;
                if (!plan.Drops.TryGetValue(f.CellIdx, out var set))
                    plan.Drops[f.CellIdx] = set = new SortedSet<ushort>();
                if (!set.Add(f.PolygonId)) continue;
                plan.DroppedFaces++;
                if (dropReason[i] == 2) plan.ContainedFaces++;
            }
        }
        return plan;
    }

    /// <summary>
    /// How many of a shape's drawn polygons are emitted with UE's FRONT FACE on the side opposite
    /// their own authored VERTEX normals -- i.e. a defect count, expected to be ~0.
    ///
    /// Issue #1425 first used this to establish that the exporter's corner order was uniform
    /// world-wide (so the runtime's then-inverted front faces were a convention, not bad data),
    /// which is why the shading fix was made winding-independent rather than facing-based. Issue
    /// #1426 then fixed the order at the source, so the same measurement now reads as agreement:
    /// world-wide, 1 of 28,245 drawn polygons across 3,134 shapes disagrees and 98 are mixed (a
    /// non-planar polygon can wind differently per fan). Those are genuine authored outliers.
    ///
    /// Replicates BuildEnvCellShapePayload's emitted geometry exactly: mirrored (x,-y,z) positions,
    /// AC corner order (a, b, c), vertex normal = mirror(+-source.Normal) by draw side. For that
    /// order UE's front-face normal is Cross(Pc-Pa, Pb-Pa) (Cross(P2-P0, P1-P0) -- the reversed
    /// cross product UE uses for its left-handed space), which is what `winding` computes below,
    /// so this agrees with what `ac.EnvCellShell &lt;cell&gt; faces` reports on the live client.
    /// </summary>
    internal static (int Drawn, int Disagree, int Mixed) ShapeWindingAudit(
        uint envId, ushort cellStruct,
        Dictionary<uint, DatEnvironment?> envCache)
    {
        if (!envCache.TryGetValue(envId, out var env))
        {
            try { env = Dats.Portal.Get<DatEnvironment>(envId); }
            catch { env = null; }
            envCache[envId] = env;
        }
        if (env is null || !env.Cells.TryGetValue(cellStruct, out var cs) || cs is null) return (0, 0, 0);
        var verts = cs.VertexArray.Vertices;
        static Vector3 Mirror(Vector3 v) => new(v.X, -v.Y, v.Z);
        static bool Usable(Vector3 v) =>
            float.IsFinite(v.X) && float.IsFinite(v.Y) && float.IsFinite(v.Z) && v.LengthSquared() > 1.0e-12f;
        int drawn = 0, disagree = 0, mixed = 0;
        foreach (var (_, poly) in cs.Polygons)
        {
            if (poly.VertexIds.Count < 3) continue;
            foreach (var face in Exporter.CellDrawFaces(poly))
            {
                var negative = face == Exporter.PolygonDrawFace.Negative;
                // The payload builder throws on a negative or unknown vertex id and abandons the whole
                // shape; a shape it would never emit has no winding to audit, so report it as empty.
                foreach (var id in poly.VertexIds)
                    if (id < 0 || !verts.ContainsKey(checked((ushort)id))) return (0, 0, 0);
                // Every fan the payload builder emits, with its own winding normal (a non-planar
                // polygon can wind differently per fan) and the same fallback: a vertex whose authored
                // normal is unusable takes the fan's winding normal, which agrees by construction.
                int pos = 0, neg = 0, fans = 0;
                for (var fan = 1; fan < poly.VertexIds.Count - 1; ++fan)
                {
                    (int a, int b, int c) = Exporter.RuntimeCornerOrder(fan, negative);
                    var va = verts[(ushort)poly.VertexIds[a]];
                    var vb = verts[(ushort)poly.VertexIds[b]];
                    var vc = verts[(ushort)poly.VertexIds[c]];
                    var pa = Mirror(va.Origin) * 100f; var pb = Mirror(vb.Origin) * 100f; var pc = Mirror(vc.Origin) * 100f;
                    // UE's front-face normal for the emitted corner order (a, b, c).
                    var winding = Vector3.Cross(pc - pa, pb - pa);
                    if (!Usable(winding)) continue;   // degenerate fan: the builder falls back to +Z, no facing to test
                    fans++;
                    foreach (var v in new[] { va, vb, vc })
                    {
                        var n = Mirror(negative ? -v.Normal : v.Normal);
                        if (!Usable(n)) { pos++; continue; }   // fallback = winding normal: agrees
                        var d = Vector3.Dot(winding, n);
                        if (d < 0f) neg++; else pos++;
                    }
                }
                if (fans == 0) continue;
                drawn++;
                if (neg > 0 && pos > 0) mixed++;
                else if (neg > 0) disagree++;
            }
        }
        return (drawn, disagree, mixed);
    }

    /// <summary>
    /// A shape's DRAWABLE polygons in cell-local metres, keyed by polygon id.
    ///
    /// The drawable filter must stay in lockstep with the mesh exporter's (Exporter.CellDrawFaces): a
    /// polygon the exporter never emits is not on screen and must not be able to evict one that is.
    /// Portal faces are the case that matters -- adjacent cells hold coincident portal polygons all
    /// over a dungeon, but they carry NoPos and draw nothing, so counting them would drop real walls.
    /// </summary>
    internal static List<(ushort PolygonId, Vector3[] Verts)> ShapeDrawnFaces(
        uint envId, ushort cellStruct,
        Dictionary<uint, DatEnvironment?> envCache)
    {
        var faces = new List<(ushort, Vector3[])>();
        if (!envCache.TryGetValue(envId, out var env))
        {
            try { env = Dats.Portal.Get<DatEnvironment>(envId); }
            catch { env = null; }
            envCache[envId] = env;
        }
        if (env is null || !env.Cells.TryGetValue(cellStruct, out var cs) || cs is null) return faces;
        var verts = cs.VertexArray.Vertices;
        foreach (var (polygonId, poly) in cs.Polygons)
        {
            if (poly.VertexIds.Count < 3) continue;
            if (!Exporter.CellDrawFaces(poly).Any()) continue;
            // A missing vertex id is malformed source. Skip the POLYGON rather than throwing: this
            // runs before the mesh export's own per-shape exception boundary, so an unguarded lookup
            // here would abort the whole world export instead of isolating one bad shape. A polygon
            // we cannot read simply never participates in the dedupe, which can only keep geometry.
            var p = new Vector3[poly.VertexIds.Count];
            var readable = true;
            for (var i = 0; i < poly.VertexIds.Count; i++)
            {
                if (!verts.TryGetValue((ushort)poly.VertexIds[i], out var vertex)) { readable = false; break; }
                p[i] = vertex.Origin;
            }
            if (readable) faces.Add((polygonId, p));
        }
        return faces;
    }

    /// <summary>
    /// Plan one landblock's drops from its placed EnvCells. Cell frames are applied exactly as the
    /// terrain-footprint pass does (Transform by Orientation, then add Origin), so "coincident" here
    /// means coincident in the same landblock-local metres the mesh placement uses.
    /// </summary>
    public static Plan PlanForLandblock(
        IEnumerable<DatEnvCell> cells,
        Dictionary<uint, DatEnvironment?> envCache,
        Dictionary<uint, List<(ushort PolygonId, Vector3[] Verts)>> shapeCache)
    {
        var placed = new List<PlacedFace>();
        var shrink = new Dictionary<ushort, CellShrink>();
        var insetGain = new Dictionary<(ushort Cell, ushort Poly), float>();
        var gainCache = new Dictionary<uint, Dictionary<ushort, float>>();
        foreach (var c in cells)
        {
            var shapeKey = ((c.EnvironmentId & 0xFFFF) << 16) | c.CellStructure;
            if (!shapeCache.TryGetValue(shapeKey, out var faces))
                shapeCache[shapeKey] = faces = ShapeDrawnFaces(c.EnvironmentId, c.CellStructure, envCache);
            var cellIdx = (ushort)(c.Id & 0xFFFF);
            // Rotation-invariant, so it is a property of the SHAPE and every placement shares it --
            // which is the inset's structural advantage: one baked mesh serves every rotation.
            if (!gainCache.TryGetValue(shapeKey, out var shapeGain))
                gainCache[shapeKey] = shapeGain = ShapeInsetGain(faces);
            foreach (var (polygonId, gainValue) in shapeGain)
                insetGain[(cellIdx, polygonId)] = gainValue;
            foreach (var (polygonId, local) in faces)
            {
                var world = new Vector3[local.Length];
                for (var i = 0; i < local.Length; i++)
                    world[i] = Vector3.Transform(local[i], c.Position.Orientation) + c.Position.Origin;
                placed.Add(new PlacedFace(cellIdx, polygonId, world));
            }
            // The runtime shrinks about the BAKED MESH's bounds centre, and the baked mesh holds exactly
            // these drawn faces -- so take the local AABB centre and place it, which is what UE's
            // GetBounds().Origin becomes under the spawn transform. (Not the world AABB of the placed
            // faces: for a rotated cell the two differ.) The radius is UE's own rule for a point cloud:
            // the farthest vertex from that centre, not the box half-diagonal.
            if (faces.Count == 0) continue;
            var lo = new Vector3(float.MaxValue);
            var hi = new Vector3(float.MinValue);
            foreach (var (_, local) in faces)
                foreach (var v in local) { lo = Vector3.Min(lo, v); hi = Vector3.Max(hi, v); }
            var local0 = (lo + hi) * 0.5f;
            var radius = 0f;
            foreach (var (_, local) in faces)
                foreach (var v in local) radius = Math.Max(radius, (v - local0).Length());
            if (!(radius > 0f)) continue;
            shrink[cellIdx] = new CellShrink(
                Vector3.Transform(local0, c.Position.Orientation) + c.Position.Origin, radius);
        }
        var residency = CellResidency.FromPvs(cells.ToDictionary(
            c => (ushort)(c.Id & 0xFFFF),
            c => ((IReadOnlyCollection<ushort>)c.VisibleCells.Select(v => (ushort)v).ToList(),
                  c.SeenOutside)));
        return PlanDrops(placed, residency, shrink, insetGain);
    }

    /// <summary>
    /// Report what a dedupe pass would drop, without writing anything. Sizes the change before the
    /// asset format carries it: how many landblocks are affected, how many faces go, and -- the
    /// number that decides whether per-placement variants are affordable -- how many DISTINCT
    /// drop-sets each shape accumulates, since that is one extra baked mesh apiece.
    /// </summary>
    public static int Audit(uint center, bool all)
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded (needs loadCell=true)");
            return 1;
        }
        var word = center <= 0xFFFF ? center : (center >> 16);
        var envCache = new Dictionary<uint, DatEnvironment?>();
        var shapeCache = new Dictionary<uint, List<(ushort PolygonId, Vector3[] Verts)>>();
        var cutoffCache = new Dictionary<uint, uint?>();
        var byBlock = new SortedDictionary<uint, List<DatEnvCell>>();

        foreach (var key in Dats.Cell!.DirectoryOrderIds)
        {
            var idx = key & 0xFFFF;
            if (idx < 0x0100 || idx > 0xFFFD) continue;
            var w = key >> 16;
            if (!all && w != word) continue;
            if (!cutoffCache.TryGetValue(w, out var cutoff))
                cutoffCache[w] = cutoff = EnvCells.RealCellCutoff(w);
            if (cutoff != null && idx >= cutoff) continue;
            if (!byBlock.TryGetValue(w, out var list)) byBlock[w] = list = new();
            list.Add(Dats.Cell!.Get<DatEnvCell>(key));
        }

        // shape key -> distinct drop-sets seen across placements (each one is an extra baked mesh).
        var dropSets = new Dictionary<uint, HashSet<string>>();
        int blocks = 0, blocksAffected = 0, droppedFaces = 0, groups = 0, intra = 0, cellsAffected = 0;
        int contained = 0, partial = 0, residencyBlocked = 0;
        int nudgeOk = 0, nudgeBad = 0, nudgeThin = 0;
        int insetOk = 0, insetBad = 0, insetThin = 0;
        // Winding-vs-vertex-normal defect, per unique shape and per placement (a bad shape placed
        // 200 times is 200 dark walls).
        var windingByShape = new Dictionary<uint, (int Drawn, int Disagree, int Mixed)>();
        long placedDrawn = 0, placedDisagree = 0, placedMixed = 0, placementsAffected = 0, placements = 0;
        foreach (var (w, cells) in byBlock)
        {
            blocks++;
            foreach (var c in cells)
            {
                var sk = ((c.EnvironmentId & 0xFFFF) << 16) | c.CellStructure;
                if (!windingByShape.TryGetValue(sk, out var wa))
                    windingByShape[sk] = wa = ShapeWindingAudit(c.EnvironmentId, c.CellStructure, envCache);
                placements++;
                placedDrawn += wa.Drawn; placedDisagree += wa.Disagree; placedMixed += wa.Mixed;
                if (wa.Disagree + wa.Mixed > 0) placementsAffected++;
            }
            var plan = PlanForLandblock(cells, envCache, shapeCache);
            groups += plan.CoincidentGroups;
            intra += plan.IntraCellGroups;
            contained += plan.ContainedFaces;
            partial += plan.PartialOverlaps;
            residencyBlocked += plan.ResidencyBlocked;
            nudgeOk += plan.NudgeSeparates;
            nudgeBad += plan.NudgeMisorders;
            nudgeThin += plan.NudgeUnderSeparated;
            insetOk += plan.InsetSeparates;
            insetBad += plan.InsetMisorders;
            insetThin += plan.InsetUnderSeparated;
            if (!all)
                foreach (var line in plan.Pairs) Console.WriteLine("  pair " + line);
            if (plan.IsEmpty) continue;
            blocksAffected++;
            droppedFaces += plan.DroppedFaces;
            cellsAffected += plan.Drops.Count;
            var byIdx = cells.ToDictionary(c => (ushort)(c.Id & 0xFFFF), c => c);
            foreach (var (cellIdx, polys) in plan.Drops)
            {
                if (!byIdx.TryGetValue(cellIdx, out var ec)) continue;
                var shapeKey = ((ec.EnvironmentId & 0xFFFF) << 16) | ec.CellStructure;
                if (!dropSets.TryGetValue(shapeKey, out var sets)) dropSets[shapeKey] = sets = new();
                sets.Add(string.Join(",", polys));
            }
            if (!all)
                foreach (var (cellIdx, polys) in plan.Drops)
                    Console.WriteLine($"  cell 0x{cellIdx:X4}: drop polygon(s) {string.Join(",", polys)}");
        }

        var extraMeshes = dropSets.Values.Sum(s => s.Count);
        Console.WriteLine($"envcell-dedupe-audit: {(all ? "WHOLE WORLD" : $"landblock 0x{word:X4}")}");
        Console.WriteLine($"  landblocks scanned      : {blocks:N0}  (affected {blocksAffected:N0})");
        Console.WriteLine($"  coincident face groups  : {groups:N0}  (intra-cell, left alone: {intra:N0})");
        Console.WriteLine($"  faces dropped           : {droppedFaces:N0} across {cellsAffected:N0} cell placements");
        Console.WriteLine($"    of which contained    : {contained:N0} (a taller/wider coplanar face covers them)");
        Console.WriteLine($"  partial overlaps LEFT   : {partial:N0} (neither face contains the other; dropping either would hole the wall)");
        Console.WriteLine($"  residency-blocked LEFT  : {residencyBlocked:N0} (survivor is not streamed everywhere the loser is)");
        var nudgePairs = nudgeOk + nudgeBad;
        Console.WriteLine($"  runtime shrink verdict  : {nudgeOk:N0} of {nudgePairs:N0} coplanar pairs separate the right way" +
                          (nudgePairs > 0 ? $" ({100.0 * nudgeBad / nudgePairs:F2}% misordered)" : ""));
        Console.WriteLine($"    misordered pairs      : {nudgeBad:N0} (both cells' bounds centres on ONE side: a concave cell pushes its copy into the neighbour)");
        Console.WriteLine($"    under-separated pairs : {nudgeThin:N0} (< {MinSeparationMmPerMm:F2} mm apart per mm of cvar: still fighting whichever wins)");
        var insetPairs = insetOk + insetBad;
        Console.WriteLine($"  baked-inset verdict     : {insetOk:N0} of {insetPairs:N0} coplanar pairs separate the right way" +
                          (insetPairs > 0 ? $" ({100.0 * insetBad / insetPairs:F2}% misordered)" : ""));
        Console.WriteLine($"    misordered pairs      : {insetBad:N0} (the two copies' normals are NOT antiparallel, so both move the same way)");
        Console.WriteLine($"    under-separated pairs : {insetThin:N0} (< {MinSeparationMmPerMm:F2} mm apart per mm of inset at the least-moved vertex)");
        var shapesAffected = windingByShape.Values.Count(v => v.Disagree + v.Mixed > 0);
        var shapeDrawn = windingByShape.Values.Sum(v => (long)v.Drawn);
        var shapeDisagree = windingByShape.Values.Sum(v => (long)v.Disagree);
        var shapeMixed = windingByShape.Values.Sum(v => (long)v.Mixed);
        Console.WriteLine($"  front face vs vertex normal: {shapeDisagree:N0} of {shapeDrawn:N0} drawn polygons across {windingByShape.Count:N0} shapes have UE's FRONT FACE opposite their vertex normals (expected ~0 since #1426)" +
                          (shapeDrawn > 0 ? $" ({100.0 * shapeDisagree / shapeDrawn:F1}%)" : "") + $", {shapeMixed:N0} mixed; {shapesAffected:N0} shapes affected");
        Console.WriteLine($"    per placement         : {placedDisagree:N0} of {placedDrawn:N0} placed polygons" +
                          (placedDrawn > 0 ? $" ({100.0 * placedDisagree / placedDrawn:F1}%)" : "") + $", {placedMixed:N0} mixed; {placementsAffected:N0} of {placements:N0} cell placements carry at least one");
        Console.WriteLine($"  shapes needing variants : {dropSets.Count:N0}");
        Console.WriteLine($"  EXTRA baked meshes      : {extraMeshes:N0}");
        if (dropSets.Count > 0)
        {
            Console.WriteLine("  worst offenders (distinct drop-sets per shape):");
            foreach (var (k, v) in dropSets.OrderByDescending(kv => kv.Value.Count).Take(10))
                Console.WriteLine($"    0x{k:X8}: {v.Count}");
        }
        return 0;
    }

    /// <summary>DAT-independent assertions for the coincidence rule (CI: shared-face-dedupe-self-test).</summary>
    public static int SelfTest()
    {
        static Vector3[] Quad(float x, float y0, float y1, float z0, float z1, bool flip)
        {
            var q = new[]
            {
                new Vector3(x, y0, z0), new Vector3(x, y1, z0),
                new Vector3(x, y1, z1), new Vector3(x, y0, z1),
            };
            if (flip) Array.Reverse(q);
            return q;
        }

        // Geometry cases: every cell sees every other, so residency never masks the rule under test.
        static CellResidency AllVisible(params ushort[] cells)
        {
            var map = new Dictionary<ushort, (IReadOnlyCollection<ushort>, bool)>();
            foreach (var c in cells)
                map[c] = (cells.Where(o => o != c).ToList(), false);
            return CellResidency.FromPvs(map);
        }

        var failures = 0;
        void Check(string name, bool ok)
        {
            if (ok) return;
            Console.Error.WriteLine($"FAIL {name}");
            failures++;
        }

        // The live case: cells 0x010B and 0x0111 both author the wall at world x=105, wound
        // oppositely because one placement is rotated 180 degrees. One copy must go.
        var shared = PlanDrops(new[]
        {
            new PlacedFace(0x010B, 3, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(0x0111, 7, Quad(105f, -45f, -35f, 0f, 6f, flip: true)),
        }, AllVisible(0x010B, 0x0111));
        Check("shared wall drops exactly one face", shared.DroppedFaces == 1);
        Check("shared wall keeps the lower cell", !shared.Drops.ContainsKey(0x010B));
        Check("shared wall drops the higher cell's polygon",
            shared.Drops.TryGetValue(0x0111, out var d0111) && d0111.Contains(7));

        // The live containment case: adjacent rooms of different heights share a wall plane. The
        // SHORTER wall is redundant and must go; the taller one survives whatever its cell id, or the
        // drop leaves a 2 m hole. Cell 9 is deliberately the higher id to prove id order loses to
        // coverage here.
        var heights = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(115f, -65f, -55f, 24f, 28f, flip: false)),   // 4 m
            new PlacedFace(9, 0, Quad(115f, -65f, -55f, 24f, 30f, flip: true)),    // 6 m, contains it
        }, AllVisible(1, 9));
        Check("contained wall is dropped", heights.DroppedFaces == 1);
        Check("the CONTAINER survives, not the lower cell", !heights.Drops.ContainsKey(9));
        Check("the contained face is the one dropped",
            heights.Drops.TryGetValue(1, out var dropped1) && dropped1.Contains(0));
        Check("containment is counted as such", heights.ContainedFaces == 1);

        // The runtime shrink's verdict on the SAME shared wall at x=105. Two ordinary rooms sit either
        // side of it, so their bounds centres straddle the plane and each copy moves toward its own
        // room: the fix orders that pair correctly.
        var straddle = PlanDrops(new[]
        {
            new PlacedFace(0x010B, 3, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(0x0111, 7, Quad(105f, -45f, -35f, 0f, 6f, flip: true)),
        }, AllVisible(0x010B, 0x0111), new Dictionary<ushort, CellShrink>
        {
            [0x010B] = new CellShrink(new Vector3(100f, -40f, 3f), 8f),   // room on the -x side
            [0x0111] = new CellShrink(new Vector3(110f, -40f, 3f), 8f),   // room on the +x side
        });
        Check("straddling cells are separated the right way", straddle.NudgeSeparates == 1);
        Check("straddling cells are not counted as misordered", straddle.NudgeMisorders == 0);
        // 5 m either side over an 8 m radius is 0.625 mm each way, 1.25 mm apart per mm of cvar.
        Check("straddling cells clear the separation floor", straddle.NudgeUnderSeparated == 0);

        // The concave case the shrink cannot serve: cell 0x0111 is L-shaped, so its bounds centre lands
        // on 0x010B's side of the shared wall. Both copies then move the same way and 0x0111's own wall
        // is pushed into its neighbour instead of into itself.
        var sameSide = PlanDrops(new[]
        {
            new PlacedFace(0x010B, 3, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(0x0111, 7, Quad(105f, -45f, -35f, 0f, 6f, flip: true)),
        }, AllVisible(0x010B, 0x0111), new Dictionary<ushort, CellShrink>
        {
            [0x010B] = new CellShrink(new Vector3(100f, -40f, 3f), 8f),
            // across the wall from its own volume
            [0x0111] = new CellShrink(new Vector3(104f, -40f, 3f), 8f),
        });
        Check("same-side centres are reported as misordered", sameSide.NudgeMisorders == 1);
        Check("same-side centres are not counted as separated", sameSide.NudgeSeparates == 0);
        Check("the drop rule is unaffected by the nudge verdict", sameSide.DroppedFaces == 1);

        // Ordering is not the only way the shrink can fail: two cells whose centres sit the same
        // distance either side move by the same amount, and if that amount is tiny the pair is left
        // inside the float noise it was meant to clear. 0.5 m over a 40 m hall is 0.0125 mm a side.
        var thin = PlanDrops(new[]
        {
            new PlacedFace(0x010B, 3, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(0x0111, 7, Quad(105f, -45f, -35f, 0f, 6f, flip: true)),
        }, AllVisible(0x010B, 0x0111), new Dictionary<ushort, CellShrink>
        {
            [0x010B] = new CellShrink(new Vector3(104.5f, -40f, 3f), 40f),
            [0x0111] = new CellShrink(new Vector3(105.5f, -40f, 3f), 40f),
        });
        Check("a correctly ordered pair can still be under-separated", thin.NudgeSeparates == 1);
        Check("too small a separation is reported", thin.NudgeUnderSeparated == 1);

        // The BAKED INSET's verdict on the concave case the shrink gets wrong. The inset direction is
        // local to each face, so the same two cells that defeat the bounds pivot are ordered correctly
        // here -- which is the whole claim, and it must be tested on the case that separates them.
        // A closed box either side of the wall gives every wall vertex a three-face corner normal.
        // It is AREA-weighted, not the symmetric 1/sqrt(3): for this 10 x 10 x 6 room the walls carry
        // 120 and the floor 200, so a wall moves 120/|(120,120,200)| = 0.458 per mm of inset and the
        // pair opens by 0.92 mm. Assert only that every wall moves INWARD -- the magnitude is the
        // separation floor's job, and hard-coding it here would just restate the arithmetic.
        static Vector3[] Box(float x0, float x1, float y0, float y1, float z0, float z1, int face)
        {
            // Faces wound so their normals point INTO the box, matching AC's convention.
            Vector3 P(float x, float y, float z) => new(x, y, z);
            return face switch
            {
                0 => new[] { P(x0, y0, z0), P(x0, y1, z0), P(x0, y1, z1), P(x0, y0, z1) },   // -x
                1 => new[] { P(x1, y0, z0), P(x1, y0, z1), P(x1, y1, z1), P(x1, y1, z0) },   // +x
                2 => new[] { P(x0, y0, z0), P(x0, y0, z1), P(x1, y0, z1), P(x1, y0, z0) },   // -y
                3 => new[] { P(x0, y1, z0), P(x1, y1, z0), P(x1, y1, z1), P(x0, y1, z1) },   // +y
                4 => new[] { P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0) },   // -z
                _ => new[] { P(x0, y0, z1), P(x0, y1, z1), P(x1, y1, z1), P(x1, y0, z1) },   // +z
            };
        }
        var leftShape = new List<(ushort, Vector3[])>();
        var rightShape = new List<(ushort, Vector3[])>();
        for (var f = 0; f < 6; f++)
        {
            leftShape.Add(((ushort)f, Box(95f, 105f, -45f, -35f, 0f, 6f, f)));
            rightShape.Add(((ushort)f, Box(105f, 115f, -45f, -35f, 0f, 6f, f)));
        }
        var leftGain = ShapeInsetGain(leftShape);
        var rightGain = ShapeInsetGain(rightShape);
        Check("a closed box insets every wall inward", leftGain.Values.All(g => g > 0f));
        Check("the inset is a property of the shape, not the placement",
            leftGain.Count == rightGain.Count &&
            leftGain.All(kv => MathF.Abs(kv.Value - rightGain[kv.Key]) < 1e-5f));
        var insetPlan = PlanDrops(new[]
        {
            new PlacedFace(0x010B, 1, leftShape[1].Item2),    // the left room's +x wall
            new PlacedFace(0x0111, 0, rightShape[0].Item2),   // the right room's -x wall, same plane
        }, AllVisible(0x010B, 0x0111), cellShrink: null,
        insetGain: new Dictionary<(ushort, ushort), float>
        {
            [(0x010B, 1)] = leftGain[1],
            [(0x0111, 0)] = rightGain[0],
        });
        Check("the baked inset orders the shared wall correctly", insetPlan.InsetSeparates == 1);
        Check("the baked inset misorders nothing here", insetPlan.InsetMisorders == 0);
        Check("the baked inset clears the separation floor", insetPlan.InsetUnderSeparated == 0);

        // Its one failure mode: two copies wound the SAME way both move the same direction.
        var insetParallel = PlanDrops(new[]
        {
            new PlacedFace(0x010B, 3, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(0x0111, 7, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
        }, AllVisible(0x010B, 0x0111), cellShrink: null,
        insetGain: new Dictionary<(ushort, ushort), float>
        {
            [(0x010B, 3)] = 0.577f,
            [(0x0111, 7)] = 0.577f,
        });
        Check("parallel copies are the inset's misorder case", insetParallel.InsetMisorders == 1);
        Check("parallel copies do not separate at all", insetParallel.InsetUnderSeparated == 1);

        // Tiled ceiling quadrants share edges and must NOT be treated as overlapping.
        var tiled = PlanDrops(new[]
        {
            new PlacedFace(1, 0, new[] { new Vector3(128, -55, 5), new Vector3(132, -55, 5),
                                         new Vector3(132, -52, 5), new Vector3(128, -52, 5) }),
            new PlacedFace(2, 0, new[] { new Vector3(128, -52, 5), new Vector3(132, -52, 5),
                                         new Vector3(132, -48, 5), new Vector3(128, -48, 5) }),
            new PlacedFace(3, 0, new[] { new Vector3(128, -48, 5), new Vector3(132, -48, 5),
                                         new Vector3(132, -45, 5), new Vector3(128, -45, 5) }),
        }, AllVisible(1, 2, 3));
        Check("edge-adjacent ceiling tiles are not overlaps", tiled.DroppedFaces == 0);
        Check("edge contact is not a partial overlap either", tiled.PartialOverlaps == 0);

        // Neither contains the other: leave both, and say so.
        var half = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(0f, 0f, 10f, 0f, 6f, flip: false)),
            new PlacedFace(2, 0, Quad(0f, 5f, 15f, 0f, 6f, flip: true)),
        }, AllVisible(1, 2));
        Check("true partial overlap is left alone", half.DroppedFaces == 0);
        Check("true partial overlap is reported", half.PartialOverlaps == 1);

        // Vertex lists that start at a different corner still describe the same footprint.
        var rotatedStart = PlanDrops(new[]
        {
            new PlacedFace(1, 0, new[]
            {
                new Vector3(0, 0, 0), new Vector3(0, 10, 0), new Vector3(0, 10, 6), new Vector3(0, 0, 6),
            }),
            new PlacedFace(2, 0, new[]
            {
                new Vector3(0, 10, 6), new Vector3(0, 0, 6), new Vector3(0, 0, 0), new Vector3(0, 10, 0),
            }),
        }, AllVisible(1, 2));
        Check("rotated vertex order is the same footprint", rotatedStart.DroppedFaces == 1);

        // Distinct walls 10 m apart must never be merged.
        var apart = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(2, 0, Quad(115f, -45f, -35f, 0f, 6f, flip: true)),
        }, AllVisible(1, 2));
        Check("walls 10 m apart are independent", apart.DroppedFaces == 0);

        // A face extending BEYOND another on the same plane contains it, so the inner one goes.
        // Cell 1 spans y -45..-35; cell 2 only y -45..-40, so cell 2 is the contained one.
        var wider = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(2, 0, Quad(105f, -45f, -40f, 0f, 6f, flip: true)),
        }, AllVisible(1, 2));
        Check("the narrower face is dropped", wider.DroppedFaces == 1);
        Check("the wider face survives", !wider.Drops.ContainsKey(1));
        Check("the narrower face is the one dropped", wider.Drops.ContainsKey(2));

        // Sub-lattice jitter (rotation round-off) still counts as the same footprint.
        var jitter = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(2, 0, Quad(105f + 2e-5f, -45f, -35f, 0f, 6f, flip: true)),
        }, AllVisible(1, 2));
        Check("sub-lattice jitter is the same footprint", jitter.DroppedFaces == 1);

        // Three coincident faces leave exactly one survivor, whatever order they arrive in.
        var triple = new[]
        {
            new PlacedFace(5, 1, Quad(0f, 0f, 10f, 0f, 6f, flip: false)),
            new PlacedFace(3, 9, Quad(0f, 0f, 10f, 0f, 6f, flip: true)),
            new PlacedFace(4, 0, Quad(0f, 0f, 10f, 0f, 6f, flip: false)),
        };
        var t1 = PlanDrops(triple, AllVisible(3, 4, 5));
        var t2 = PlanDrops(triple.Reverse().ToArray(), AllVisible(3, 4, 5));
        Check("three coincident faces leave one survivor", t1.DroppedFaces == 2 && t2.DroppedFaces == 2);
        Check("survivor is order-independent", !t1.Drops.ContainsKey(3) && !t2.Drops.ContainsKey(3));

        // Two coincident faces inside ONE cell belong to the shape, not the placement.
        var intra = PlanDrops(new[]
        {
            new PlacedFace(7, 0, Quad(0f, 0f, 10f, 0f, 6f, flip: false)),
            new PlacedFace(7, 1, Quad(0f, 0f, 10f, 0f, 6f, flip: true)),
        }, AllVisible(7));
        Check("intra-cell duplicate is reported, not dropped",
            intra.DroppedFaces == 0 && intra.IntraCellGroups == 1);

        // Degenerate input must not throw or drop anything.
        Check("degenerate faces are ignored", PlanDrops(new[]
        {
            new PlacedFace(1, 0, new[] { Vector3.Zero, Vector3.Zero }),
            new PlacedFace(2, 0, new[] { Vector3.Zero, Vector3.Zero }),
        }, AllVisible(1, 2)).DroppedFaces == 0);
        Check("empty input is safe",
            PlanDrops(Array.Empty<PlacedFace>(), AllVisible()).IsEmpty);

        // RESIDENCY. Two cells can share a wall and never be on screen together -- a solid wall means
        // neither is in the other's PVS. Dropping either copy then holes the wall from one side.
        var unseen = CellResidency.FromPvs(new Dictionary<ushort, (IReadOnlyCollection<ushort>, bool)>
        {
            [1] = (Array.Empty<ushort>(), false),
            [2] = (Array.Empty<ushort>(), false),
        });
        var blocked = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(2, 0, Quad(105f, -45f, -35f, 0f, 6f, flip: true)),
        }, unseen);
        Check("a survivor that is not co-resident blocks the drop", blocked.DroppedFaces == 0);
        Check("the blocked pair is reported", blocked.ResidencyBlocked == 1);

        // One-way visibility is not enough: cell 2 renders alone, so its copy must stay.
        var oneWay = CellResidency.FromPvs(new Dictionary<ushort, (IReadOnlyCollection<ushort>, bool)>
        {
            [1] = (new ushort[] { 2 }, false),
            [2] = (Array.Empty<ushort>(), false),
        });
        var asymmetric = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(2, 0, Quad(105f, -45f, -35f, 0f, 6f, flip: true)),
        }, oneWay);
        Check("one-way visibility does not license the drop", asymmetric.DroppedFaces == 0);

        // A SeenOutside cell is streamed by the outdoor pass WITHOUT its PVS, so it can be on screen
        // with nothing else resident and may never lose a face to an interior neighbour.
        var surface = CellResidency.FromPvs(new Dictionary<ushort, (IReadOnlyCollection<ushort>, bool)>
        {
            [1] = (new ushort[] { 2 }, true),
            [2] = (new ushort[] { 1 }, false),
        });
        var outdoors = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(105f, -45f, -35f, 0f, 6f, flip: false)),
            new PlacedFace(2, 0, Quad(105f, -45f, -35f, 0f, 6f, flip: true)),
        }, surface);
        Check("a SeenOutside cell keeps its face", !outdoors.Drops.ContainsKey(1));

        // Two planes inside one quantised bucket but 0.4 mm apart are different surfaces.
        var nearby = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(0f, 0f, 10f, 0f, 6f, flip: false)),
            new PlacedFace(2, 0, Quad(0.0004f, 0f, 10f, 0f, 6f, flip: true)),
        }, AllVisible(1, 2));
        Check("planes 0.4 mm apart are not duplicates", nearby.DroppedFaces == 0);

        // Near-equal coverage must drop the SMALLER face even when it has the lower cell id.
        var nearEqual = PlanDrops(new[]
        {
            new PlacedFace(1, 0, Quad(0f, 0f, 9.995f, 0f, 6f, flip: false)),   // slightly smaller
            new PlacedFace(2, 0, Quad(0f, 0f, 10f, 0f, 6f, flip: true)),       // the container
        }, AllVisible(1, 2));
        Check("near-equal coverage keeps the larger face", !nearEqual.Drops.ContainsKey(2));

        Console.WriteLine(failures == 0
            ? "shared-face-dedupe self-test: all cases passed"
            : $"shared-face-dedupe self-test: {failures} case(s) FAILED");
        return failures == 0 ? 0 : 1;
    }
}
