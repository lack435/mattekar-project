using System.Buffers.Binary;
using System.Numerics;
using DatPipe.Dat;

namespace DatPipe;

// Synthetic DAT records exercise the actual accumulators without shipping or opening retail DATs.
internal static class PolygonSideFixtures
{
    internal record Case(string Name, PolygonSides Sides, PolygonStippling Stippling,
        int CellSides, int ObjectSides, bool Portal = false);

    internal static readonly Case[] Cases =
    {
        new("one-sided", PolygonSides.Single, PolygonStippling.None, 1, 1),
        new("two-sided", PolygonSides.Double, PolygonStippling.None, 2, 2),
        new("distinct-negative", PolygonSides.Both, PolygonStippling.None, 2, 2),
        new("negative-only-cell", PolygonSides.Both, PolygonStippling.NoPosUVs, 1, 2),
        new("untextured-negative", PolygonSides.Both, PolygonStippling.NoNegUVs, 1, 2),
        new("solid-dart", PolygonSides.Single, PolygonStippling.NoPosUVs, 0, 1),
        new("solid-two-sided", PolygonSides.Double, PolygonStippling.NoPosUVs, 0, 2),
        new("portal", PolygonSides.Single, PolygonStippling.NoPosUVs, 0, 0, true),
        new("textured-portal", PolygonSides.Double, PolygonStippling.None, 2, 2, true),
        new("negative-only-portal", PolygonSides.Both, PolygonStippling.NoPosUVs, 1, 1, true),
        new("positive-only-portal", PolygonSides.Both, PolygonStippling.NoNegUVs, 1, 1, true),
    };

    internal static DatCellStruct Shape(Case test)
    {
        using var bytes = new MemoryStream();
        using var writer = new BinaryWriter(bytes);
        writer.Write(1); // CVertexArray.VertexType
        writer.Write(4u);
        for (ushort index = 0; index < 4; ++index)
        {
            writer.Write(index);
            writer.Write((ushort)2); // UV count
            writer.Write(0f);
            writer.Write(index is 1 or 2 ? 1f : 0f);
            writer.Write(index >= 2 ? 1f : 0f);
            writer.Write(1f); writer.Write(0f); writer.Write(0f); // normal +X
            writer.Write(0.25f); writer.Write(0.4f);
            writer.Write(0.75f); writer.Write(0.8f);
        }
        writer.Write((ushort)0); // polygon id
        writer.Write((byte)4);
        writer.Write((byte)test.Stippling);
        writer.Write((int)test.Sides);
        writer.Write((short)0);
        writer.Write((short)1);
        for (short index = 0; index < 4; ++index) writer.Write(index);
        if (!test.Stippling.HasFlag(PolygonStippling.NoPosUVs))
            for (int index = 0; index < 4; ++index) writer.Write((byte)0);
        if (test.Sides == PolygonSides.Both && !test.Stippling.HasFlag(PolygonStippling.NoNegUVs))
            for (int index = 0; index < 4; ++index) writer.Write((byte)1);
        var cursor = new DatCursor(bytes.ToArray());
        var vertices = DatVertexArray.Unpack(ref cursor);
        return new DatCellStruct(0, vertices, DatPolygon.UnpackList(ref cursor, 1));
    }

    internal static DatGfxObj Object(DatCellStruct shape, bool portal)
    {
        DatBspNode? drawing = null;
        if (portal)
        {
            using var bytes = new MemoryStream();
            using var writer = new BinaryWriter(bytes);
            writer.Write(0x504F5254u); // PORT
            for (int field = 0; field < 4; ++field) writer.Write(0f); // plane
            for (int leaf = 0; leaf < 2; ++leaf)
            {
                writer.Write(0x4C454146u); // LEAF
                writer.Write(leaf);
            }
            for (int field = 0; field < 4; ++field) writer.Write(0f); // sphere
            writer.Write(0u); // InPolys count
            writer.Write(1u); // portal count
            writer.Write((short)0); // polygon id
            writer.Write((short)0); // portal index
            var cursor = new DatCursor(bytes.ToArray());
            drawing = DatBspNode.Unpack(ref cursor, BspTreeType.Drawing);
        }
        // Synthetic surface identities, no DAT lookup.
        return new DatGfxObj(0x01000001, new uint[] { 11, 22 }, shape.VertexArray, shape.Polygons, drawing);
    }

