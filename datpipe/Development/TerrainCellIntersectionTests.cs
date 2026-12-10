using System.Numerics;
using Clipper2Lib;

using DatPipe.Dat;

namespace DatPipe;

internal static class TerrainCellIntersectionTests
{
    private static bool PortalWinding()
    {
        var shape = new CellStructBuilder();
        shape.Add(new[] { Vector3.Zero, Vector3.UnitX, Vector3.UnitY }, Vector3.UnitZ, portal: true);
        var environment = new DatEnvironment(0x0D000001, new Dictionary<uint, DatCellStruct> { [0] = shape.Build() });
        var cache = new Dictionary<uint, DatEnvironment?> { [1] = environment };
        // Decode both sides through the DAT reader, as with the real adjacent monument cells.
        var forward = Portal(0, portalSide: false, otherCell: 0);
        var reverse = Portal(0, portalSide: true, otherCell: 0);
        var a = EnvCells.ShapeVolumeTris(1, 0, cache, new[] { forward }, Quaternion.Identity);
        var b = EnvCells.ShapeVolumeTris(1, 0, cache, new[] { reverse }, Quaternion.Identity);
        return Vector3.Cross(a[1] - a[0], a[2] - a[0]).Z == 1 &&
            Vector3.Cross(b[1] - b[0], b[2] - b[0]).Z == -1;
    }

    // A portal decoded through the retail CCellPortal layout: flags, polygon, other cell, other
    // portal (u16 each).
    private static DatCellPortal Portal(ushort polygonId, bool portalSide, ushort otherCell)
    {
        using var data = new MemoryStream();
        using var writer = new BinaryWriter(data);
        writer.Write((ushort)(portalSide ? 0 : 2));
        writer.Write(polygonId);
        writer.Write(otherCell);
        writer.Write((ushort)0);
        var cursor = new DatCursor(data.ToArray());
        return DatCellPortal.Unpack(ref cursor);
    }

    // A 10 x 4 x 3 m passage cell like the arches under the B370 fort walkway (#3780): drawn
    // ceiling and end walls, outside portals at both sides, and an outside portal as its floor.
    // Portal windings face out of the cell; PortalSide turns them inward, as in the DAT.
    // openTop moves the floor portal to the ceiling instead: the opening above a descent.
    // floorTo leads the floor portal into another cell, like a storey opening (3A11).
    private static (Dictionary<uint, DatEnvironment?> Cache, DatCellPortal[] Portals)
        Passage(bool openTop = false, ushort floorTo = 0xFFFF)
    {
        var shape = new CellStructBuilder();
        Vector3 P(float x, float y, float z) => new(x, y, z);
        var floor = new[] { P(0, -2, 0), P(10, -2, 0), P(10, 2, 0), P(0, 2, 0) };
        var ceiling = new[] { P(0, -2, 3), P(10, -2, 3), P(10, 2, 3), P(0, 2, 3) };
        shape.Add(openTop ? ceiling : floor, openTop ? Vector3.UnitZ : -Vector3.UnitZ, portal: true);
        shape.Add(openTop ? floor : ceiling, openTop ? Vector3.UnitZ : -Vector3.UnitZ);
        shape.Add(new[] { P(0, -2, 0), P(10, -2, 0), P(10, -2, 3), P(0, -2, 3) }, -Vector3.UnitY, portal: true);
        shape.Add(new[] { P(0, 2, 0), P(10, 2, 0), P(10, 2, 3), P(0, 2, 3) }, Vector3.UnitY, portal: true);
        shape.Add(new[] { P(0, -2, 0), P(0, 2, 0), P(0, 2, 3), P(0, -2, 3) }, Vector3.UnitX);
        shape.Add(new[] { P(10, -2, 0), P(10, 2, 0), P(10, 2, 3), P(10, -2, 3) }, -Vector3.UnitX);
        var environment = new DatEnvironment(0x0D000001, new Dictionary<uint, DatCellStruct> { [0] = shape.Build() });
        var portals = new[] { (ushort)0, (ushort)2, (ushort)3 }
            .Select(id => Portal(id, portalSide: true, otherCell: id == 0 ? floorTo : (ushort)0xFFFF)).ToArray();
        return (new() { [1] = environment }, portals);
    }

    // Closed wedge: a four-metre descent, with a roof that dips below ground halfway
    // down. Side faces include what would be invisible cell portals in the DAT.
    private static Vector3[] Wedge(float roofStart, float roofEnd)
    {
        var triangles = new List<Vector3>();
        var a = new Vector3(10, 10, 0); var b = new Vector3(14, 10, 0);
        var c = new Vector3(14, 18, -4); var d = new Vector3(10, 18, -4);
        var e = new Vector3(10, 10, roofStart); var f = new Vector3(14, 10, roofStart);
        var g = new Vector3(14, 18, roofEnd); var h = new Vector3(10, 18, roofEnd);
        void Quad(Vector3 p, Vector3 q, Vector3 r, Vector3 s)
            => triangles.AddRange(new[] { p, q, r, p, r, s });
        Quad(a, b, c, d); Quad(h, g, f, e);
        Quad(b, a, e, f); Quad(c, b, f, g);
        Quad(d, c, g, h); Quad(a, d, h, e);
        return triangles.ToArray();
    }

