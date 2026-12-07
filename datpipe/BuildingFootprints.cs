using System.Buffers.Binary;
using System.Diagnostics;
using System.Numerics;

using DatPipe.Dat;

namespace DatPipe;

/// <summary>One ACMF record: a model's plan outline in 1/16 m model-local units, counter-clockwise.</summary>
internal sealed record BuildingFootprint(uint ModelId, IReadOnlyList<(short X, short Y)> Vertices);

/// <summary>
/// ACMF v1 building model footprints (docs/map/pack-format.md): the plan outline of every model a
/// building placement uses, so the world map draws a building as its shape rather than a square.
///
///   magic "ACMF", version u32 = 1, modelCount u32 (0..65535)
///   records sorted strictly ascending by model id:
///     modelId u32 (0x01 GfxObj / 0x02 Setup), vertexCount u16 (3..32), vertexCount x (i16 x, i16 y)
///
/// A polygon is the convex hull of the model's vertices projected to XY, quantized to 1/16 m before
/// the hull (exact integer geometry from then on), counter-clockwise from the lowest-x (then lowest-y)
/// vertex, with no repeated or collinear vertices, reduced to at most 32 vertices by repeatedly
/// removing the vertex whose triangle with its neighbours has the least area (lowest index on a tie).
/// </summary>
internal static class BuildingFootprints
{
    public const uint Version = 1;
    public const int MaximumVertices = 32;
    public const int MaximumModels = 65535;
    private const int UnitsPerMeter = 16;
    private const uint BuildingSourceKind = 0;   // LandblockInfo.Buildings (ACPL placement id kind 0)

    public static int Export(string outDir)
    {
        if (Dats.Cell is null)
        {
            Console.Error.WriteLine("client_cell_1.dat not loaded (needs loadCell=true; close the running client and retry)");
            return 1;
        }
        var clock = Stopwatch.StartNew();
        SortedSet<uint> models = BuildingModels(Dats.Cell.Ids);
        List<BuildingFootprint> records = ReadRecords(models);
        byte[] bytes = Serialize(records);
        Directory.CreateDirectory(outDir);
        string path = Path.Combine(outDir, "building_footprints.bin");
        File.WriteAllBytes(path, bytes);

        int total = records.Sum(record => record.Vertices.Count);
        string range = records.Count == 0
            ? "none"
            : $"{records.Min(record => record.Vertices.Count)}..{records.Max(record => record.Vertices.Count)}, "
              + $"mean {(double)total / records.Count:F1}, {records.Count(record => record.Vertices.Count == MaximumVertices):N0} at the cap";
        Console.WriteLine($"export-building-footprints: {models.Count:N0} building models -> {records.Count:N0} footprints "
            + $"({models.Count - records.Count:N0} without an outline), {total:N0} vertices ({range}) in {clock.Elapsed.TotalSeconds:F1} s");
        Console.WriteLine($"  -> {path} ({bytes.Length:N0} bytes)");
        return 0;
    }

    /// <summary>The normalized ACMF records of the whole world, sorted by model id: the export writes
    /// exactly these and the map-source identity hashes exactly these.</summary>
    public static List<BuildingFootprint> ReadWorld()
    {
        var cellDat = Dats.Cell
            ?? throw new InvalidOperationException("client_cell_1.dat is not loaded");
        return ReadRecords(BuildingModels(cellDat.Ids));
    }

    /// <summary>Every model a building placement (source kind 0) uses, over every surface landblock's
    /// LandblockInfo (the same 0..254 walk the placement identity takes).</summary>
    private static SortedSet<uint> BuildingModels(IEnumerable<uint> cellFileIds)
    {
        var models = new SortedSet<uint>();
        foreach (uint word in cellFileIds
                     .Where(key => (key & 0xFFFF) == 0xFFFE)
                     .Select(key => key >> 16)
                     .Where(word => (word >> 8) <= 254 && (word & 0xFF) <= 254))
        {
            List<ScenePlacement>? placements = LandblockObjects.ReadLandblock(word);
            if (placements is null)
            {
                continue;
            }
            foreach (ScenePlacement placement in placements)
            {
                if (placement.SourceKind == BuildingSourceKind)
                {
                    models.Add(placement.ModelId);
                }
            }
        }
        return models;
    }