    internal static void Check(Case test, bool cell, bool runtime,
        IReadOnlyList<(Vector3 Position, Vector3 Normal, Vector2 Uv)> vertices,
        IReadOnlyDictionary<uint, List<uint>> sections)
    {
        var expectedSides = cell ? test.CellSides : test.ObjectSides;
        var triangles = sections.Values.Sum(indices => indices.Count) / 3;
        if (vertices.Count != 4 * expectedSides || triangles != 2 * expectedSides)
            throw new InvalidOperationException(
                $"{test.Name}: {(cell ? "cell" : "object")} {(runtime ? "ACSM" : "glTF")} " +
                $"emitted {vertices.Count} vertices / {triangles} triangles, expected {expectedSides} quad sides");
        int positiveTriangles = 0, negativeTriangles = 0;
        foreach (var (surface, indices) in sections)
        {
            for (var index = 0; index < indices.Count; index += 3)
            {
                var a = vertices[(int)indices[index]];
                var b = vertices[(int)indices[index + 1]];
                var c = vertices[(int)indices[index + 2]];
                var front = runtime ? Vector3.Cross(c.Position - a.Position, b.Position - a.Position)
                    : Vector3.Cross(b.Position - a.Position, c.Position - a.Position);
                var negative = front.X < 0;
                if (negative) ++negativeTriangles; else ++positiveTriangles;
                uint expectedSurface = negative && test.Sides == PolygonSides.Both ? 22u : 11u;
                bool negativeUv = negative && test.Sides == PolygonSides.Both &&
                    !test.Stippling.HasFlag(PolygonStippling.NoNegUVs);
                var expectedUv = negativeUv ? new Vector2(0.75f, 0.8f) : new Vector2(0.25f, 0.4f);
                foreach (var vertex in new[] { a, b, c })
                    if (Vector3.Dot(front, vertex.Normal) <= 0 || vertex.Uv != expectedUv ||
                        surface != expectedSurface)
                        throw new InvalidOperationException($"{test.Name}: wrong side material, UV, winding or normal");
            }
        }
        var expectedPositive = expectedSides == 0 ||
            ((cell || test.Portal) && test.Stippling.HasFlag(PolygonStippling.NoPosUVs)) ? 0 : 2;
        if (positiveTriangles != expectedPositive || negativeTriangles != expectedSides * 2 - expectedPositive)
            throw new InvalidOperationException($"{test.Name}: wrong front/back triangle counts");
    }
}

internal static partial class RuntimeContentArchive
{
    private static void PolygonSidesSelfTest()
    {
        foreach (var test in PolygonSideFixtures.Cases)
        {
            var shape = PolygonSideFixtures.Shape(test);
            var gfx = PolygonSideFixtures.Object(shape, test.Portal);
            try
            {
                var vertices = new List<(Vector3 Position, Vector3 Normal, Vector2 Uv)>();
                var sections = new SortedDictionary<uint, List<uint>>();
                AccumulateStaticGfx(0x01000001, gfx, 0, null, null, vertices, sections);
                var payload = SerializeAcsm(test.Name, vertices, sections, out _, out _, out _, out _);
                CheckPayload(test, false, payload);
            }
            catch (EmptyRuntimeMeshException) when (test.ObjectSides == 0) { }
            try
            {
                var payload = BuildEnvCellShapePayload(0x0BAD0001, shape,
                    new (uint, int[])[] { (11, new[] { 0 }), (22, new[] { 1 }) },
                    out _, out _, out _, out _);
                CheckPayload(test, true, payload);
            }
            catch (EmptyRuntimeMeshException) when (test.CellSides == 0) { }
        }
        EnvCellSlotFallbackSelfTest();
        Console.WriteLine("polygon-sides ACSM: one-sided, shared-back, distinct-back, missing-UV and dart cases passed");
    }