    internal static int Run()
    {
        int failures = 0;
        void Area(string name, Vector3[] triangles, double expected,
            Func<float, float, float>? height = null, int lbX = 169, int lbY = 180)
        {
            var paths = TerrainCellIntersection.Build(triangles, lbX, lbY, height ?? ((_, _) => 0));
            double actual = Clipper.Area(paths);
            if (Math.Abs(actual - expected) <= 0.005) return;
            Console.Error.WriteLine($"FAIL {name}: area {actual:F6}, expected {expected:F6}");
            failures++;
        }
        Area("descending entrance", Wedge(2, -2), 16);
        Area("buried basement", Wedge(2, 2).Select(v => v - new Vector3(0, 0, 8)).ToArray(), 0);
        Area("room above terrain", Wedge(6, 6).Select(v => v + new Vector3(0, 0, 5)).ToArray(), 0);
        Area("coplanar floor", Wedge(2, 2).Select(v => new Vector3(v.X, v.Y, Math.Max(v.Z, 0))).ToArray(), 32);
        var rotation = Quaternion.CreateFromAxisAngle(Vector3.UnitZ, 0.37f);
        var moved = Wedge(2, -2).Select(v => Vector3.Transform(v, rotation) + new Vector3(30, 20, 7)).ToArray();
        Area("rotated placement across terrain splits", moved, 16, (_, _) => 7);
        // The terrain plane crosses the descending roof at y=12 instead of y=14.
        Area("sloping terrain", Wedge(2, -2), 8, (_, y) => 0.5f * (y - 10));
        Area("other terrain diagonal", Wedge(2, -2), 8, (_, y) => 0.5f * (y - 10), 0, 0);
        Area("outside block", Wedge(2, -2).Select(v => v + new Vector3(200, 0, 0)).ToArray(), 0);
        Area("empty geometry", Array.Empty<Vector3>(), 0);
        if (!PortalWinding())
        {
            Console.Error.WriteLine("FAIL adjacent cells must orient their shared portal oppositely");
            failures++;
        }
        var offset = new Vector3(20, 20, 0);
        var (passage, passagePortals) = Passage();
        // Terrain 0.2 m above the passage's floor portal: the landscape is the ground there.
        Area("open passage floor keeps terrain", EnvCells.ShapeVolumeTris(1, 0, passage, passagePortals, Quaternion.Identity)
            .Select(v => v + offset).ToArray(), 0, (_, _) => 0.2f);
        var (descent, descentPortals) = Passage(openTop: true);
        Area("outside opening above a descent still cuts", EnvCells.ShapeVolumeTris(1, 0, descent, descentPortals, Quaternion.Identity)
            .Select(v => v + offset).ToArray(), 40, (_, _) => 2f);
        // Turned upside down, the floor portal faces world down: a closed lid over a room buried
        // under the terrain, which cancels out instead of cutting.
        var flip = Quaternion.CreateFromAxisAngle(Vector3.UnitX, MathF.PI);
        Area("upside-down passage classifies its portal in world space", EnvCells.ShapeVolumeTris(1, 0, passage,
                passagePortals, flip).Select(v => Vector3.Transform(v, flip) + offset).ToArray(), 0, (_, _) => 1f);
        // Coplanar floors and roofs exclude portals onto the landscape, but keep a portal into
        // another cell of the building: its space continues through it.
        void Surfaces(string name, ushort floorTo, int expectedTris, int expectedFloor)
        {
            var (cache, portals) = Passage(floorTo: floorTo);
            var surface = EnvCells.ShapeSurfaceTris(1, 0, cache, portals);
            int floor = 0;
            for (int t = 0; t + 2 < surface.Length; t += 3)
                if (Math.Abs(Vector3.Normalize(Vector3.Cross(surface[t + 1] - surface[t],
                        surface[t + 2] - surface[t])).Z) > 0.5f && surface[t].Z == 0)
                    floor++;
            if (surface.Length == 3 * expectedTris && floor == expectedFloor) return;
            Console.Error.WriteLine($"FAIL {name}: {surface.Length / 3} triangles, {floor} at floor level; " +
                                    $"expected {expectedTris} and {expectedFloor}");
            failures++;
        }
        Surfaces("outside floor portal is not a surface", 0xFFFF, 6, 0);
        Surfaces("storey opening is a surface", 0x0101, 8, 2);
        Console.WriteLine($"terrain-cut-self-test: {(failures == 0 ? "PASS" : "FAIL")} ({failures} failures)");
        return failures == 0 ? 0 : 1;
    }
}
