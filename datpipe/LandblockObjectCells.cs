using System.Numerics;
using System.Text;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Which landblock statics stand inside a building (issue #3080).
///
/// Retail places some interior fixtures -- the general store's ceiling lanterns, shop lamps -- in
/// the landblock's LandblockInfo.Objects list instead of an EnvCell's StaticObjects. The client
/// does the same for every landblock static (CLandBlock::init_static_objs adjusts it to the
/// outside land cell), so the placement list alone says nothing about where the object stands.
/// The presentation does care: an interior light keeps its light by day and uses the interior
/// light values. This exporter answers it from the DAT geometry the client itself uses: a
/// landblock static is inside when its origin passes CEnvCell::point_in_cell for one of the
/// landblock's real EnvCells.
///
/// landblock_object_cells.bin -- magic "ACOC", version 1 (little-endian, byte-packed):
///   magic "ACOC" (4 bytes)
///   version u32 = 1
///   count u32
///   records: count x { word u16, cell u16, placementId u32 }   (8 bytes; sorted by word, then id)
/// placementId is the ACPL v2 id of a LandblockInfo.Objects placement in landblock_objects.bin;
/// cell is the index (low 16 bits) of the EnvCell containing its origin. A static in no cell has
/// no record.
/// </summary>
internal static class LandblockObjectCells
{
    public const uint Version = 1;

    // BSPNODE::point_inside_cell_bsp (0x53CF50) treats a point within this distance of a
    // splitting plane as on it.
    private const float PlaneEpsilon = 0.0002f;

    /// <summary>BSPNODE::point_inside_cell_bsp: follow the positive chain while the point is in
    /// front of or on each splitting plane. Behind any plane is outside; the end of the chain is
    /// inside. A leaf carries no plane (retail's zeroed plane reads as "on"), so reaching one is
    /// inside too.</summary>
    internal static bool PointInsideCellBsp(DatBspNode? root, Vector3 point)
    {
        if (root is null) return false;
        for (DatBspNode? node = root; node?.SplittingPlane is { } plane; node = node.PosNode)
        {
            if (Vector3.Dot(plane.Normal, point) + plane.D < -PlaneEpsilon) return false;
        }
        return true;
    }

    /// <summary>CEnvCell::point_in_cell: a cell without portals contains nothing; otherwise the
    /// landblock-local point goes into the cell frame and through its cell BSP.</summary>
    internal static bool PointInCell(Vector3 cellOrigin, Quaternion cellRotation, DatBspNode? cellBsp,
        bool hasPortals, Vector3 point)
    {
        if (!hasPortals) return false;
        var local = Vector3.Transform(point - cellOrigin, Quaternion.Conjugate(cellRotation));
        return PointInsideCellBsp(cellBsp, local);
    }

    private readonly record struct PlacedCell(ushort Index, Vector3 Origin, Quaternion Rotation, DatBspNode? Bsp);

    /// <summary>The LandblockInfo.Objects placements of one landblock (with ACPL v2 ids assigned)
    /// whose origin lies inside one of its real EnvCells, with that cell's index.</summary>
    internal static List<(uint PlacementId, ushort Cell)> Classify(uint word, IReadOnlyList<ScenePlacement> statics,
        Dictionary<uint, DatEnvironment?> envCache)
    {
        var result = new List<(uint, ushort)>();
        if (!statics.Any(p => p.SourceKind == 1)) return result;
        var cutoff = EnvCells.RealCellCutoff(word);
        if (cutoff is null) return result;
        var cells = new List<PlacedCell>();
        for (uint index = 0x0100; index < cutoff.Value; index++)
        {
            var cellId = (word << 16) | index;
            if (!Dats.Cell!.Contains(cellId)) continue;
            var cell = Dats.Cell!.Get<DatEnvCell>(cellId);
            if (cell.CellPortals.Count == 0) continue;
            if (!envCache.TryGetValue(cell.EnvironmentId, out var environment))
            {
                try { environment = Dats.Portal.Get<DatEnvironment>(cell.EnvironmentId); }
                catch { environment = null; }
                envCache[cell.EnvironmentId] = environment;
            }
            if (environment is null || !environment.Cells.TryGetValue(cell.CellStructure, out var structure)) continue;
            cells.Add(new PlacedCell((ushort)index, cell.Position.Origin, cell.Position.Orientation,
                structure.CellBsp));
        }
        if (cells.Count == 0) return result;
        foreach (var placement in statics)
        {
            if (placement.SourceKind != 1) continue;
            var point = new Vector3(placement.pos[0], placement.pos[1], placement.pos[2]);
            foreach (var cell in cells)
            {
                if (PointInCell(cell.Origin, cell.Rotation, cell.Bsp, hasPortals: true, point))
                {
                    result.Add((placement.placement_id, cell.Index));
                    break;
                }
            }
        }
        return result;
    }

    /// <summary>Write landblock_object_cells.bin; returns its size in bytes.</summary>
    internal static long Write(string path, SortedDictionary<uint, List<(uint PlacementId, ushort Cell)>> blocks)
        => PlacementBin.WriteAtomic(path, writer => Encode(writer, blocks));

    private static void Encode(BinaryWriter writer, SortedDictionary<uint, List<(uint PlacementId, ushort Cell)>> blocks)
    {
        writer.Write(new[] { (byte)'A', (byte)'C', (byte)'O', (byte)'C' });
        writer.Write(Version);
        writer.Write((uint)blocks.Values.Sum(records => records.Count));
        foreach (var (word, records) in blocks)
        {
            foreach (var (placementId, cell) in records.OrderBy(record => record.PlacementId))
            {
                writer.Write((ushort)word);
                writer.Write(cell);
                writer.Write(placementId);
            }
        }
    }

    // --- DAT-independent self-test (geometry-self-test) -------------------------------------

    /// <summary>A cell BSP decoded from bytes: a positive chain of splitting planes (normals facing
    /// into the cell) whose last node ends the chain ('BPFL'), as a retail cell tree stores it.</summary>
    private static DatBspNode ChainBsp(params (Vector3 Normal, float Distance)[] planes)
    {
        using var data = new MemoryStream();
        using var writer = new BinaryWriter(data);
        // A tag is a little-endian dword whose high byte is its first character.
        void Tag(string type) => writer.Write(Encoding.ASCII.GetBytes(new string(type.Reverse().ToArray())));
        for (var index = 0; index < planes.Length; ++index)
        {
            var (normal, distance) = planes[index];
            Tag(index + 1 < planes.Length ? "BPnn" : "BPFL");
            writer.Write(normal.X);
            writer.Write(normal.Y);
            writer.Write(normal.Z);
            writer.Write(distance);
        }
        var cursor = new DatCursor(data.ToArray());
        return DatBspNode.Unpack(ref cursor, BspTreeType.Cell);
    }

    internal static int SelfTest()
    {
        int failures = 0;
        void Check(bool condition, string name)
        {
            if (condition) return;
            failures++;
            Console.Error.WriteLine($"FAIL landblock-object-cells: {name}");
        }

        // A 4 x 3 x 2.5 m room from the cell origin.
        var room = ChainBsp((Vector3.UnitX, 0f), (-Vector3.UnitX, 4f), (Vector3.UnitY, 0f),
            (-Vector3.UnitY, 3f), (Vector3.UnitZ, 0f), (-Vector3.UnitZ, 2.5f));
        Check(PointInsideCellBsp(room, new Vector3(1f, 1f, 2.2f)), "a ceiling lantern is inside");
        Check(!PointInsideCellBsp(room, new Vector3(1f, -0.6f, 1.5f)), "a wall lamp outside the wall is outside");
        Check(!PointInsideCellBsp(room, new Vector3(1f, 1f, 3f)), "above the ceiling is outside");
        Check(PointInsideCellBsp(room, new Vector3(-0.0001f, 1f, 1f)), "within retail's plane tolerance is inside");
        Check(!PointInsideCellBsp(room, new Vector3(-0.001f, 1f, 1f)), "past the tolerance is outside");
        Check(!PointInsideCellBsp(null, Vector3.Zero), "a cell without a BSP contains nothing");

        // The landblock-local point goes into the cell frame: a cell at (100, 50, 10) turned 90 deg.
        var origin = new Vector3(100f, 50f, 10f);
        var turn = Quaternion.CreateFromAxisAngle(Vector3.UnitZ, MathF.PI / 2f);
        // Cell-local (1, 1, 1) is landblock-local origin + (-1, 1, 1) under the turn.
        Check(PointInCell(origin, turn, room, hasPortals: true, new Vector3(99f, 51f, 11f)),
            "a point in a turned cell is found in its frame");
        Check(!PointInCell(origin, turn, room, hasPortals: true, new Vector3(101f, 51f, 11f)),
            "the unturned position of that point is outside");
        Check(!PointInCell(origin, turn, room, hasPortals: false, new Vector3(99f, 51f, 11f)),
            "a cell without portals contains nothing");

        // The sidecar layout the runtime parser reads.
        using var encoded = new MemoryStream();
        using (var writer = new BinaryWriter(encoded, Encoding.ASCII, leaveOpen: true))
        {
            Encode(writer, new SortedDictionary<uint, List<(uint, ushort)>>
            {
                [0xA9B4] = new() { (0x40000007u, (ushort)0x0141), (0x40000002u, (ushort)0x0147) },
                [0x0012] = new() { (0x40000001u, (ushort)0x0100) },
            });
        }
        var bytes = encoded.ToArray();
        Check(bytes.Length == 12 + 3 * 8, "three 8-byte records follow the 12-byte header");
        Check(Encoding.ASCII.GetString(bytes, 0, 4) == "ACOC" && BitConverter.ToUInt32(bytes, 4) == Version &&
              BitConverter.ToUInt32(bytes, 8) == 3, "header carries magic, version and count");
        Check(BitConverter.ToUInt16(bytes, 12) == 0x0012 && BitConverter.ToUInt16(bytes, 20) == 0xA9B4 &&
              BitConverter.ToUInt32(bytes, 24) == 0x40000002u && BitConverter.ToUInt16(bytes, 22) == 0x0147,
            "records sort by word, then placement id");

        Console.WriteLine(failures == 0 ? "landblock-object-cells self-test: PASS" : $"landblock-object-cells self-test: {failures} FAILED");
        return failures == 0 ? 0 : 1;
    }
}
