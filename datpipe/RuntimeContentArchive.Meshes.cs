using System.Buffers.Binary;
using System.Drawing;
using System.Drawing.Imaging;
using System.Numerics;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    private static uint StaticMeshSurfaceId(IReadOnlyList<uint> geometrySurfaces,
        IReadOnlyList<uint>? rootSurfaces, int surfaceIndex)
    {
        var surfaces = rootSurfaces ?? geometrySurfaces;
        return surfaceIndex >= 0 && surfaceIndex < surfaces.Count ? surfaces[surfaceIndex] : 0u;
    }

    private static void AccumulateStaticGfx(uint sourceId, DatGfxObj gfx, int partKey,
        (Quaternion Rotation, Vector3 Scale, Vector3 Translation)? transform,
        IReadOnlyList<uint>? surfaceOverride,
        List<(Vector3 Position, Vector3 Normal, Vector2 Uv)> vertices,
        SortedDictionary<uint, List<uint>> sections)
    {
        var vertexMap = new Dictionary<
            (int Part, short Vertex, byte Uv, bool Negative, int FallbackPolygon, int FallbackFan),
            uint>();
        var drawingPortals = Exporter.DrawingPortalPolygons(gfx);
        Vector3 OutputPosition(short vertexId)
        {
            if (vertexId < 0 ||
                !gfx.VertexArray.Vertices.ContainsKey(checked((ushort)vertexId)))
                throw new InvalidDataException(
                    $"model 0x{sourceId:X8} references missing vertex {vertexId}");
            var position = gfx.VertexArray.Vertices[(ushort)vertexId].Origin;
            if (transform is { } value)
                position = Vector3.Transform(
                    position * value.Scale, value.Rotation) + value.Translation;
            return new Vector3(
                position.X * 100.0f, -position.Y * 100.0f, position.Z * 100.0f);
        }
        foreach (var polygonPair in gfx.Polygons.OrderBy(pair => pair.Key))
        {
            var polygon = polygonPair.Value;
            if (polygon.VertexIds.Count < 3)
                continue;
            foreach (var face in Exporter.ObjectDrawFaces(polygon,
                         surfaceOverride ?? gfx.Surfaces, drawingPortals.Contains(polygonPair.Key)))
            {
                var negative = face == Exporter.PolygonDrawFace.Negative;
                var surfaceIndex = face == Exporter.PolygonDrawFace.Positive
                    ? polygon.PosSurface : polygon.NegSurface;
                var surfaceId = StaticMeshSurfaceId(gfx.Surfaces, surfaceOverride, surfaceIndex);
                if (!sections.TryGetValue(surfaceId, out var indices))
                {
                    indices = new List<uint>();
                    sections.Add(surfaceId, indices);
                }
                for (var fan = 1; fan < polygon.VertexIds.Count - 1; ++fan)
                {
                    // Exporter.RuntimeCornerOrder owns the emission order for BOTH ACSM producers
                    // (issue #1426); the fallback normal below is UE's front face for that order.
                    (int a, int b, int c) = Exporter.RuntimeCornerOrder(fan, negative);
                    var fallbackNormal = Vector3.Cross(
                        OutputPosition(polygon.VertexIds[c]) - OutputPosition(polygon.VertexIds[a]),
                        OutputPosition(polygon.VertexIds[b]) - OutputPosition(polygon.VertexIds[a]));
                    if (!float.IsFinite(fallbackNormal.X) || !float.IsFinite(fallbackNormal.Y) ||
                        !float.IsFinite(fallbackNormal.Z) || fallbackNormal.LengthSquared() <= 1.0e-12f)
                        fallbackNormal = Vector3.UnitZ;
                    else
                        fallbackNormal = Vector3.Normalize(fallbackNormal);
                    foreach (var corner in new[] { a, b, c })
                    {
                        var vertexId = polygon.VertexIds[corner];
                        var uvIndex = Exporter.DrawUvIndex(
                            polygon.PosUVIndices, polygon.NegUVIndices, corner, negative);
                        if (vertexId < 0 ||
                            !gfx.VertexArray.Vertices.ContainsKey(checked((ushort)vertexId)))
                            throw new InvalidDataException(
                                $"model 0x{sourceId:X8} references missing vertex {vertexId}");
                        DatVertex source = gfx.VertexArray.Vertices[(ushort)vertexId];
                        Vector3 normal = negative ? -source.Normal : source.Normal;
                        if (transform is { } normalTransform)
                            normal = Vector3.Transform(normal, normalTransform.Rotation);
                        normal = new Vector3(normal.X, -normal.Y, normal.Z);
                        var useFallback = !float.IsFinite(normal.X) || !float.IsFinite(normal.Y) ||
                            !float.IsFinite(normal.Z) || normal.LengthSquared() <= 1.0e-12f;
                        var key = (partKey, vertexId, uvIndex, negative,
                            useFallback ? checked((int)polygonPair.Key) : -1,
                            useFallback ? fan : -1);
                        if (!vertexMap.TryGetValue(key, out var outputIndex))
                        {
                            var position = OutputPosition(vertexId);
                            normal = useFallback ? fallbackNormal : Vector3.Normalize(normal);
                            var sourceUv = uvIndex < source.UVs.Count ? source.UVs[uvIndex] : null;
                            var uv = sourceUv is null
                                ? Vector2.Zero : new Vector2(sourceUv.U, sourceUv.V);
                            outputIndex = checked((uint)vertices.Count);
                            vertices.Add((position, normal, uv));
                            vertexMap.Add(key, outputIndex);
                        }
                        indices.Add(outputIndex);
                    }
                }
            }
        }
    }

    private static byte[] BuildStaticMeshPayload(
        uint sourceId,
        out int vertexCount,
        out int triangleCount,
        out int sectionCount,
        out SortedSet<uint> sourceRecords,
        out SortedSet<uint> surfaceIds,
        IReadOnlyList<uint>? surfaceOverride = null,
        IReadOnlyList<DatFrame>? placementFrames = null,
        bool rawGfxObj = false)
    {
        if ((sourceId >> 24) is not (0x01 or 0x02))
            throw new ArgumentException("runtime static mesh source id must be a 0x01 or 0x02 DAT id");
        var vertices = new List<(Vector3 Position, Vector3 Normal, Vector2 Uv)>();
        var sections = new SortedDictionary<uint, List<uint>>();
        sourceRecords = new SortedSet<uint> { sourceId };

        void EmitGfx(DatGfxObj gfx, int partKey,
            (Quaternion Rotation, Vector3 Scale, Vector3 Translation)? transform) =>
            AccumulateStaticGfx(sourceId, gfx, partKey, transform, surfaceOverride, vertices, sections);

        if ((sourceId >> 24) == 0x01)
        {
            // A GfxObj record is drawn as a part (a body part, a part swap, a clothing follower, a
            // rig piece), so it carries the part's close-range degrade level (#3414). Particle
            // meshes pass rawGfxObj: their runtime selects each degrade level by its own record.
            var drawnId = rawGfxObj ? sourceId : DegradeVisibility.ClosestDrawnGfxObj(sourceId);
            if (drawnId != 0)
            {
                sourceRecords.Add(drawnId);
                EmitGfx(Dats.Portal.Get<DatGfxObj>(drawnId), 0, null);
            }
        }
        else
        {
            DatSetup setup = Dats.Portal.Get<DatSetup>(sourceId);
            // A placement override poses the parts by a specific wield/hold frame (a per-placement
            // mesh variant, issue #1515); without one the canonical Resting/Default bake is used.
            var frames = placementFrames ?? Exporter.CanonicalFrames(setup);
            for (var partIndex = 0; partIndex < setup.Parts.Count; ++partIndex)
            {
                var partId = setup.Parts[partIndex];
                if ((partId >> 24) != 0x01 || !Dats.Portal.Contains(partId))
                    continue;
                sourceRecords.Add(partId);
                var scale = partIndex < setup.DefaultScale.Count
                    ? setup.DefaultScale[partIndex] : Vector3.One;
                // A negative scale component is a reflection: it would reverse the geometric
                // winding while the normal (rotated only, below) kept its handedness, putting UE's
                // front face back on the wrong side of the authored normal for that part alone.
                // No retail Setup does this -- 0 of 22,960 part slots across 5,935 setups carry a
                // negative component -- so this fails loudly rather than emitting silently wrong
                // geometry if that ever stops being true.
                if (scale.X < 0.0f || scale.Y < 0.0f || scale.Z < 0.0f)
                    throw new InvalidDataException(
                        $"setup 0x{sourceId:X8} part {partIndex} has a mirrored DefaultScale " +
                        $"({scale.X}, {scale.Y}, {scale.Z}); runtime winding assumes a " +
                        "determinant-positive part transform");
                DatFrame? frame = frames is not null && partIndex < frames.Count
                    ? frames[partIndex] : null;
                (Quaternion, Vector3, Vector3)? transform = frame is not null
                    ? (frame.Orientation, scale, frame.Origin)
                    : scale != Vector3.One
                        ? (Quaternion.Identity, scale, Vector3.Zero)
                        : null;
                // A part draws its close-range degrade level, as CPhysicsPart does (#3413), and
                // nothing where that level is null: collision-only markers (#3416). A Setup left
                // empty bakes as empty by design; the streamer keeps its lights and particles.
                var drawnId = DegradeVisibility.ClosestDrawnGfxObj(partId);
                if (drawnId == 0)
                    continue;
                sourceRecords.Add(drawnId);
                EmitGfx(Dats.Portal.Get<DatGfxObj>(drawnId),
                    partIndex, transform);
            }
        }
        return SerializeAcsm($"model 0x{sourceId:X8}", vertices, sections,
            out vertexCount, out triangleCount, out sectionCount, out surfaceIds);
    }

    // Serialize an accumulated (vertices, surface-keyed sections) mesh into the ACSM v1 payload the
    // runtime static-mesh constructor reads. Shared by every runtime ACSM producer (GfxObj/Setup
    // models and, for ADR 0033 P3 envcells, per-shape DatCellStruct geometry) so the byte layout stays
    // in one place. `label` names the source in error messages only.
    private static byte[] SerializeAcsm(
        string label,
        List<(Vector3 Position, Vector3 Normal, Vector2 Uv)> vertices,
        SortedDictionary<uint, List<uint>> sections,
        out int vertexCount,
        out int triangleCount,
        out int sectionCount,
        out SortedSet<uint> surfaceIds)
    {
        var indexCount = sections.Values.Sum(values => values.Count);
        if (vertices.Count == 0 || indexCount == 0 || indexCount % 3 != 0)
            throw new EmptyRuntimeMeshException(
                $"{label} has no valid static triangles");
        if (vertices.Count > 5_000_000 || indexCount > 15_000_000 || sections.Count > 65_536)
            throw new InvalidDataException($"{label} exceeds runtime mesh bounds");

        const int meshHeaderBytes = 64;
        const int sectionBytes = 16;
        const int vertexBytes = 32;
        var sectionTableBytes = checked(sections.Count * sectionBytes);
        var vertexTableBytes = checked(vertices.Count * vertexBytes);
        var payload = new byte[checked(meshHeaderBytes + sectionTableBytes +
                                       vertexTableBytes + indexCount * sizeof(uint))];
        "ACSM"u8.CopyTo(payload);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(4, 2), 1);
        BinaryPrimitives.WriteUInt16LittleEndian(payload.AsSpan(6, 2), 0);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(8, 4), meshHeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(12, 4), sectionBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(16, 4), vertexBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(20, 4), (uint)vertices.Count);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(24, 4), (uint)indexCount);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(28, 4), (uint)sections.Count);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(32, 4), meshHeaderBytes);
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(36, 4),
            checked((uint)(meshHeaderBytes + sectionTableBytes)));
        BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(40, 4),
            checked((uint)(meshHeaderBytes + sectionTableBytes + vertexTableBytes)));
        var sectionOffset = meshHeaderBytes;
        var firstIndex = 0;
        foreach (var (surfaceId, indices) in sections)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(sectionOffset, 4), surfaceId);
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(sectionOffset + 4, 4), (uint)firstIndex);
            BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(sectionOffset + 8, 4), (uint)indices.Count);
            sectionOffset += sectionBytes;
            firstIndex += indices.Count;
        }
        var vertexOffset = meshHeaderBytes + sectionTableBytes;
        foreach (var vertex in vertices)
        {
            WriteFloat(payload, vertexOffset, vertex.Position.X);
            WriteFloat(payload, vertexOffset + 4, vertex.Position.Y);
            WriteFloat(payload, vertexOffset + 8, vertex.Position.Z);
            WriteFloat(payload, vertexOffset + 12, vertex.Normal.X);
            WriteFloat(payload, vertexOffset + 16, vertex.Normal.Y);
            WriteFloat(payload, vertexOffset + 20, vertex.Normal.Z);
            WriteFloat(payload, vertexOffset + 24, vertex.Uv.X);
            WriteFloat(payload, vertexOffset + 28, vertex.Uv.Y);
            vertexOffset += vertexBytes;
        }
        var indexOffset = meshHeaderBytes + sectionTableBytes + vertexTableBytes;
        foreach (var indices in sections.Values)
        {
            foreach (var index in indices)
            {
                BinaryPrimitives.WriteUInt32LittleEndian(payload.AsSpan(indexOffset, 4), index);
                indexOffset += sizeof(uint);
            }
        }
        vertexCount = vertices.Count;
        triangleCount = indexCount / 3;
        sectionCount = sections.Count;
        surfaceIds = new SortedSet<uint>(sections.Keys);
        return payload;
    }

    // ADR 0033 P3 envcells: build an ACSM payload for one EnvCell shape's interior CellStruct
    // geometry, sectioned by the SAME representative surface id per slot that export-envcells bakes
    // into the glTF slot ("surface_0x{repId:X8}") and records in envcell_shapes.json. The caller
    // passes the exact slot list it computed for the glTF, keeping the runtime section->surface
    // correspondence in lockstep. Mirrors the DatGfxObj accumulation in BuildStaticMeshPayload (AC->UE
    // (x,-y,z)*100, AC corner order preserved so UE's front face is the authored-normal side,
    // per-corner vertex dedup, finite-normal fallback), but there is no part transform (a shape is
    // a single CellStruct) and the section key is the slot rep id.
    internal static byte[] BuildEnvCellShapePayload(
        uint shapeKey,
        DatCellStruct cs,
        IReadOnlyList<(uint repId, int[] memberIndices)> slots,
        out int vertexCount,
        out int triangleCount,
        out int sectionCount,
        out SortedSet<uint> surfaceIds)
    {
        var vertices = new List<(Vector3 Position, Vector3 Normal, Vector2 Uv)>();
        var sections = new SortedDictionary<uint, List<uint>>();
        var indexToRep = new Dictionary<int, uint>();
        foreach (var (repId, memberIndices) in slots)
            foreach (var m in memberIndices)
                indexToRep[m] = repId;
        var vertexMap = new Dictionary<
            (short Vertex, byte Uv, bool Negative, int FallbackPolygon, int FallbackFan), uint>();
        Vector3 OutputPosition(short vertexId)
        {
            if (vertexId < 0 || !cs.VertexArray.Vertices.ContainsKey(checked((ushort)vertexId)))
                throw new InvalidDataException(
                    $"envcell shape 0x{shapeKey:X8} references missing vertex {vertexId}");
            var position = cs.VertexArray.Vertices[(ushort)vertexId].Origin;
            return new Vector3(position.X * 100.0f, -position.Y * 100.0f, position.Z * 100.0f);
        }
        foreach (var polygonPair in cs.Polygons.OrderBy(pair => pair.Key))
        {
            var polygon = polygonPair.Value;
            if (polygon.VertexIds.Count < 3)
                continue;
            foreach (var face in Exporter.CellDrawFaces(polygon))
            {
                var negative = face == Exporter.PolygonDrawFace.Negative;
                var surfaceIndex = Exporter.DrawSurfaceIndex(polygon, face);
                // The slot classes cover every surface index a >=3-vertex polygon uses; bucket the
                // (unreachable) miss into the first slot's rep, exactly as AddCellStructByClass does.
                uint surfaceId = indexToRep.TryGetValue(surfaceIndex, out var rep)
                    ? rep : (slots.Count > 0 ? slots[0].repId : 0u);
                if (!sections.TryGetValue(surfaceId, out var indices))
                {
                    indices = new List<uint>();
                    sections.Add(surfaceId, indices);
                }
                for (var fan = 1; fan < polygon.VertexIds.Count - 1; ++fan)
                {
                    (int a, int b, int c) = Exporter.RuntimeCornerOrder(fan, negative);
                    var fallbackNormal = Vector3.Cross(
                        OutputPosition(polygon.VertexIds[c]) - OutputPosition(polygon.VertexIds[a]),
                        OutputPosition(polygon.VertexIds[b]) - OutputPosition(polygon.VertexIds[a]));
                    if (!float.IsFinite(fallbackNormal.X) || !float.IsFinite(fallbackNormal.Y) ||
                        !float.IsFinite(fallbackNormal.Z) || fallbackNormal.LengthSquared() <= 1.0e-12f)
                        fallbackNormal = Vector3.UnitZ;
                    else
                        fallbackNormal = Vector3.Normalize(fallbackNormal);
                    foreach (var corner in new[] { a, b, c })
                    {
                        var vertexId = polygon.VertexIds[corner];
                        var uvIndex = Exporter.DrawUvIndex(
                            polygon.PosUVIndices, polygon.NegUVIndices, corner, negative);
                        if (vertexId < 0 ||
                            !cs.VertexArray.Vertices.ContainsKey(checked((ushort)vertexId)))
                            throw new InvalidDataException(
                                $"envcell shape 0x{shapeKey:X8} references missing vertex {vertexId}");
                        DatVertex source = cs.VertexArray.Vertices[(ushort)vertexId];
                        Vector3 normal = negative ? -source.Normal : source.Normal;
                        normal = new Vector3(normal.X, -normal.Y, normal.Z);
                        var useFallback = !float.IsFinite(normal.X) || !float.IsFinite(normal.Y) ||
                            !float.IsFinite(normal.Z) || normal.LengthSquared() <= 1.0e-12f;
                        var key = (vertexId, uvIndex, negative,
                            useFallback ? checked((int)polygonPair.Key) : -1,
                            useFallback ? fan : -1);
                        if (!vertexMap.TryGetValue(key, out var outputIndex))
                        {
                            var position = OutputPosition(vertexId);
                            normal = useFallback ? fallbackNormal : Vector3.Normalize(normal);
                            var sourceUv = uvIndex < source.UVs.Count ? source.UVs[uvIndex] : null;
                            var uv = sourceUv is null
                                ? Vector2.Zero : new Vector2(sourceUv.U, sourceUv.V);
                            outputIndex = checked((uint)vertices.Count);
                            vertices.Add((position, normal, uv));
                            vertexMap.Add(key, outputIndex);
                        }
                        indices.Add(outputIndex);
                    }
                }
            }
        }
        return SerializeAcsm($"envcell shape 0x{shapeKey:X8}", vertices, sections,
            out vertexCount, out triangleCount, out sectionCount, out surfaceIds);
    }

    // A synthetic CellStruct carrying one quad in the AC Y-Z plane, authored normal +X, built by
    // replaying the DAT byte layout through the reader's own Unpack. Draw side is chosen by the
    // stippling/cull pair exactly as a real polygon's is.
    private static DatCellStruct SyntheticWindingShape(bool negativeDraw)
    {
        var quad = new[]
        {
            new Vector3(0.0f, 0.0f, 0.0f), new Vector3(0.0f, 1.0f, 0.0f),
            new Vector3(0.0f, 1.0f, 1.0f), new Vector3(0.0f, 0.0f, 1.0f),
        };
        // (v1-v0) x (v2-v0) = +X for both fans, so the authored normal agrees with the AC-space
        // winding -- the convention the real corpus uses (datpipe envcell-dedupe-audit: 2 of
        // 28,244 polygons differ).
        var authoredNormal = new Vector3(1.0f, 0.0f, 0.0f);

        var vertexBytes = new MemoryStream();
        var vertexWriter = new BinaryWriter(vertexBytes);
        vertexWriter.Write(1);                            // CVertexArray.VertexType
        vertexWriter.Write((uint)quad.Length);
        for (var index = 0; index < quad.Length; ++index)
        {
            vertexWriter.Write((ushort)index);            // dictionary key
            vertexWriter.Write((ushort)1);                // SWVertex.numUVs
            vertexWriter.Write(quad[index].X); vertexWriter.Write(quad[index].Y); vertexWriter.Write(quad[index].Z);
            vertexWriter.Write(authoredNormal.X); vertexWriter.Write(authoredNormal.Y); vertexWriter.Write(authoredNormal.Z);
            vertexWriter.Write(index == 1 || index == 2 ? 1.0f : 0.0f);
            vertexWriter.Write(index >= 2 ? 1.0f : 0.0f);
        }
        var vertexCursor = new DatCursor(vertexBytes.ToArray());
        var vertices = DatVertexArray.Unpack(ref vertexCursor);

        var stippling = negativeDraw ? PolygonStippling.NoPosUVs : PolygonStippling.None;
        var sidesType = negativeDraw ? PolygonSides.Both : PolygonSides.Single;
        var polygonBytes = new MemoryStream();
        var polygonWriter = new BinaryWriter(polygonBytes);
        polygonWriter.Write((ushort)0);                   // polygon id
        polygonWriter.Write((byte)quad.Length);           // NumPts
        polygonWriter.Write((byte)stippling);
        polygonWriter.Write((int)sidesType);
        polygonWriter.Write((short)0);                    // PosSurface
        polygonWriter.Write((short)0);                    // NegSurface
        for (short index = 0; index < quad.Length; ++index) polygonWriter.Write(index);
        // A polygon reads a positive UV stream unless NoPosUVs, and a negative one only for Both
        // without NoNegUVs; write whichever side this case draws with.
        for (var index = 0; index < quad.Length; ++index) polygonWriter.Write((byte)0);
        var polygonCursor = new DatCursor(polygonBytes.ToArray());
        return new DatCellStruct(0, vertices, DatPolygon.UnpackList(ref polygonCursor, 1));
    }

    // Issue #1426: UE's front face must be the side an ACSM triangle's authored normals point to.
    // UE derives it as Cross(P2-P0, P1-P0) -- the reversed cross product its left-handed space uses
    // (FStaticMeshOperations::ComputeTriangleTangentsAndNormals) -- so this is what
    // `ac.EnvCellShell <cell> faces` reports live, checked here without a DAT or an engine.
    private static void StaticMeshWindingSelfTest()
    {
        foreach (var negativeDraw in new[] { false, true })
        {
            var payload = BuildEnvCellShapePayload(
                0x0BAD0001, SyntheticWindingShape(negativeDraw),
                new (uint, int[])[] { (0x08000001u, new[] { 0 }) },
                out var vertexCount, out var triangleCount, out _, out _);
            // A 4-gon fans into 2 triangles; the corner dedup key is per (vertex, uv, side), so
            // all four source vertices survive as four output vertices.
            if (vertexCount != 4 || triangleCount != 2)
                throw new InvalidOperationException(
                    $"winding self-test shape emitted {vertexCount} vertices / {triangleCount} " +
                    "triangles, expected 4 / 2");
            var vertexOffset = BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(36, 4));
            var indexOffset = BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(40, 4));
            var indexCount = BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan(24, 4));
            Vector3 Read(uint index, int field) => new(
                BitConverter.ToSingle(payload, (int)vertexOffset + (int)index * 32 + field),
                BitConverter.ToSingle(payload, (int)vertexOffset + (int)index * 32 + field + 4),
                BitConverter.ToSingle(payload, (int)vertexOffset + (int)index * 32 + field + 8));
            for (uint corner = 0; corner + 2 < indexCount; corner += 3)
            {
                var i0 = BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan((int)indexOffset + (int)corner * 4, 4));
                var i1 = BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan((int)indexOffset + (int)(corner + 1) * 4, 4));
                var i2 = BinaryPrimitives.ReadUInt32LittleEndian(payload.AsSpan((int)indexOffset + (int)(corner + 2) * 4, 4));
                var frontFace = Vector3.Cross(Read(i2, 0) - Read(i0, 0), Read(i1, 0) - Read(i0, 0));
                foreach (var index in new[] { i0, i1, i2 })
                    if (Vector3.Dot(frontFace, Read(index, 12)) <= 0.0f)
                        throw new InvalidOperationException(
                            $"ACSM triangle {corner / 3} (negativeDraw={negativeDraw}) has UE's " +
                            "front face opposite its authored vertex normal (issue #1426)");
            }
        }
    }

    // Write the collected per-shape ACSM records plus their bound material dependencies as one
    // deterministic runtime envcell-shape corpus archive. Shape records are StaticMesh keyed by
    // shapeKey ((EnvironmentId & 0xFFFF) << 16 | CellStructure). The runtime static-mesh cache
    // requires an ACMB binding (and any ACTX texture) for every mesh section's surface id, so the
    // corpus is bound: one deduplicated MaterialBinding per distinct section surface, and one
    // Texture2D per distinct textured binding -- exactly the ACSM/ACMB/ACTX closure a bound static
    // mesh carries. Per-cell tileset-variant retexture (a cell that swaps surfaces) is a separate,
    // deferred concern; each shape's canonical per-slot surface is what these bindings cover.
    internal static void WriteEnvCellShapeCorpus(
        IReadOnlyList<RuntimeContentRecord> shapeRecords,
        IReadOnlyCollection<uint> surfaceIds,
        string outDir)
    {
        WriteBoundMeshCorpus(
            shapeRecords, surfaceIds, outDir,
            "AC-ENVCELL-SHAPE-CORPUS-V1\0"u8,
            "runtime-envcell-shapes.accontent",
            "export-runtime-envcell-shapes", "shapes", EncodeEnvCellTextureVariants(surfaceIds));
    }

    // The particle GfxObj meshes render through the M_AcParticle* MID (the particle component
    // overrides the mesh's material slots), so their bound-material closure is unused for shading;
    // the ACSM geometry and the ACTX texture are what the runtime particle route consumes. The
    // corpus is still assembled in the SAME bound form the runtime cache understands (one ACMB per
    // section surface + one ACTX per textured binding), so the shared static cache can build the
    // mesh and hold its texture without a particle-specific archive kind.
    internal static void WriteParticleMeshCorpus(
        IReadOnlyList<RuntimeContentRecord> meshRecords,
        IReadOnlyCollection<uint> surfaceIds,
        string outDir)
    {
        WriteBoundMeshCorpus(
            meshRecords, surfaceIds, outDir,
            "AC-PARTICLE-MESH-CORPUS-V1\0"u8,
            "runtime-particle-meshes.accontent",
            "export-runtime-particle-meshes", "meshes", EncodeOriginalViewParticleTextures(surfaceIds));
    }

    // Shared bound-mesh corpus writer: the caller's StaticMesh records plus one deduped ACMB
    // MaterialBinding per distinct section surface and one ACTX Texture2D per distinct textured
    // binding -- the exact bound closure UAcRuntimeContentCacheDomain's worker prepare requires.
    // The identity label and file name are per-family so two corpora never share a content id.
    private static void WriteBoundMeshCorpus(
        IReadOnlyList<RuntimeContentRecord> meshRecords,
        IReadOnlyCollection<uint> surfaceIds,
        string outDir,
        ReadOnlySpan<byte> identityLabel,
        string fileName,
        string logPrefix,
        string countNoun,
        IReadOnlyList<RuntimeContentRecord>? extraRecords = null,
        Func<RuntimeContentRecord, bool>? keep = null)
    {
        if (meshRecords.Count == 0) return;
        var records = new List<RuntimeContentRecord>(meshRecords);
        var textureRecords = new SortedDictionary<(uint SourceId, uint Variant), RuntimeContentRecord>();
        // One ACMB per section surface plus one deduped ACTX per distinct textured binding. The
        // runtime texture identity (TextureSourceId, TextureVariant) now folds Base1ClipMap into the
        // variant (RuntimeMaterialBindingDefinition.TextureVariant, mirrored by the native ACMB
        // decoder), and the encoded pixels are a pure function of (TextureSourceId, PaletteId,
        // clipmap, inverted-alpha) -- all captured by that key -- so deduping by key is exact: the
        // clipmap texture-key collision the spike flagged can no longer collapse two bindings onto
        // one record.
        var texturedBindings = 0;
        var paletteIndexMaps = 0;
        var indexRecords = new SortedDictionary<(uint SourceId, uint Variant), RuntimeContentRecord>();
        // Issue #1669: build every binding, then decode each distinct texture once, on the
        // ParallelExport workers. The texture encode is a pure function of the (source, variant)
        // texture key, so each key is decoded from its first binding in surface order -- the one the
        // serial loop used -- and the results merge in that order.
        var bindings = ParallelExport.Map(surfaceIds.Order().ToArray(), RuntimeMaterialBindingCodec.Build);
        var textureBindings = new List<RuntimeMaterialBindingDefinition>();
        var textureKeys = new HashSet<(uint SourceId, uint Variant)>();
        foreach (var binding in bindings)
        {
            var key = (binding.TextureSourceId, binding.TextureVariant);
            if (binding.TextureSourceId != 0 && textureKeys.Add(key))
                textureBindings.Add(binding);
        }
        // A2b-2b: pair a palette index buffer with each palette-indexed bound-mesh texture, so the
        // runtime can recolor static bound meshes (part-swap followers, world art) to a live
        // composed palette -- exactly as the rig corpus does for skeletal sections.
        var encodedTextures = ParallelExport.Map(textureBindings,
            binding => (Texture: EncodeBoundTexture(binding), IndexMap: EncodePaletteIndexMap(binding)));
        foreach (var binding in bindings)
        {
            records.Add(new RuntimeContentRecord(
                RuntimeContentKind.MaterialBinding, binding.SurfaceId, 0, binding.Payload));
            if (binding.TextureSourceId != 0)
                ++texturedBindings;
        }
        for (var index = 0; index < textureBindings.Count; ++index)
        {
            var key = (textureBindings[index].TextureSourceId, textureBindings[index].TextureVariant);
            textureRecords.Add(key, encodedTextures[index].Texture);
            if (encodedTextures[index].IndexMap is { } indexMap)
            {
                ++paletteIndexMaps;
                indexRecords.Add(key, indexMap);
            }
        }
        records.AddRange(textureRecords.Values);
        records.AddRange(indexRecords.Values);
        // A2b-2b: standalone override target textures (0x05 -> flattened ACTX), deduped against the
        // closure so an override texture that ALSO appears as a section texture is not written twice
        // (the archive rejects duplicate keys).
        if (extraRecords != null)
        {
            var existing = new HashSet<(ushort, uint, uint)>(
                records.Select(r => ((ushort)r.Kind, r.SourceId, r.Variant)));
            foreach (var record in extraRecords)
            {
                if (existing.Add(((ushort)record.Kind, record.SourceId, record.Variant)))
                {
                    records.Add(record);
                }
            }
        }

        if (keep != null)
            records = records.Where(keep).ToList();
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData(identityLabel);
        Span<byte> number = stackalloc byte[sizeof(uint)];
        foreach (var record in records.OrderBy(record => (ushort)record.Kind)
                     .ThenBy(record => record.SourceId).ThenBy(record => record.Variant))
        {
            BinaryPrimitives.WriteUInt32LittleEndian(number, (uint)record.Kind);
            identity.AppendData(number);
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.SourceId);
            identity.AppendData(number);
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.Variant);
            identity.AppendData(number);
            identity.AppendData(record.Payload.Span);
        }
        var archivePath = Path.Combine(outDir, fileName);
        Write(archivePath, records, identity.GetHashAndReset());
        int unsupportedCount = meshRecords.Count(record => record.Kind == RuntimeContentKind.Unsupported);
        int renderableCount = meshRecords.Count - unsupportedCount;
        Console.WriteLine($"{logPrefix}: {countNoun}={renderableCount} unsupported={unsupportedCount} " +
                          $"surfaces={surfaceIds.Count} textured={texturedBindings} " +
                          $"textures={textureRecords.Count} palidx={paletteIndexMaps} " +
                          $"records={records.Count} -> {archivePath}");
    }

    // Shared standalone-texture corpus writer: the caller's Texture2D records (one per UI DID,
    // variant 0) hashed under a per-family identity label into a fixed-name corpus. Unlike
    // WriteBoundMeshCorpus this carries no ACMB/ACSM closure -- a UI texture is a standalone
    // runtime presentation object resolved by the by-key texture route, not a mesh section. The
    // identity label and file name are per-family so two UI corpora never share a content id.
    internal static int ExportStaticMesh(uint sourceId, string outDir)
    {
        var payload = BuildStaticMeshPayload(
            sourceId, out var vertexCount, out var triangleCount,
            out var sectionCount, out var sourceRecords, out _);
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("ACSM-NORMALIZED-SOURCE-V1\0"u8);
        Span<byte> idBytes = stackalloc byte[sizeof(uint)];
        foreach (var recordId in sourceRecords)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(idBytes, recordId);
            identity.AppendData(idBytes);
        }
        identity.AppendData(payload);
        var archivePath = Path.Combine(outDir, $"runtime-mesh-0x{sourceId:X8}.accontent");
        Write(archivePath, new[]
        {
            new RuntimeContentRecord(RuntimeContentKind.StaticMesh, sourceId, 0, payload),
        }, identity.GetHashAndReset());
        Console.WriteLine($"export-runtime-static-mesh: 0x{sourceId:X8} " +
                          $"vertices={vertexCount} triangles={triangleCount} " +
                          $"sections={sectionCount} -> {archivePath}");
        return 0;
    }

    internal static int ExportStaticMeshCorpus(string outDir)
    {
        var records = new List<RuntimeContentRecord>();
        long vertices = 0;
        long triangles = 0;
        long sections = 0;
        var skipped = 0;
        foreach (var sourceId in Dats.Portal.Ids
                     .Where(id => (id >> 24) == 0x01).Order())
        {
            try
            {
                var payload = BuildStaticMeshPayload(
                    sourceId, out var vertexCount, out var triangleCount,
                    out var sectionCount, out _, out _);
                records.Add(new RuntimeContentRecord(
                    RuntimeContentKind.StaticMesh, sourceId, 0, payload));
                vertices += vertexCount;
                triangles += triangleCount;
                sections += sectionCount;
            }
            catch (EmptyRuntimeMeshException)
            {
                ++skipped;
            }
        }
        if (records.Count == 0)
            throw new InvalidDataException("retail DAT contains no renderable GfxObj records");
        using var identity = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        identity.AppendData("ACSM-RENDERABLE-CORPUS-V1\0"u8);
        Span<byte> number = stackalloc byte[sizeof(uint)];
        foreach (var record in records)
        {
            BinaryPrimitives.WriteUInt32LittleEndian(number, record.SourceId);
            identity.AppendData(number);
            identity.AppendData(record.Payload.Span);
        }
        var archivePath = Path.Combine(outDir, "runtime-static-mesh-corpus.accontent");
        Write(archivePath, records, identity.GetHashAndReset());
        Console.WriteLine($"export-runtime-static-mesh-corpus: records={records.Count} " +
                          $"skipped_empty={skipped} vertices={vertices} " +
                          $"triangles={triangles} sections={sections} -> {archivePath}");
        return 0;
    }

    // Variant zero is the root Gfx. Nonzero variant = alternate Gfx DID, with its
    // polygon surface indices bound to the ROOT surface array before section compaction.
    // Retail CPhysicsPart::Draw switches geometry, not self->surfaces. Rebinding an
    // already-compacted alternate mesh would lose slots that share an alternate Surface DID.
    internal static int ExportParticleMeshCorpus(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var records = new List<RuntimeContentRecord>();
        var surfaceIds = new SortedSet<uint>();
        var baked = 0;
        var skippedEmpty = 0;
        var skippedMalformed = 0;
        var alternateCount = 0;
        long vertices = 0;
        long triangles = 0;
        // Deliberately expand the shipped archive alongside the raw catalog: native execution
        // and degrade selection can request meshes outside legacy script reachability. Both raw
        // graphics choices are dependencies, not permission to spawn a software-only emitter.
        // This increases disk/index size; the runtime cache still loads only requested meshes.
        var particleGfxIds = Particles.CollectParticleGfxIds();
        foreach (var gfxId in particleGfxIds)
        {
            try
            {
                var payload = BuildStaticMeshPayload(
                    gfxId, out var vertexCount, out var triangleCount,
                    out _, out _, out var meshSurfaces, rawGfxObj: true);
                records.Add(new RuntimeContentRecord(
                    RuntimeContentKind.StaticMesh, gfxId, 0, payload));
                ++baked;
                surfaceIds.UnionWith(meshSurfaces);
                vertices += vertexCount;
                triangles += triangleCount;
            }
            catch (EmptyRuntimeMeshException)
            {
                records.Add(UnsupportedStaticMesh(
                    gfxId, RuntimeContentUnsupportedReason.NoDrawableTriangles));
                ++skippedEmpty;
            }
            catch (Exception ex) when (ex is InvalidDataException or ArgumentException)
            {
                records.Add(UnsupportedStaticMesh(
                    gfxId, RuntimeContentUnsupportedReason.MalformedSource));
                ++skippedMalformed;
            }
        }
        foreach (var rootId in particleGfxIds)
        {
            uint selectedAlternate = 0;
            try
            {
                var root = Dats.Portal.Get<DatGfxObj>(rootId);
                if (root.DidDegrade == 0) continue;
                var levels = Dats.Portal.Get<DatDegradeInfo>(root.DidDegrade).Degrades;
                foreach (var alternateId in levels.Select(level => level.GfxObjId)
                             .Where(id => id != 0 && id != rootId).Distinct().Order())
                {
                    selectedAlternate = alternateId;
                    // An invalid alternate fails export visibly; it must not silently fall back
                    // to another material array or disappear from the declared closure.
                    var payload = BuildStaticMeshPayload(alternateId,
                        out var vertexCount, out var triangleCount, out _, out _, out var meshSurfaces,
                        root.Surfaces, rawGfxObj: true);
                    records.Add(new RuntimeContentRecord(
                        RuntimeContentKind.StaticMesh, rootId, alternateId, payload));
                    surfaceIds.UnionWith(meshSurfaces);
                    vertices += vertexCount;
                    triangles += triangleCount;
                    ++alternateCount;
                }
            }
            catch (Exception ex)
            {
                throw new InvalidDataException(
                    $"particle root 0x{rootId:X8} alternate 0x{selectedAlternate:X8} export failed: {ex.Message}", ex);
            }
        }
        if (baked == 0)
            throw new InvalidDataException("retail DAT contains no renderable particle GfxObj records");
        Console.WriteLine($"export-runtime-particle-meshes: gfx meshes={baked} " +
                            $"alternates={alternateCount} skipped_empty={skippedEmpty} skipped_malformed={skippedMalformed} " +
                          $"vertices={vertices} triangles={triangles}");
        WriteParticleMeshCorpus(records, surfaceIds, outDir);
        return 0;
    }

    internal static int ExportBoundStaticMesh(uint sourceId, string outDir)
    {
        var meshPayload = BuildStaticMeshPayload(
            sourceId, out var vertexCount, out var triangleCount,
            out var sectionCount, out _, out var surfaceIds);
        var records = new List<RuntimeContentRecord>
        {
            new(RuntimeContentKind.StaticMesh, sourceId, 0, meshPayload),
        };
        var textureRecords = new SortedDictionary<(uint SourceId, uint Variant), RuntimeContentRecord>();
        var blendCounts = Enum.GetValues<RuntimeMaterialBlendMode>()
            .ToDictionary(mode => mode, _ => 0);
        var texturedBindings = 0;
        var invertedAlphaBindings = 0;
        foreach (var surfaceId in surfaceIds)
        {
            RuntimeMaterialBindingDefinition binding = RuntimeMaterialBindingCodec.Build(surfaceId);
            records.Add(new RuntimeContentRecord(
                RuntimeContentKind.MaterialBinding, surfaceId, 0, binding.Payload));
            ++blendCounts[binding.BlendMode];
            if (binding.TextureFlags != 0) ++invertedAlphaBindings;
            if (binding.TextureSourceId == 0) continue;
            ++texturedBindings;
            var key = (binding.TextureSourceId, binding.TextureVariant);
            if (!textureRecords.ContainsKey(key))
            {
                textureRecords.Add(key, EncodeBoundTexture(binding));
            }
        }
        records.AddRange(textureRecords.Values);
        records.AddRange(EncodeOriginalViewPlacedClipmaps(surfaceIds));
        var archivePath = Path.Combine(outDir, $"runtime-bound-mesh-0x{sourceId:X8}.accontent");
        Write(archivePath, records, BoundContentIdentity(records));
        Console.WriteLine($"export-runtime-bound-static-mesh: 0x{sourceId:X8} " +
                          $"vertices={vertexCount} triangles={triangleCount} sections={sectionCount} " +
                          $"bindings={surfaceIds.Count} textured={texturedBindings} " +
                          $"inverted_alpha={invertedAlphaBindings} " +
                          $"textures={textureRecords.Count} " +
                          $"inverted_textures={textureRecords.Keys.Count(key => (key.Variant & 0x80000000) != 0)} " +
                          $"opaque={blendCounts[RuntimeMaterialBlendMode.Opaque]} " +
                          $"masked={blendCounts[RuntimeMaterialBlendMode.Masked]} " +
                          $"translucent={blendCounts[RuntimeMaterialBlendMode.Translucent]} " +
                          $"additive={blendCounts[RuntimeMaterialBlendMode.Additive]} -> {archivePath}");
        return 0;
    }

    // The broadened bound Setup-mesh corpus (zero-cook world-art item A1): one ACSM StaticMesh record
    // per renderable 0x02 Setup composed from its parts (keyed by the Setup DID the object mirror
    // requests via RequestBoundStaticMesh), plus the shared deduped ACMB/ACTX closure for every
    // section surface across all setups -- the exact bound form UAcRuntimeContentCacheDomain builds.
    // This supersedes the single-DID runtime-bound-mesh-0x02000001.accontent: the runtime static
    // route resolves any Setup present here instead of falling back to the placeholder cube. Skeletal
    // character setups may appear too (harmless -- the mirror routes those to the skeletal path first);
    // scoping stays maximal so any live object's Setup resolves. Degenerate/malformed source setups
    // are dropped and counted, mirroring ExportStaticMeshCorpus. --limit bounds a test sweep.
    // In-hand placements that mark a setup as a wielded/held item (RightHandCombat, RightHandNonCombat,
    // LeftHand, Shield, LeftWeapon, LeftUnarmed). Only a wieldable setup gets a Default (0) pose variant --
    // see IsWieldable and WieldPlacementVariants.
    private static readonly int[] HandPlacementKeys = { 1, 2, 3, 6, 7, 8 };

    private const int HookPlacementKey = 103;

    // A setup that can be wielded: it has a hand placement, or it hangs on a house hook, which only a
    // portable item can. The newer weapon Setups (the 0x020013xx Spadone, Partizan, War Bow, Arbalest, ...)
    // carry only Default, Resting and Hook, yet are wielded at Default like any other. A hookable item on
    // the ground stays on the canonical mesh: the server places dropped and spawned items at Resting (101),
    // and the UE mirror selects the Default variant only for an object held by a creature this frame.
    private static bool IsWieldable(DatSetup setup)
    {
        var keys = setup.PlacementFrames.Keys;
        return keys.Contains(HookPlacementKey) || keys.Any(k => HandPlacementKeys.Contains(k));
    }

    // The self-placement ids an object assigns to itself (CPartArray::SetPlacementFrame), whose pose we
    // bake a mesh variant for when it differs from canonical (issue #1515). The wield/hold/worn/flight
    // placements plus Default (0): a held item (e.g. a buckler) frequently reports placement_id 0, and
    // its Default pose differs from the Resting-preferring canonical, so it too needs a variant. Then the
    // house-hook placements (#3969): ACE's hook adopts its item's Setup at the item's HookPlacement (Hook,
    // 103, for nearly every weenie; Other 102, 99 and 104-108 for a few), and the client poses the parts
    // by it, so a bow hangs flat on the wall. Resting (101) is NOT here -- an object at Resting renders
    // from the canonical mesh. The UE mirror maps placement_id through the same set (AcObjectMirror
    // WieldPlacementVariant); a drift is non-breaking (an absent variant falls back to canonical), so the
    // two lists need no lock-step test.
    private static readonly int[] WieldPlacementKeys = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 52, 99, 102, 103, 104, 105, 106, 107, 108 };

    // The distinct, non-canonical self-placement and hook poses a setup carries, each as (archive variant,
    // per-part frames). The archive variant is placement_id + 1 so Default (placement 0) gets a
    // non-zero slot while variant 0 stays the canonical mesh. A placement whose pose equals canonical
    // is skipped -- that object already renders correctly from the canonical mesh. Default (0) is
    // emitted only for wieldable setups (IsWieldable), which keeps the corpus small. What protects
    // world scenery -- which reports placement 0, or reads 0 when the server never sent one -- is the
    // UE mirror: it selects the Default variant only for an object held (parented to a creature) this
    // frame, so an unheld placement-0 object keeps the safe Resting canonical.
    private static IEnumerable<(uint Variant, IReadOnlyList<DatFrame> Frames)> WieldPlacementVariants(
        uint setupId)
    {
        var setup = Dats.Portal.Get<DatSetup>(setupId);
        var canonical = Exporter.CanonicalFrames(setup);
        var isWieldable = IsWieldable(setup);
        foreach (var key in WieldPlacementKeys)
        {
            if (key == 0 && !isWieldable)
                continue;
            if (!setup.PlacementFrames.TryGetValue(key, out var placement))
                continue;
            var frames = placement;
            if (Exporter.FramesEqual(frames, canonical, setup.Parts.Count))
                continue;
            yield return ((uint)(key + 1), frames);
        }
    }

    // One corpus source's bake: its canonical StaticMesh (plus any wield-pose variants), or a
    // single Unsupported record when the source cannot build. Counts cover the canonical mesh.
    private readonly record struct StaticMeshBake(
        IReadOnlyList<RuntimeContentRecord> Records,
        IReadOnlyCollection<uint> Surfaces,
        int Vertices,
        int Triangles,
        int Sections,
        RuntimeContentUnsupportedReason? Unsupported);

    private static StaticMeshBake BakeStaticMesh(uint sourceId, bool wieldVariants, bool argumentIsMalformed)
    {
        try
        {
            var payload = BuildStaticMeshPayload(
                sourceId, out var vertexCount, out var triangleCount,
                out var sectionCount, out _, out var surfaces);
            var records = new List<RuntimeContentRecord>
            {
                new(RuntimeContentKind.StaticMesh, sourceId, 0, payload),
            };
            // Issue #1515: a wielded/held item's parts are re-posed by the placement frame its
            // live placement_id names. Bake a mesh variant (keyed by placement id) for each such
            // placement this setup carries whose pose differs from canonical, so the runtime can
            // select it by placement_id. A variant that cannot build under its pose is simply
            // absent -- the resolver falls back to the canonical Variant-0 mesh.
            foreach (var (variant, placementFrames) in
                     wieldVariants ? WieldPlacementVariants(sourceId) : [])
            {
                try
                {
                    var variantPayload = BuildStaticMeshPayload(
                        sourceId, out _, out _, out _, out _, out var variantSurfaces,
                        placementFrames: placementFrames);
                    records.Add(new RuntimeContentRecord(
                        RuntimeContentKind.StaticMesh, sourceId, variant, variantPayload));
                    surfaces.UnionWith(variantSurfaces);
                }
                catch (Exception ex) when (ex is EmptyRuntimeMeshException or InvalidDataException)
                {
                }
            }
            return new StaticMeshBake(records, surfaces, vertexCount, triangleCount, sectionCount, null);
        }
        catch (EmptyRuntimeMeshException)
        {
            return UnsupportedBake(sourceId, RuntimeContentUnsupportedReason.NoDrawableTriangles);
        }
        catch (InvalidDataException)
        {
            // A source referencing missing vertices/parts is corrupt source data, not a pipeline
            // defect -- skip and count it rather than aborting the whole corpus.
            return UnsupportedBake(sourceId, RuntimeContentUnsupportedReason.MalformedSource);
        }
        catch (ArgumentException) when (argumentIsMalformed)
        {
            return UnsupportedBake(sourceId, RuntimeContentUnsupportedReason.MalformedSource);
        }
    }

    private static StaticMeshBake UnsupportedBake(uint sourceId, RuntimeContentUnsupportedReason reason) =>
        new([UnsupportedStaticMesh(sourceId, reason)], Array.Empty<uint>(), 0, 0, 0, reason);

    private static void AddStaticMeshBake(StaticMeshBake bake, List<RuntimeContentRecord> meshRecords,
        SortedSet<uint> surfaceIds, ref long vertices, ref long triangles, ref long sections)
    {
        meshRecords.AddRange(bake.Records);
        surfaceIds.UnionWith(bake.Surfaces);
        vertices += bake.Vertices;
        triangles += bake.Triangles;
        sections += bake.Sections;
    }

    // #4467: the part table of every Setup that baked a mesh, in the rig's ACRG layout. A part whose GfxObj
    // draws nothing at close range (DegradeVisibility) is written with GfxObj 0, as the rig does, so the
    // runtime never asks for a mesh the corpus does not hold. Single-part Setups are included: a kit fitted
    // to one Setup's bake mounts on a bare part or a twin Setup through these frames.
    private static int AddSetupPartTables(IEnumerable<uint> setupIds, List<RuntimeContentRecord> meshRecords)
    {
        var baked = new HashSet<uint>(meshRecords
            .Where(r => r.Kind == RuntimeContentKind.StaticMesh && r.Variant == 0)
            .Select(r => r.SourceId));
        var tables = 0;
        foreach (var setupId in setupIds)
        {
            if (!baked.Contains(setupId))
                continue;
            DatSetup setup = Dats.Portal.Get<DatSetup>(setupId);
            if (setup.Parts.Count == 0)
                continue;
            var drawn = new HashSet<uint>(setup.Parts.Where(part => (part >> 24) == 0x01 &&
                Dats.Portal.Contains(part) && DegradeVisibility.ClosestDrawnGfxObj(part) != 0));
            try
            {
                meshRecords.Add(new RuntimeContentRecord(RuntimeContentKind.SetupParts, setupId, 0,
                    BuildRigidRigPayload(setup, setupId, drawn)));
                ++tables;
            }
            catch (InvalidDataException)
            {
                // An invalid part scale or rotation: the Setup keeps its merged mesh and is never split.
            }
        }
        return tables;
    }

    internal static int ExportBoundStaticMeshCorpus(string outDir, int limit)
    {
        Directory.CreateDirectory(outDir);
        var meshRecords = new List<RuntimeContentRecord>();
        var surfaceIds = new SortedSet<uint>();
        var skippedEmpty = 0;
        var skippedMalformed = 0;
        long vertices = 0;
        long triangles = 0;
        long sections = 0;
        // A2b-2b arm coverage: every renderable standalone 0x01 GfxObj. An NPC's body + outfit (e.g.
        // Alcott's) arrives as part_swaps referencing individual part gfx via the weenie ObjDesc -- NOT as
        // ClothingTable equippable items, and NOT necessarily as any 0x02 setup's default parts -- so the
        // clothing/setup enumerations miss them and a follower cannot resolve them (the base part shows
        // through, e.g. bare arms). The datpipe cannot see server weenies, so bake the whole 0x01 gfx
        // family (deduped against the clothing targets); a non-mesh/empty gfx is skipped. FindBoundStaticMesh
        // (part_gfx) then resolves any part-swap. Scenery 0x01 gfx are redundant here (already baked inside
        // their 0x02 setups) but harmless -- the archive is a flat (Kind,SourceId) index with generous caps.
        var bodyPartGfx = new SortedSet<uint>(
            Dats.Portal.Ids.Where(id => (id >> 24) == 0x01));
        IEnumerable<uint> setupIds = Dats.Portal.Ids
            .Where(id => (id >> 24) == 0x02).Order();
        if (limit > 0) setupIds = setupIds.Take(limit);
        // Issue #1669: every mesh below bakes on the ParallelExport workers and merges in id order.
        foreach (var bake in ParallelExport.Map(setupIds.ToArray(),
                     setupId => BakeStaticMesh(setupId, wieldVariants: true, argumentIsMalformed: false)))
        {
            AddStaticMeshBake(bake, meshRecords, surfaceIds, ref vertices, ref triangles, ref sections);
            if (bake.Unsupported == RuntimeContentUnsupportedReason.NoDrawableTriangles) ++skippedEmpty;
            else if (bake.Unsupported == RuntimeContentUnsupportedReason.MalformedSource) ++skippedMalformed;
        }
        if (meshRecords.Count == 0)
            throw new InvalidDataException("retail DAT contains no renderable 0x02 Setup records");
        var setupPartTables = AddSetupPartTables(setupIds, meshRecords);
        // A2b-2b part swaps: bake every equippable clothing/armor GfxObj (0x01) that a ClothingTable
        // (0x10) can swap onto a body part, keyed (StaticMesh, gfxId, 0). The runtime attaches one as a
        // follower on the swapped part's bone -- FindBoundStaticMesh(gfx_did) resolves it here. These
        // are the swap TARGETS (eff.ModelId), disjoint from the 0x02 setups above; deduped by gfx id.
        var clothingGfx = new SortedSet<uint>();
        // A2b-2b face/skin coverage: an NPC's face + skin selection arrives as texture overrides
        // (old 0x05 -> new 0x05) that retarget a body-part follower's surface, where new_tex is a
        // body-appearance SurfaceTexture chosen by the weenie ObjDesc -- NOT a ClothingTable NewTexture.
        // Absent from the corpus, the override fails and the follower keeps its DEFAULT baked face (e.g. a
        // stray mustache). The datpipe cannot see server weenies, so seed the override set with the whole
        // 0x05 SurfaceTexture family (the clothing NewTextures gathered below are then redundant but
        // harmless); an unresolvable/non-image one is skipped in the bake loop.
        var overrideTextures = new SortedSet<uint>(
            Dats.Portal.Ids.Where(k => (k >> 24) == 0x05));
        foreach (var clothingId in Dats.Portal.Ids.Where(k => (k >> 24) == 0x10))
        {
            DatClothingTable clothing;
            try { clothing = Dats.Portal.Read<DatClothingTable>(clothingId); }
            catch { continue; }
            foreach (var (_, baseEffect) in clothing.ClothingBaseEffects)
                foreach (var objectEffect in baseEffect.CloObjectEffects)
                {
                    if ((objectEffect.ModelId >> 24) == 0x01)
                        clothingGfx.Add(objectEffect.ModelId);
                    // A2b-2b texture overrides: a TextureMapChange target (0x05) the runtime swaps
                    // onto a section; baked as a standalone flattened texture so FindRuntimeTexture
                    // resolves it live.
                    foreach (var textureEffect in objectEffect.CloTextureEffects)
                        if ((textureEffect.NewTexture >> 24) == 0x05)
                            overrideTextures.Add(textureEffect.NewTexture);
                }
        }
        var clothingBaked = 0;
        var clothingSkipped = 0;
        if (limit > 0) clothingGfx = new SortedSet<uint>(clothingGfx.Take(limit));
        foreach (var bake in ParallelExport.Map(clothingGfx.ToArray(),
                     gfxId => BakeStaticMesh(gfxId, wieldVariants: false, argumentIsMalformed: true)))
        {
            AddStaticMeshBake(bake, meshRecords, surfaceIds, ref vertices, ref triangles, ref sections);
            if (bake.Unsupported is null) ++clothingBaked;
            else ++clothingSkipped;
        }
        // A2b-2b arm coverage: bake the setup body-part gfx collected above (deduped against the clothing
        // targets already baked), keyed (StaticMesh, partGfx, 0) so an NPC's weenie-ObjDesc part_swap
        // resolves a follower instead of falling back to the base-rig default part.
        var bodyPartBaked = 0;
        var bodyPartSkipped = 0;
        if (limit > 0) bodyPartGfx = new SortedSet<uint>(bodyPartGfx.Take(limit));
        foreach (var bake in ParallelExport.Map(
                     bodyPartGfx.Where(gfxId => !clothingGfx.Contains(gfxId)).ToArray(),
                     gfxId => BakeStaticMesh(gfxId, wieldVariants: false, argumentIsMalformed: true)))
        {
            AddStaticMeshBake(bake, meshRecords, surfaceIds, ref vertices, ref triangles, ref sections);
            if (bake.Unsupported is null) ++bodyPartBaked;
            else ++bodyPartSkipped;
        }
        // A2b-2b texture overrides: bake each distinct override target (0x05) as a standalone flattened
        // texture keyed (Texture2D, newTex, 0), so the runtime resolves it via FindRuntimeTexture and
        // swaps it onto a matching section. Reuses the bound-texture encoder via a canonical image
        // binding; deduped against the mesh closure inside WriteBoundMeshCorpus.
        var overrideTexRecords = new List<RuntimeContentRecord>();
        var overrideBaked = 0;
        var overrideSkipped = 0;
        var overridePalIdx = 0;
        var overrideDefaultPal = 0;
        // Default-palette ramps are shared across many overrides (a body/skin family reuses one
        // 0x04 palette), so bake each at most once -- the archive rejects duplicate keys.
        var bakedDefaultPalettes = new HashSet<uint>();
        if (limit > 0) overrideTextures = new SortedSet<uint>(overrideTextures.Take(limit));
        var overrideBakes = ParallelExport.Map<uint, (RuntimeContentRecord? Texture, RuntimeContentRecord? IndexMap)>(
            overrideTextures.ToArray(), newTex =>
        {
            try
            {
                var binding = RuntimeMaterialBindingCodec.BuildCanonical(
                    newTex, SurfaceFlags.Base1Image, newTex, 0, 0xFFFFFFFF, 0.0f, 0.0f, 1.0f);
                // Encode BOTH records before appending or counting either, so a failure in the palette-index
                // stage cannot leave a half-baked texture record in the corpus or double-count one texture as
                // both baked and skipped. A2b-2b dyed clothing: the ACPI (keyed (PaletteIndex, newTex, variant)
                // to match the native FindRuntimePaletteIndexMap(new_tex)) lets a TextureMapChange recolor the
                // OVERRIDE texture's indices, so a re-textured piece samples the correct palette range; the
                // binding carries PaletteId 0, so EncodePaletteIndexMap resolves 0x05->0x06 and takes the
                // texture's default palette family (null for an unpaletted override target -- it keeps its ACTX).
                return (EncodeBoundTexture(binding), EncodePaletteIndexMap(binding));
            }
            catch (Exception ex) when (
                ex is EmptyRuntimeMeshException or InvalidDataException or ArgumentException or NotSupportedException)
            {
                // Expected: an unsupported/malformed 0x05 in the whole-family sweep -- skip it. An UNEXPECTED
                // exception is a pipeline defect and propagates (fails the export) rather than being masked.
                return (null, null);
            }
        });
        foreach (var (textureRecord, overrideIndexMap) in overrideBakes)
        {
            if (textureRecord is null)
            {
                ++overrideSkipped;
                continue;
            }
            overrideTexRecords.Add(textureRecord);
            ++overrideBaked;
            if (overrideIndexMap != null)
            {
                overrideTexRecords.Add(overrideIndexMap);
                ++overridePalIdx;
                // Bake the override's default palette (once) so the runtime can rebuild a clipmap /
                // inverted-alpha slot's alpha from the index map: the flat override ACTX carries no
                // cutout / non-inverted alpha (its new_tex is a bare 0x05 with no Surface). The base
                // palette family is stored at offset 16 of the ACPI payload (see EncodePaletteIndexMap).
                uint basePaletteId = BinaryPrimitives.ReadUInt32LittleEndian(
                    overrideIndexMap.Payload.Span.Slice(16, 4));
                if (bakedDefaultPalettes.Add(basePaletteId) &&
                    EncodeDefaultPalette(basePaletteId) is { } paletteRecord)
                {
                    overrideTexRecords.Add(paletteRecord);
                    ++overrideDefaultPal;
                }
            }
        }
        Console.WriteLine($"export-runtime-bound-static-mesh-corpus: setups={meshRecords.Count - clothingBaked - bodyPartBaked - setupPartTables} " +
                          $"clothing_gfx={clothingBaked} clothing_skipped={clothingSkipped} " +
                          $"body_part_gfx={bodyPartBaked} body_part_skipped={bodyPartSkipped} " +
                          $"override_tex={overrideBaked} override_palidx={overridePalIdx} " +
                          $"override_defaultpal={overrideDefaultPal} override_skipped={overrideSkipped} " +
                          $"skipped_empty={skippedEmpty} skipped_malformed={skippedMalformed} " +
                          $"setup_part_tables={setupPartTables} " +
                          $"vertices={vertices} triangles={triangles} sections={sections}");
        WriteBoundMeshCorpus(
            meshRecords, surfaceIds, outDir,
            "AC-SETUP-MESH-CORPUS-V1\0"u8,
            "runtime-bound-mesh-corpus.accontent",
            "export-runtime-bound-static-mesh-corpus", "setups",
            overrideTexRecords.Concat(EncodeOriginalViewPlacedClipmaps(surfaceIds)).ToArray());
        return 0;
    }

    internal static int ExportBoundSkeletal(uint setupId, string outDir)
    {
        // Setup 0x02000001 carries no default DatMotionTable weenie; its canonical world table is
        // 0x09000001 (re/tools/data/setup_motiontable.world.json). The first slice is that table's
        // NonCombat stance 0x3D / motion 0x5, so the archive is runtime-rig-<setup>-0x003D0005.
        const uint firstSliceSetup = 0x02000001;
        const uint firstSliceMotionTable = 0x09000001;
        const uint firstSliceStance = 0x3D;
        const uint firstSliceMotion = 0x5;
        // This command hardcodes the first slice's table/stance/motion, so it is valid only for the
        // one Setup those bindings belong to; other setups must use export-runtime-rigid-animation
        // with their own explicit MotionTable/stance/motion.
        if (setupId != firstSliceSetup)
            throw new ArgumentException(
                $"export-runtime-bound-skeletal is canonical for Setup 0x{firstSliceSetup:X8} only; " +
                $"use export-runtime-rigid-animation for other setups");
        Console.WriteLine(
            $"export-runtime-bound-skeletal: setup=0x{setupId:X8} table=0x{firstSliceMotionTable:X8} " +
            $"stance=0x{firstSliceStance:X} motion=0x{firstSliceMotion:X} (textured deps deferred)");
        return ExportRigidAnimation(
            setupId, firstSliceMotionTable, firstSliceStance, firstSliceMotion, outDir);
    }

    // --- ACWV runtime sound (ADR 0033 P3 sounds slice, Milestone A) --------------------------
    // A retail 0x0A Wave is a WAVEFORMATEX header + coded payload (see Sounds.cs). The runtime
    // sound record normalizes every eligible wave to interleaved signed-16-bit little-endian PCM
    // at its source rate/channels: 16-bit PCM passes through, unsigned 8-bit PCM is promoted, and
    // the MP3-coded record is decoded with the same pinned NLayer path export-sounds uses. The
    // runtime consumer feeds these bytes to a wave built at runtime with no cooked asset.
}
