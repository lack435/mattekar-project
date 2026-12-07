using System.Numerics;
using System.Security.Cryptography;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// The static and building ground contact (#4469): each opaque triangle near the terrain,
/// rasterized into the finest footprint grid and merged into the coarser ones.
/// </summary>
internal static partial class BiomeSceneryFootprints
{
    // A static's ground contact (#4469): the part of its opaque geometry within this band of
    // the terrain beneath it. Above the band (a canopy, a table top, a lintel) the grass grows
    // under it; below it (a buried foundation) the grass grows over it. A cell is set when the
    // contact touches it, like the discs; each producer keeps its own plant's spread clear.
    private const float ContactAboveGroundMeters = 1.0f;
    private const float ContactBelowGroundMeters = 0.25f;
    private const int ContactGridSide = 128;

    // Retail terrain is planar per triangle of each 24 m land cell, split along one diagonal.
    private const float TerrainCellMeters = 24.0f;

    // A triangle clipped by four half-planes keeps at most seven corners.
    private const int ClipCapacity = 8;

    /// <summary>
    /// Stamp a static's or building's ground contact (#4469) into the finest grid of every
    /// target block it touches. Each opaque triangle is posed by the placement and clipped to
    /// each 1.5 m cell; the cell is set when the clipped part comes within the contact band of
    /// the terrain under it. Unknown terrain counts as contact.
    /// </summary>
    private static void StampContact(
        HashSet<uint> targetSet,
        Dictionary<uint, ulong[]> contactMasks,
        CertifiedFootprint footprint,
        Placement row,
        Vector3 worldOrigin,
        Func<float, float, float> groundHeight)
    {
        Vector3[]? local = footprint.ContactTriangles;
        if (local is null || local.Length < 3)
        {
            return;
        }
        const float cellMeters = BlockMeters / ContactGridSide;
        const int maskWords = ContactGridSide * ContactGridSide / 64;
        Span<Vector3> triangle = stackalloc Vector3[3];
        Span<Vector3> clipped = stackalloc Vector3[ClipCapacity];
        Span<Vector3> scratch = stackalloc Vector3[ClipCapacity];
        for (int corner = 0; corner + 2 < local.Length; corner += 3)
        {
            for (int index = 0; index < 3; ++index)
            {
                triangle[index] = Vector3.Transform(local[corner + index] * row.Scale, row.Rotation) + worldOrigin;
            }
            float minimumX = MathF.Min(triangle[0].X, MathF.Min(triangle[1].X, triangle[2].X));
            float maximumX = MathF.Max(triangle[0].X, MathF.Max(triangle[1].X, triangle[2].X));
            float minimumY = MathF.Min(triangle[0].Y, MathF.Min(triangle[1].Y, triangle[2].Y));
            float maximumY = MathF.Max(triangle[0].Y, MathF.Max(triangle[1].Y, triangle[2].Y));
            int firstBlockX = Math.Clamp((int)MathF.Floor(minimumX / BlockMeters), 0, 0xFE);
            int lastBlockX = Math.Clamp((int)MathF.Floor(maximumX / BlockMeters), 0, 0xFE);
            int firstBlockY = Math.Clamp((int)MathF.Floor(minimumY / BlockMeters), 0, 0xFE);
            int lastBlockY = Math.Clamp((int)MathF.Floor(maximumY / BlockMeters), 0, 0xFE);
            for (int blockX = firstBlockX; blockX <= lastBlockX; ++blockX)
            {
                for (int blockY = firstBlockY; blockY <= lastBlockY; ++blockY)
                {
                    uint targetWord = checked((uint)((blockX << 8) | blockY));
                    if (!targetSet.Contains(targetWord))
                    {
                        continue;
                    }
                    float blockLeft = blockX * BlockMeters;
                    float blockBottom = blockY * BlockMeters;
                    int firstX = Math.Clamp((int)MathF.Floor((minimumX - blockLeft) / cellMeters), 0, ContactGridSide - 1);
                    int lastX = Math.Clamp((int)MathF.Floor((maximumX - blockLeft) / cellMeters), 0, ContactGridSide - 1);
                    int firstY = Math.Clamp((int)MathF.Floor((minimumY - blockBottom) / cellMeters), 0, ContactGridSide - 1);
                    int lastY = Math.Clamp((int)MathF.Floor((maximumY - blockBottom) / cellMeters), 0, ContactGridSide - 1);
                    contactMasks.TryGetValue(targetWord, out ulong[]? words);
                    for (int y = firstY; y <= lastY; ++y)
                    {
                        for (int x = firstX; x <= lastX; ++x)
                        {
                            int bit = y * ContactGridSide + x;
                            if (words is not null && (words[bit / 64] & (1UL << (bit % 64))) != 0)
                            {
                                continue;
                            }
                            float left = blockLeft + x * cellMeters;
                            float bottom = blockBottom + y * cellMeters;
                            int count = ClipToRectangle(
                                triangle, left, left + cellMeters, bottom, bottom + cellMeters, clipped, scratch);
                            if (count == 0 || !TouchesGround(clipped[..count], left, bottom, groundHeight))
                            {
                                continue;
                            }
                            if (words is null)
                            {
                                words = new ulong[maskWords];
                                contactMasks.Add(targetWord, words);
                            }
                            words[bit / 64] |= 1UL << (bit % 64);
                        }
                    }
                }
            }
        }
    }