    private static List<BuildingFootprint> ReadRecords(SortedSet<uint> models)
    {
        var records = new List<BuildingFootprint>();
        foreach (uint model in models)
        {
            IReadOnlyList<Vector3> points;
            try
            {
                points = BiomeProductionSource.ModelVertices(model);
            }
            catch (Exception)
            {
                continue;   // no readable geometry: the map draws this building as a square
            }
            if (FromPoints(model, points) is { } record)
            {
                records.Add(record);
            }
        }
        if (records.Count > MaximumModels)
        {
            throw new InvalidDataException($"{records.Count} building footprints exceed the ACMF limit of {MaximumModels}");
        }
        return records;
    }

    /// <summary>The footprint of a model's points, or null when they quantize outside i16 or span fewer
    /// than three non-collinear points.</summary>
    internal static BuildingFootprint? FromPoints(uint modelId, IEnumerable<Vector3> points)
    {
        var quantized = new HashSet<(int X, int Y)>();
        foreach (Vector3 point in points)
        {
            double x = Math.Round((double)point.X * UnitsPerMeter, MidpointRounding.AwayFromZero);
            double y = Math.Round((double)point.Y * UnitsPerMeter, MidpointRounding.AwayFromZero);
            if (!(x >= short.MinValue && x <= short.MaxValue && y >= short.MinValue && y <= short.MaxValue))
            {
                return null;
            }
            quantized.Add(((int)x, (int)y));
        }
        List<(int X, int Y)> hull = ConvexHull(quantized);
        if (hull.Count < 3)
        {
            return null;
        }
        Simplify(hull, MaximumVertices);
        return new BuildingFootprint(modelId, hull.Select(point => ((short)point.X, (short)point.Y)).ToArray());
    }

    /// <summary>Andrew's monotone chain over integer points: counter-clockwise from the lowest-x
    /// (then lowest-y) point, dropping repeated and collinear points.</summary>
    internal static List<(int X, int Y)> ConvexHull(IEnumerable<(int X, int Y)> points)
    {
        List<(int X, int Y)> sorted = points.Distinct().OrderBy(point => point.X).ThenBy(point => point.Y).ToList();
        if (sorted.Count < 3)
        {
            return sorted;
        }
        var hull = new List<(int X, int Y)>(sorted.Count + 1);
        void Extend((int X, int Y) point, int floor)
        {
            while (hull.Count >= floor + 2 && Cross(hull[^2], hull[^1], point) <= 0)
            {
                hull.RemoveAt(hull.Count - 1);
            }
            hull.Add(point);
        }
        foreach ((int X, int Y) point in sorted)
        {
            Extend(point, 0);
        }
        int lowerCount = hull.Count - 1;
        for (int index = sorted.Count - 2; index >= 0; --index)
        {
            Extend(sorted[index], lowerCount);
        }
        hull.RemoveAt(hull.Count - 1);   // the chain closes back on its first point
        return hull;
    }

    /// <summary>Remove the vertex with the least triangle area with its neighbours (lowest index on a
    /// tie) until at most `maximum` remain. Removing a vertex of a strictly convex polygon keeps it
    /// strictly convex, so no collinear vertex can appear.</summary>
    internal static void Simplify(List<(int X, int Y)> polygon, int maximum)
    {
        while (polygon.Count > maximum)
        {
            int best = 0;
            long bestArea = long.MaxValue;
            for (int index = 0; index < polygon.Count; ++index)
            {
                long area = Math.Abs(Cross(
                    polygon[(index + polygon.Count - 1) % polygon.Count],
                    polygon[index],
                    polygon[(index + 1) % polygon.Count]));
                if (area < bestArea)
                {
                    best = index;
                    bestArea = area;
                }
            }
            polygon.RemoveAt(best);
        }
    }

    /// <summary>A record's payload exactly as written after its model id: vertex count, then the pairs.
    /// The map-source identity hashes these bytes.</summary>
    internal static byte[] Payload(BuildingFootprint record)
    {
        int count = record.Vertices.Count;
        if (count < 3 || count > MaximumVertices)
        {
            throw new InvalidDataException($"footprint 0x{record.ModelId:X8} has {count} vertices (3..{MaximumVertices})");
        }
        byte[] payload = new byte[sizeof(ushort) + count * 2 * sizeof(short)];
        BinaryPrimitives.WriteUInt16LittleEndian(payload, (ushort)count);
        for (int index = 0; index < count; ++index)
        {
            int offset = sizeof(ushort) + index * 2 * sizeof(short);
            BinaryPrimitives.WriteInt16LittleEndian(payload.AsSpan(offset), record.Vertices[index].X);
            BinaryPrimitives.WriteInt16LittleEndian(payload.AsSpan(offset + sizeof(short)), record.Vertices[index].Y);
        }
        return payload;
    }