    private static void EnvCellSlotFallbackSelfTest()
    {
        const uint shapeKey = 0x0BAD0002;
        const uint surface = 0x08000001;
        var shape = PolygonSideFixtures.Shape(
            new("slot-fallback", PolygonSides.Both, PolygonStippling.None, 2, 2));

        void Check(List<List<uint>> variants)
        {
            var slots = EnvCells.BuildShapeSlots(shapeKey, shape, variants);
            if (slots is null || slots.Count != 1 || slots[0].repId != surface ||
                !slots[0].memberIndices.SequenceEqual(new[] { 0, 1 }))
                throw new InvalidOperationException("envcell slot fallback lost a face or its representative");
            BuildEnvCellShapePayload(shapeKey, shape, slots, out _, out var triangles,
                out var sections, out var surfaceIds);
            if (triangles != 4 || sections != 1 || !surfaceIds.SetEquals(new[] { surface }))
                throw new InvalidOperationException("envcell slot fallback did not keep both faces in the mesh");
        }

        Check(new() { new() { surface, surface }, new() { surface } }); // Two classes share one ID.
        Check(new() { new() { surface } }); // The second face's index is missing from every variant.

        const uint alternate = 0x08000002;
        var reassigned = EnvCells.BuildShapeSlots(shapeKey, shape,
            new() { new() { surface, surface }, new() { alternate, surface } });
        if (reassigned is null || reassigned.Count != 2 ||
            reassigned[0].repId != alternate || !reassigned[0].memberIndices.SequenceEqual(new[] { 0 }) ||
            reassigned[1].repId != surface || !reassigned[1].memberIndices.SequenceEqual(new[] { 1 }))
            throw new InvalidOperationException("envcell slot allocation missed a unique assignment");
    }

    private static void CheckPayload(PolygonSideFixtures.Case test, bool cell, byte[] payload)
    {
        int Read(int offset) => checked((int)BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(offset, 4)));
        var vertices = new List<(Vector3 Position, Vector3 Normal, Vector2 Uv)>();
        var sections = new SortedDictionary<uint, List<uint>>();
        int vertexStart = Read(36), indexStart = Read(40);
        for (int index = 0; index < Read(20); ++index)
        {
            int offset = vertexStart + index * 32;
            Vector3 Vector(int field) => new(BitConverter.ToSingle(payload, offset + field),
                BitConverter.ToSingle(payload, offset + field + 4), BitConverter.ToSingle(payload, offset + field + 8));
            vertices.Add((Vector(0), Vector(12),
                new Vector2(BitConverter.ToSingle(payload, offset + 24), BitConverter.ToSingle(payload, offset + 28))));
        }
        for (int index = 0; index < Read(28); ++index)
        {
            int offset = Read(32) + index * 16;
            var indices = new List<uint>();
            for (int corner = 0; corner < Read(offset + 8); ++corner)
                indices.Add((uint)Read(indexStart + (Read(offset + 4) + corner) * 4));
            sections.Add((uint)Read(offset), indices);
        }
        PolygonSideFixtures.Check(test, cell, true, vertices, sections);
    }
}

internal static partial class Exporter
{
    private sealed partial class Gltf
    {
        public static void PolygonSidesSelfTest()
        {
            foreach (var test in PolygonSideFixtures.Cases)
            {
                var shape = PolygonSideFixtures.Shape(test);
                var gfx = PolygonSideFixtures.Object(shape, test.Portal);
                var exporter = new Gltf("");
                var bySurface = new Dictionary<uint, SurfaceMesh>();
                exporter.AccumulateGeom(bySurface, gfx.Polygons,
                    DrawingPortalPolygons(gfx),
                    gfx.VertexArray, gfx.Surfaces, 0, null);
                CheckSurfaces(test, false, bySurface);
                var byClass = AccumulateCellStruct(shape,
                    new (uint, int[])[] { (11, new[] { 0 }), (22, new[] { 1 }) }, test.Name);
                CheckSurfaces(test, true, new Dictionary<uint, SurfaceMesh>
                    { [11] = byClass[0], [22] = byClass[1] });
            }
            Console.WriteLine("polygon-sides glTF: object and cell winding, surfaces, UVs and normals passed");
        }

        private static void CheckSurfaces(PolygonSideFixtures.Case test, bool cell,
            Dictionary<uint, SurfaceMesh> surfaces)
        {
            var vertices = new List<(Vector3 Position, Vector3 Normal, Vector2 Uv)>();
            var sections = new SortedDictionary<uint, List<uint>>();
            foreach (var (surface, mesh) in surfaces)
            {
                uint offset = (uint)vertices.Count;
                for (int index = 0; index < mesh.Positions.Count; ++index)
                    vertices.Add((mesh.Positions[index], mesh.Normals[index], mesh.UVs[index]));
                sections.Add(surface, mesh.Indices.Select(index => index + offset).ToList());
            }
            PolygonSideFixtures.Check(test, cell, false, vertices, sections);
        }
    }
}