    /// <summary>True when the clipped geometry (inside the 1.5 m cell at `cellLeft`,
    /// `cellBottom`) comes within the contact band of the terrain: some point is low enough and
    /// some point is not buried too deep. The cell lies inside one 24 m land cell, whose terrain
    /// is planar on either side of a diagonal, so the height above it is linear on each side and
    /// its extremes lie at the polygon's corners or where its edges cross a diagonal; both
    /// diagonals are sampled, whichever one the land cell is split along.</summary>
    private static bool TouchesGround(
        ReadOnlySpan<Vector3> polygon,
        float cellLeft,
        float cellBottom,
        Func<float, float, float> groundHeight)
    {
        const float cellMeters = BlockMeters / ContactGridSide;
        float terrainLeft = MathF.Floor((cellLeft + cellMeters * 0.5f) / TerrainCellMeters) * TerrainCellMeters;
        float terrainBottom = MathF.Floor((cellBottom + cellMeters * 0.5f) / TerrainCellMeters) * TerrainCellMeters;
        float lowest = float.PositiveInfinity;
        float highest = float.NegativeInfinity;
        bool bUnknownGround = false;
        void Sample(Vector3 point)
        {
            float height = point.Z - groundHeight(point.X, point.Y);
            if (!float.IsFinite(height))
            {
                bUnknownGround = true;
                return;
            }
            lowest = MathF.Min(lowest, height);
            highest = MathF.Max(highest, height);
        }
        for (int index = 0; index < polygon.Length; ++index)
        {
            Vector3 current = polygon[index];
            Vector3 next = polygon[(index + 1) % polygon.Length];
            Sample(current);
            float rising = (current.X - terrainLeft) - (current.Y - terrainBottom);
            float risingNext = (next.X - terrainLeft) - (next.Y - terrainBottom);
            if (rising * risingNext < 0.0f)
            {
                Sample(Vector3.Lerp(current, next, rising / (rising - risingNext)));
            }
            float falling = (current.X - terrainLeft) + (current.Y - terrainBottom) - TerrainCellMeters;
            float fallingNext = (next.X - terrainLeft) + (next.Y - terrainBottom) - TerrainCellMeters;
            if (falling * fallingNext < 0.0f)
            {
                Sample(Vector3.Lerp(current, next, falling / (falling - fallingNext)));
            }
        }
        if (bUnknownGround)
        {
            return true;
        }
        return lowest <= ContactAboveGroundMeters && highest >= -ContactBelowGroundMeters;
    }

    /// <summary>Sutherland-Hodgman clip of a triangle to an axis-aligned XY rectangle,
    /// interpolating Z; returns the corner count left in `output` (0 when it misses).</summary>
    private static int ClipToRectangle(
        ReadOnlySpan<Vector3> triangle,
        float left,
        float right,
        float bottom,
        float top,
        Span<Vector3> output,
        Span<Vector3> scratch)
    {
        triangle.CopyTo(output);
        int count = ClipEdge(output, 3, scratch, true, left, true);
        count = ClipEdge(scratch, count, output, true, right, false);
        count = ClipEdge(output, count, scratch, false, bottom, true);
        return ClipEdge(scratch, count, output, false, top, false);
    }

    private static int ClipEdge(
        ReadOnlySpan<Vector3> input,
        int count,
        Span<Vector3> output,
        bool bAlongX,
        float bound,
        bool bKeepAbove)
    {
        int written = 0;
        for (int index = 0; index < count; ++index)
        {
            Vector3 current = input[index];
            Vector3 next = input[(index + 1) % count];
            float currentDistance = (bAlongX ? current.X : current.Y) - bound;
            float nextDistance = (bAlongX ? next.X : next.Y) - bound;
            if (!bKeepAbove)
            {
                currentDistance = -currentDistance;
                nextDistance = -nextDistance;
            }
            bool bCurrentInside = currentDistance >= 0.0f;
            bool bNextInside = nextDistance >= 0.0f;
            if (bCurrentInside)
            {
                output[written++] = current;
            }
            if (bCurrentInside != bNextInside)
            {
                output[written++] = Vector3.Lerp(current, next, currentDistance / (currentDistance - nextDistance));
            }
        }
        return written;
    }

