using System.Buffers.Binary;
using System.Numerics;

using DatPipe.Dat;

namespace DatPipe;

internal static partial class RuntimeContentArchive
{
    /// <summary>
    /// The joints a Setup's default renderable parts form (issue #2722), as (parent, child) part
    /// pairs: a part joins its nearest renderable ancestor when its pivot lies at that ancestor,
    /// and an orphan limb -- retail hangs some off the Setup root, like the drudge's
    /// thighs, and chains others where they do not attach -- joins the part whose surface lies
    /// nearest its own pivot. Null when fewer than two parts render or none join. The game's
    /// Restored joint blending follows these joints.
    /// </summary>
    private static SortedSet<(int Parent, int Child)>? RenderablePartJoints(DatSetup setup)
    {
        if (setup.ParentIndex.Count != setup.Parts.Count)
        {
            return null;
        }
        var frames = Exporter.CanonicalFrames(setup);
        // Each renderable part's triangles at bind pose in runtime component space (UE cm).
        var parts = new Dictionary<int, (Vector3[] Positions, int[] Triangles)>();
        for (int partIndex = 0; partIndex < setup.Parts.Count; ++partIndex)
        {
            uint gfxId = setup.Parts[partIndex];
            if ((gfxId >> 24) != 0x01 || !Dats.Portal.Contains(gfxId))
            {
                continue;
            }
            byte[] acsm;
            try
            {
                acsm = BuildStaticMeshPayload(gfxId, out _, out _, out _, out _, out _);
            }
            catch (Exception ex) when (ex is EmptyRuntimeMeshException or InvalidDataException)
            {
                continue;
            }
            var scale = partIndex < setup.DefaultScale.Count ? setup.DefaultScale[partIndex] : Vector3.One;
            var frame = frames is not null && partIndex < frames.Count ? frames[partIndex] : null;
            parts[partIndex] = DecodeAcsmPositionsAtBind(acsm, scale,
                ToUnrealRotation(frame?.Orientation ?? Quaternion.Identity),
                ToUnrealPosition(frame?.Origin ?? Vector3.Zero));
        }
        if (parts.Count < 2)
        {
            return null;
        }
        // A part's bind origin is its joint.
        var pivots = new Vector3[setup.Parts.Count];
        for (int partIndex = 0; partIndex < pivots.Length; ++partIndex)
        {
            var frame = frames is not null && partIndex < frames.Count ? frames[partIndex] : null;
            pivots[partIndex] = ToUnrealPosition(frame?.Origin ?? Vector3.Zero);
        }
        return JoinRenderableParts(setup.ParentIndex, parts, pivots);
    }

    /// <summary>
    /// <see cref="RenderablePartJoints"/> over geometry already placed: the renderable parts'
    /// bind-pose triangles and every part's pivot, in runtime component space (UE cm). A part whose
    /// DAT link was refused and that joined nothing else comes back as (-1, part).
    /// </summary>
    internal static SortedSet<(int Parent, int Child)>? JoinRenderableParts(IReadOnlyList<uint> parentIndex,
        IReadOnlyDictionary<int, (Vector3[] Positions, int[] Triangles)> parts, IReadOnlyList<Vector3> pivots)
    {
        int partCount = parentIndex.Count;
        float SurfaceDistance(int part, Vector3 point)
        {
            var (positions, triangles) = parts[part];
            float nearest = float.MaxValue;
            for (int t = 0; t < triangles.Length; t += 3)
            {
                nearest = Math.Min(nearest, (point - ClosestPointOnTriangle(point, positions[triangles[t]],
                    positions[triangles[t + 1]], positions[triangles[t + 2]])).Length());
            }
            return nearest;
        }
        const float pivotReach = 6.0f;
        // Within the part's bounds grown by half its size (at least linkReach): a forearm whose elbow
        // sits below the end of the upper arm's mesh, a jaw hinged under the head or a small segment
        // still attaches, while a link reaching across the body does not.
        const float linkReach = 10.0f;
        bool NearBounds(int part, Vector3 point)
        {
            var positions = parts[part].Positions;
            var min = positions.Aggregate(new Vector3(float.MaxValue), Vector3.Min);
            var max = positions.Aggregate(new Vector3(float.MinValue), Vector3.Max);
            var size = max - min;
            float margin = Math.Max(linkReach, 0.5f * Math.Max(size.X, Math.Max(size.Y, size.Z)));
            return (point - Vector3.Clamp(point, min, max)).Length() <= margin;
        }
        var joints = new SortedSet<(int, int)>();
        var refused = new HashSet<int>();
        foreach (int child in parts.Keys)
        {
            int parent = (int)parentIndex[child];
            var seen = new HashSet<int>();
            while (parent >= 0 && parent < partCount && !parts.ContainsKey(parent) && seen.Add(parent))
            {
                parent = (int)parentIndex[parent];
            }
            // Retail's ParentIndex is not always the body: a human's upper body is one chain (chest,
            // left arm, left hand, right arm, right hand, head), which would blend the right shoulder
            // toward the left hand. A link joins only when the child's pivot lies at its parent; any
            // other child is an orphan below.
            if (parent >= 0 && parent < partCount && parts.ContainsKey(parent) && parent != child)
            {
                if (NearBounds(parent, pivots[child]))
                {
                    joints.Add((parent, child));
                }
                else
                {
                    refused.Add(child);
                }
            }
        }
        // The trunk stays a root: the largest orphan the DAT roots, else the largest orphan. Each
        // other orphan joins the part whose surface lies nearest its pivot when that is within reach.
        var orphans = parts.Keys.Where(child => !joints.Any(j => j.Item2 == child)).OrderBy(o => o).ToList();
        if (orphans.Count > 1)
        {
            float Extent(int part)
            {
                var positions = parts[part].Positions;
                var size = positions.Aggregate(new Vector3(float.MinValue), Vector3.Max) -
                           positions.Aggregate(new Vector3(float.MaxValue), Vector3.Min);
                return size.X * size.Y * size.Z;
            }
            bool IsDatRoot(int part) => parentIndex[part] >= (uint)partCount;
            int trunk = orphans.OrderByDescending(IsDatRoot).ThenByDescending(Extent).ThenBy(o => o).First();
            HashSet<int> Below(int root)
            {
                var set = new HashSet<int> { root };
                for (bool grew = true; grew;)
                {
                    grew = false;
                    foreach (var (parent, child) in joints)
                    {
                        if (set.Contains(parent) && set.Add(child))
                        {
                            grew = true;
                        }
                    }
                }
                return set;
            }
            foreach (int orphan in orphans.Where(o => o != trunk))
            {
                var pivot = pivots[orphan];
                var below = Below(orphan);
                int best = -1;
                float bestDistance = pivotReach;
                foreach (int candidate in parts.Keys.OrderBy(p => p))
                {
                    if (below.Contains(candidate))
                    {
                        continue;
                    }
                    float d = SurfaceDistance(candidate, pivot);
                    if (d < bestDistance)
                    {
                        bestDistance = d;
                        best = candidate;
                    }
                }
                if (best >= 0)
                {
                    joints.Add((best, orphan));
                }
            }
        }
        // A refused link nothing replaced is cut (parent -1), so the table never falls back to it.
        foreach (int child in refused.Where(child => !joints.Any(j => j.Item2 == child)).ToList())
        {
            joints.Add((-1, child));
        }
        return joints.Count == 0 ? null : joints;
    }

