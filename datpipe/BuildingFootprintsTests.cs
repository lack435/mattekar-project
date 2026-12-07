using System.Numerics;

namespace DatPipe;

/// <summary>DAT-independent checks of the ACMF footprint geometry (quantize, hull, simplify) and its
/// record serialization.</summary>
internal static class BuildingFootprintsTests
{
    public static int Run()
    {
        var failures = new List<string>();
        void Check(bool value, string message) { if (!value) failures.Add(message); }
        static string Text(IEnumerable<(short X, short Y)> vertices) =>
            string.Join(" ", vertices.Select(vertex => $"({vertex.X},{vertex.Y})"));

        // A 4 x 2 m box with interior points, an edge midpoint, a repeat and height variation: its four
        // corners in 1/16 m units, counter-clockwise from the lowest-x then lowest-y corner.
        Vector3[] box =
        {
            new(0, 0, 0), new(4, 0, 3), new(4, 2, 0), new(0, 2, 5), new(2, 0, 0), new(1, 1, 1),
            new(3, 0.5f, 2), new(4, 2, 9), new(2.5f, 1.5f, 0),
        };
        BuildingFootprint? rectangle = BuildingFootprints.FromPoints(0x01000001, box);
        Check(rectangle is not null && Text(rectangle.Vertices) == "(0,0) (64,0) (64,32) (0,32)",
            $"a box is its four corners counter-clockwise, got {(rectangle is null ? "none" : Text(rectangle.Vertices))}");

        // Quantizing comes first: 1 cm below the bottom edge rounds onto it and so is collinear and dropped;
        // a half unit rounds away from zero.
        BuildingFootprint? snapped = BuildingFootprints.FromPoints(0x01000002, new Vector3[]
        {
            new(0, 0, 0), new(1, 0, 0), new(1, 1, 0), new(0, 1, 0), new(0.5f, -0.01f, 0),
        });
        Check(snapped is not null && Text(snapped.Vertices) == "(0,0) (16,0) (16,16) (0,16)",
            "a point that quantizes onto an edge is collinear and dropped");
        BuildingFootprint? halves = BuildingFootprints.FromPoints(0x01000003, new Vector3[]
        {
            new(-0.03125f, -0.03125f, 0), new(1.03125f, 0, 0), new(0, 1, 0),
        });
        Check(halves is not null && Text(halves.Vertices) == "(-1,-1) (17,0) (0,16)",
            "a half unit rounds away from zero");

        // Fewer than three non-collinear points, or a point past i16, give no record.
        Check(BuildingFootprints.FromPoints(0x01000004, new Vector3[] { new(0, 0, 0), new(1, 1, 0), new(2, 2, 7), new(3, 3, 0) }) is null,
            "collinear points give no record");
        Check(BuildingFootprints.FromPoints(0x01000004, new Vector3[] { new(0, 0, 0), new(0, 0, 4), new(0.01f, 0, 0) }) is null,
            "points that quantize to one give no record");
        Check(BuildingFootprints.FromPoints(0x01000004, Array.Empty<Vector3>()) is null, "no points give no record");
        Check(BuildingFootprints.FromPoints(0x01000004, new Vector3[] { new(0, 0, 0), new(2100, 0, 0), new(0, 1, 0) }) is null,
            "a point outside i16 units gives no record");

        // A 40-point circle keeps 32 of its own vertices in their order, still strictly convex and CCW.
        var circle = new List<Vector3>();
        for (int index = 0; index < 40; ++index)
        {
            double angle = index * 2 * Math.PI / 40;
            circle.Add(new Vector3((float)(10 * Math.Cos(angle)), (float)(10 * Math.Sin(angle)), 0));
        }
        List<(int X, int Y)> fullHull = BuildingFootprints.ConvexHull(circle.Select(point =>
            ((int)Math.Round(point.X * 16.0, MidpointRounding.AwayFromZero), (int)Math.Round(point.Y * 16.0, MidpointRounding.AwayFromZero))));
        Check(fullHull.Count == 40, $"the circle's hull keeps all 40 points, got {fullHull.Count}");
        BuildingFootprint? round = BuildingFootprints.FromPoints(0x02000001, circle);
        bool convex = round is not null && round.Vertices.Count == BuildingFootprints.MaximumVertices;
        if (round is not null)
        {
            var kept = round.Vertices.Select(vertex => fullHull.IndexOf((vertex.X, vertex.Y))).ToList();
            convex &= kept.All(index => index >= 0) && kept.Zip(kept.Skip(1)).All(pair => pair.First < pair.Second);
            for (int index = 0; index < round.Vertices.Count; ++index)
            {
                var a = round.Vertices[index];
                var b = round.Vertices[(index + 1) % round.Vertices.Count];
                var c = round.Vertices[(index + 2) % round.Vertices.Count];
                convex &= (long)(b.X - a.X) * (c.Y - a.Y) - (long)(b.Y - a.Y) * (c.X - a.X) > 0;
            }
        }
        Check(convex, "a 40-point circle reduces to 32 of its vertices, in order, strictly convex and counter-clockwise");

        // Least area goes first, lowest index on a tie: a rectangle's corners all tie, so index 0 goes.
        var corners = new List<(int X, int Y)> { (0, 0), (64, 0), (64, 32), (0, 32) };
        BuildingFootprints.Simplify(corners, 3);
        Check(corners.SequenceEqual(new[] { (64, 0), (64, 32), (0, 32) }), "a tie removes the lowest index");
        var kite = new List<(int X, int Y)> { (0, 0), (10, -1), (20, 0), (10, 10) };
        BuildingFootprints.Simplify(kite, 3);
        Check(kite.SequenceEqual(new[] { (0, 0), (20, 0), (10, 10) }), "the vertex with the least triangle area goes");

        // Serialization round trip, layout and rejection of malformed files.
        var records = new List<BuildingFootprint>
        {
            rectangle ?? new BuildingFootprint(0x01000001, Array.Empty<(short, short)>()),
            new BuildingFootprint(0x02000010, new (short X, short Y)[] { (-32768, -5), (32767, 0), (0, 32767) }),
        };
        try
        {
            byte[] bytes = BuildingFootprints.Serialize(records);
            Check(bytes.Length == 12 + (4 + 2 + 4 * 4) + (4 + 2 + 4 * 3), $"two records are {bytes.Length} bytes");
            Check(bytes.AsSpan(0, 12).SequenceEqual(new byte[] { (byte)'A', (byte)'C', (byte)'M', (byte)'F', 1, 0, 0, 0, 2, 0, 0, 0 }),
                "the header is magic, version 1 and the model count");
            Check(bytes.AsSpan(12, 10).SequenceEqual(new byte[] { 0x01, 0, 0, 0x01, 4, 0, 0, 0, 0, 0 }),
                "a record is its model id, vertex count and first vertex, little-endian");
            List<BuildingFootprint> parsed = BuildingFootprints.Parse(bytes);
            Check(parsed.Count == records.Count && parsed.Zip(records).All(pair =>
                    pair.First.ModelId == pair.Second.ModelId && pair.First.Vertices.SequenceEqual(pair.Second.Vertices)),
                "records read back as written");
            Check(BuildingFootprints.Parse(BuildingFootprints.Serialize(Array.Empty<BuildingFootprint>())).Count == 0,
                "an empty file reads back empty");
            Check(Rejects(bytes.Concat(new byte[] { 0 }).ToArray()), "a trailing byte is rejected");
            Check(Rejects(bytes[..^1]), "a short file is rejected");
            byte[] version = (byte[])bytes.Clone();
            version[4] = 2;
            Check(Rejects(version), "another version is rejected");
            byte[] magic = (byte[])bytes.Clone();
            magic[3] = (byte)'P';
            Check(Rejects(magic), "another magic is rejected");
            byte[] count = (byte[])bytes.Clone();
            count[16] = 2;
            Check(Rejects(count), "a vertex count below 3 is rejected");
            byte[] kind = (byte[])bytes.Clone();
            kind[15] = 0x03;
            Check(Rejects(kind), "a model id of neither type is rejected");
            byte[] order = (byte[])bytes.Clone();
            order[15] = 0x02;
            order[12] = 0x20;
            Check(Rejects(order), "an unsorted model is rejected");
            Check(Throws(() => BuildingFootprints.Serialize(new[] { records[1], records[0] })),
                "the writer refuses unsorted records");
        }
        catch (Exception ex)
        {
            failures.Add($"serialization threw {ex.GetType().Name}: {ex.Message}");
        }

        foreach (var failure in failures) Console.Error.WriteLine("building footprints: " + failure);
        Console.WriteLine($"building footprint self-test: {(failures.Count == 0 ? "passed" : "FAILED")}");
        return failures.Count == 0 ? 0 : 1;
    }

    private static bool Rejects(byte[] bytes) => Throws(() => BuildingFootprints.Parse(bytes));

    private static bool Throws(Action action)
    {
        try { action(); return false; }
        catch (InvalidDataException) { return true; }
    }
}