    /// <summary>OR a target's finest-grid contact into all four of its grids: a coarser cell
    /// is set when any contact cell inside it is.</summary>
    private static void MergeContact(
        ulong[] contact,
        SortedDictionary<uint, ulong> masks,
        SortedDictionary<int, SortedDictionary<uint, ulong[]>> fineMasks,
        uint targetWord)
    {
        foreach (int side in FineGridSides.Append(GridSide))
        {
            int factor = ContactGridSide / side;
            ulong[] reduced = new ulong[(side * side + 63) / 64];
            for (int bit = 0; bit < ContactGridSide * ContactGridSide; ++bit)
            {
                if ((contact[bit / 64] & (1UL << (bit % 64))) == 0)
                {
                    continue;
                }
                int cell = (bit / ContactGridSide / factor) * side + bit % ContactGridSide / factor;
                reduced[cell / 64] |= 1UL << (cell % 64);
            }
            if (side == GridSide)
            {
                masks[targetWord] |= reduced[0];
                continue;
            }
            ulong[] words = fineMasks[side][targetWord];
            for (int index = 0; index < words.Length; ++index)
            {
                words[index] |= reduced[index];
            }
        }
    }

    /// <summary>World metres -> retail terrain height, from each block's heightmap (cached);
    /// NaN where the block has none, which the contact test treats as ground.</summary>
    private static Func<float, float, float> RetailGroundHeight(DatRegion region)
    {
        var cells = new Dictionary<uint, DatLandblock?>();
        IReadOnlyList<float> table = region.LandHeightTable;
        return (x, y) =>
        {
            int blockX = (int)MathF.Floor(x / BlockMeters);
            int blockY = (int)MathF.Floor(y / BlockMeters);
            if (blockX < 0 || blockX > 0xFE || blockY < 0 || blockY > 0xFE)
            {
                return float.NaN;
            }
            uint word = checked((uint)((blockX << 8) | blockY));
            if (!cells.TryGetValue(word, out DatLandblock? cell))
            {
                uint cellId = (word << 16) | 0xFFFF;
                cell = Dats.Cell!.Contains(cellId) ? Dats.Cell!.Get<DatLandblock>(cellId) : null;
                cells.Add(word, cell);
            }
            if (cell is null)
            {
                return float.NaN;
            }
            const float inside = BlockMeters - 0.001f;
            return SceneryGen.TerrainHeightAt(cell, table, blockX, blockY,
                Math.Clamp(x - blockX * BlockMeters, 0.0f, inside),
                Math.Clamp(y - blockY * BlockMeters, 0.0f, inside));
        };
    }