    internal static byte[] Serialize(IReadOnlyList<BuildingFootprint> records)
    {
        if (records.Count > MaximumModels)
        {
            throw new InvalidDataException($"{records.Count} footprints exceed the ACMF limit of {MaximumModels}");
        }
        using var bytes = new MemoryStream();
        using (var writer = new BinaryWriter(bytes))
        {
            writer.Write("ACMF"u8);
            writer.Write(Version);
            writer.Write((uint)records.Count);
            uint? previous = null;
            foreach (BuildingFootprint record in records)
            {
                if (!IsModelId(record.ModelId) || (previous is { } last && record.ModelId <= last))
                {
                    throw new InvalidDataException($"footprint 0x{record.ModelId:X8} is not a model or is out of order");
                }
                previous = record.ModelId;
                writer.Write(record.ModelId);
                writer.Write(Payload(record));
            }
        }
        return bytes.ToArray();
    }

    /// <summary>Read and validate an ACMF v1 file (magic, version, sorted unique model ids of either
    /// type, vertex counts in 3..32, no short or trailing bytes).</summary>
    internal static List<BuildingFootprint> Parse(ReadOnlySpan<byte> bytes)
    {
        int offset = 0;
        ReadOnlySpan<byte> Take(ReadOnlySpan<byte> source, int length)
        {
            if (length > source.Length - offset)
            {
                throw new InvalidDataException("ACMF is truncated");
            }
            ReadOnlySpan<byte> slice = source.Slice(offset, length);
            offset += length;
            return slice;
        }
        if (!Take(bytes, 4).SequenceEqual("ACMF"u8))
        {
            throw new InvalidDataException("not an ACMF file");
        }
        uint version = BinaryPrimitives.ReadUInt32LittleEndian(Take(bytes, 4));
        if (version != Version)
        {
            throw new InvalidDataException($"ACMF version {version} is not {Version}");
        }
        uint modelCount = BinaryPrimitives.ReadUInt32LittleEndian(Take(bytes, 4));
        if (modelCount > MaximumModels)
        {
            throw new InvalidDataException($"ACMF model count {modelCount} exceeds {MaximumModels}");
        }
        var records = new List<BuildingFootprint>((int)modelCount);
        for (uint recordIndex = 0; recordIndex < modelCount; ++recordIndex)
        {
            uint modelId = BinaryPrimitives.ReadUInt32LittleEndian(Take(bytes, 4));
            if (!IsModelId(modelId) || (records.Count > 0 && modelId <= records[^1].ModelId))
            {
                throw new InvalidDataException($"ACMF model 0x{modelId:X8} is not a model or is out of order");
            }
            int count = BinaryPrimitives.ReadUInt16LittleEndian(Take(bytes, 2));
            if (count < 3 || count > MaximumVertices)
            {
                throw new InvalidDataException($"ACMF model 0x{modelId:X8} has {count} vertices");
            }
            var vertices = new (short X, short Y)[count];
            for (int index = 0; index < count; ++index)
            {
                short x = BinaryPrimitives.ReadInt16LittleEndian(Take(bytes, 2));
                short y = BinaryPrimitives.ReadInt16LittleEndian(Take(bytes, 2));
                vertices[index] = (x, y);
            }
            records.Add(new BuildingFootprint(modelId, vertices));
        }
        if (offset != bytes.Length)
        {
            throw new InvalidDataException("ACMF has trailing bytes");
        }
        return records;
    }

    private static bool IsModelId(uint modelId) => (modelId >> 24) is 0x01 or 0x02;

    private static long Cross((int X, int Y) origin, (int X, int Y) a, (int X, int Y) b) =>
        (long)(a.X - origin.X) * (b.Y - origin.Y) - (long)(a.Y - origin.Y) * (b.X - origin.X);
}