    /// <summary>An ACSM v1 payload's positions and triangles placed at bind pose exactly as
    /// FAcRuntimeSkeletalAssembler places a part (Bind.TransformPosition(Position * Scale)).</summary>
    private static (Vector3[] Positions, int[] Triangles) DecodeAcsmPositionsAtBind(byte[] acsm, Vector3 scale,
        Quaternion rotation, Vector3 origin)
    {
        var span = acsm.AsSpan();
        int vertexCount = (int)BinaryPrimitives.ReadUInt32LittleEndian(span[20..]);
        int indexCount = (int)BinaryPrimitives.ReadUInt32LittleEndian(span[24..]);
        int vertexOffset = (int)BinaryPrimitives.ReadUInt32LittleEndian(span[36..]);
        int indexOffset = (int)BinaryPrimitives.ReadUInt32LittleEndian(span[40..]);
        var positions = new Vector3[vertexCount];
        for (int v = 0; v < vertexCount; ++v)
        {
            var row = span.Slice(vertexOffset + v * 32, 12);
            var local = new Vector3(BinaryPrimitives.ReadSingleLittleEndian(row),
                BinaryPrimitives.ReadSingleLittleEndian(row[4..]), BinaryPrimitives.ReadSingleLittleEndian(row[8..]));
            positions[v] = Vector3.Transform(local * scale, rotation) + origin;
        }
        var triangles = new int[indexCount];
        for (int i = 0; i < indexCount; ++i)
        {
            triangles[i] = (int)BinaryPrimitives.ReadUInt32LittleEndian(span[(indexOffset + i * 4)..]);
        }
        return (positions, triangles);
    }

    /// <summary>Ericson, Real-Time Collision Detection 5.1.5.</summary>
    private static Vector3 ClosestPointOnTriangle(Vector3 p, Vector3 a, Vector3 b, Vector3 c)
    {
        var ab = b - a; var ac = c - a; var ap = p - a;
        float d1 = Vector3.Dot(ab, ap), d2 = Vector3.Dot(ac, ap);
        if (d1 <= 0 && d2 <= 0) return a;
        var bp = p - b;
        float d3 = Vector3.Dot(ab, bp), d4 = Vector3.Dot(ac, bp);
        if (d3 >= 0 && d4 <= d3) return b;
        float vc = d1 * d4 - d3 * d2;
        if (vc <= 0 && d1 >= 0 && d3 <= 0) return a + d1 / (d1 - d3) * ab;
        var cp = p - c;
        float d5 = Vector3.Dot(ab, cp), d6 = Vector3.Dot(ac, cp);
        if (d6 >= 0 && d5 <= d6) return c;
        float vb = d5 * d2 - d1 * d6;
        if (vb <= 0 && d2 >= 0 && d6 <= 0) return a + d2 / (d2 - d6) * ac;
        float va = d3 * d6 - d5 * d4;
        if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) return b + (d4 - d3) / ((d4 - d3) + (d5 - d6)) * (c - b);
        float denom = 1.0f / (va + vb + vc);
        return a + ab * (vb * denom) + ac * (vc * denom);
    }
}