    /// <summary>
    /// Static ground contact (#4469): a static clears the cells its opaque geometry touches
    /// near the terrain, posed by its rotation, and nothing above or buried below that band.
    /// </summary>
    private static void ContactSelfTest()
    {
        const uint target = 0x1010;
        static Vector3[] Plate(float halfX, float halfY, float z) => new Vector3[]
        {
            new(-halfX, -halfY, z), new(halfX, -halfY, z), new(halfX, halfY, z),
            new(-halfX, -halfY, z), new(halfX, halfY, z), new(-halfX, halfY, z),
        };
        static bool Bit(ProjectionResult result, int side, int x, int y)
        {
            int bit = y * side + x;
            return (result.FineMasks[side][target][bit / 64] & (1UL << (bit % 64))) != 0;
        }
        static bool Any(ProjectionResult result) =>
            result.Masks[target] != 0UL || result.FineMasks.Values.Any(grid => grid[target].Any(word => word != 0UL));
        ProjectionResult Stamp(Vector3[] contact, PlacementKind kind, float z = 0.0f,
            Quaternion? rotation = null, Func<float, float, float>? ground = null, Vector3? position = null)
        {
            var model = new CertifiedFootprint(
                0x02000003, Vector2.Zero, 4.25f, SHA256.HashData("contact-model"u8), contact);
            Dictionary<uint, IReadOnlyList<Placement>> sources = EmptyClosure(target);
            sources[target] = new Placement[]
            {
                new(target, 0, model.ModelId, position ?? new Vector3(96.0f, 96.0f, z), 0.0f, 1.0f, kind)
                {
                    Rotation = rotation ?? Quaternion.Identity,
                },
            };
            ProjectionResult result = Project(new[] { target }, sources,
                new Dictionary<uint, CertifiedFootprint> { [model.ModelId] = model }, null, ground);
            if (!result.Complete)
            {
                throw new InvalidDataException("scenery contact fixture did not complete");
            }
            return result;
        }

        // A slab a hand high, 91.6-100.4 m from the block corner each way, clears every cell
        // out to its rim (cells 61-66), which the old 1.94 m disc left as grass, and no further.
        ProjectionResult slab = Stamp(Plate(4.4f, 4.4f, 0.15f), PlacementKind.Static);
        if (!Bit(slab, 128, 64, 64) || !Bit(slab, 128, 66, 64) || !Bit(slab, 128, 64, 61) ||
            Bit(slab, 128, 67, 64) || Bit(slab, 128, 64, 60) ||
            !Bit(slab, 64, 33, 32) || !Bit(slab, 32, 16, 16) || (slab.Masks[target] & (1UL << (4 * 8 + 4))) == 0)
        {
            throw new InvalidDataException("scenery static contact slab fixture failed");
        }
        if (Any(Stamp(Plate(4.4f, 4.4f, 2.0f), PlacementKind.Static)) ||
            Any(Stamp(Plate(4.4f, 4.4f, -1.0f), PlacementKind.Static)) ||
            Any(Stamp(Plate(4.4f, 4.4f, 0.15f), PlacementKind.Static, z: 50.0f)))
        {
            throw new InvalidDataException("scenery static contact band fixture failed");
        }
        // The band follows the terrain under the geometry, not the placement's own height.
        ProjectionResult raisedGround = Stamp(Plate(4.4f, 4.4f, 0.15f), PlacementKind.Static, z: 50.0f,
            ground: (_, _) => 50.0f);
        ProjectionResult buriedUnderGround = Stamp(Plate(4.4f, 4.4f, 0.15f), PlacementKind.Static,
            ground: (_, _) => 50.0f);
        if (!raisedGround.FineMasks[128][target].SequenceEqual(slab.FineMasks[128][target]) ||
            Any(buriedUnderGround))
        {
            throw new InvalidDataException("scenery static contact terrain fixture failed");
        }
        // A wall face rising through the ground counts; so does unknown terrain.
        Vector3[] wall = { new(-3.0f, 0.0f, -0.5f), new(3.0f, 0.0f, -0.5f), new(0.0f, 0.0f, 3.0f) };
        if (!Bit(Stamp(wall, PlacementKind.Static), 128, 64, 64) ||
            !Bit(Stamp(Plate(3.0f, 3.0f, 9.0f), PlacementKind.Static, ground: (_, _) => float.NaN), 128, 64, 64))
        {
            throw new InvalidDataException("scenery static contact wall fixture failed");
        }
        // Terrain bends along its land cell's diagonals: a bar hovering over a ridge on the
        // diagonal touches it only between its corners, which all stand well above the slopes.
        const float landCell = 0x10 * BlockMeters + 96.0f;
        ProjectionResult ridge = Stamp(Plate(0.74f, 0.05f, 5.2f), PlacementKind.Static,
            position: new Vector3(96.75f, 96.75f, 0.0f),
            ground: (x, y) => 5.0f - 4.0f * MathF.Abs((x - landCell) - (y - landCell)));
        if (!Bit(ridge, 128, 64, 64))
        {
            throw new InvalidDataException("scenery static contact terrain breakline fixture failed");
        }
        // A bar along X, turned a quarter about Z, clears a column, not a row.
        ProjectionResult turned = Stamp(Plate(3.4f, 0.1f, 0.0f), PlacementKind.Static,
            rotation: Quaternion.CreateFromAxisAngle(Vector3.UnitZ, MathF.PI / 2.0f));
        if (!Bit(turned, 128, 64, 66) || Bit(turned, 128, 66, 64))
        {
            throw new InvalidDataException("scenery static contact rotation fixture failed");
        }
        // A static drawing nothing opaque clears nothing; a building keeps its disc beside it.
        if (Any(Stamp(Array.Empty<Vector3>(), PlacementKind.Static)) ||
            !Bit(Stamp(Array.Empty<Vector3>(), PlacementKind.Building), 128, 64, 64))
        {
            throw new InvalidDataException("scenery building disc fixture failed");
        }
    }
}
