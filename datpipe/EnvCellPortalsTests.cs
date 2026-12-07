using System.Numerics;

namespace DatPipe;

internal static class EnvCellPortalsTests
{
    public static int Run()
    {
        var failures = new List<string>();
        void Check(bool value, string message) { if (!value) failures.Add(message); }
        var builder = new CellStructBuilder();
        // A 6 m opening 5 m tall leaning 1 m back over its height: its box is 6 x 1 m in plan, neither thin
        // nor diagonal, so only the plane says which way it runs (#4483).
        builder.Add(new[] { new Vector3(0, -3, 0), new Vector3(0, 3, 0), new Vector3(1, 3, 5), new Vector3(1, -3, 5) },
            new Vector3(5, 0, -1), portal: true);
        // The same opening with one top corner pulled 0.5 m out of the others' plane.
        builder.Add(new[] { new Vector3(0, -3, 0), new Vector3(0, 3, 0), new Vector3(1, 3, 5), new Vector3(.5f, -3, 5) },
            new Vector3(5, 0, -1), portal: true);
        var shape = builder.Build();
        var leaning = EnvCellPortals.PolygonPlane(shape, 0);
        var expected = Vector3.Normalize(new Vector3(5, 0, -1));
        Check(leaning is { } plane && Vector3.Distance(plane.Normal, expected) < 1e-4f && MathF.Abs(plane.Distance) < 1e-4f,
            "a leaning portal's plane is its own normal and distance, in its winding");
        Check(EnvCellPortals.PolygonPlane(shape, 1) is null, "a portal whose corners leave one plane has none");
        Check(EnvCellPortals.PolygonPlane(shape, 9) is null, "a polygon the shape lacks has none");

        using var bytes = new MemoryStream();
        using var writer = new BinaryWriter(bytes);
        EnvCellPortals.Encode(writer, new() { [7] = new() { (0, new Vector3(0, -3, 0), new Vector3(1, 3, 5), expected, 0f) } }, new());
        // Header, shape key and count, then the polygon id and its box.
        bytes.Position = 16 + 6 + 2 + 24;
        using var reader = new BinaryReader(bytes);
        Check(MathF.Abs(reader.ReadSingle() - expected.X) < 1e-6f && reader.ReadSingle() == 0f &&
            MathF.Abs(reader.ReadSingle() - expected.Z) < 1e-6f && reader.ReadSingle() == 0f,
            "the plane follows each portal polygon's box");
        foreach (var failure in failures) Console.Error.WriteLine("portal planes: " + failure);
        Console.WriteLine($"portal plane self-test: {(failures.Count == 0 ? "passed" : "FAILED")}");
        return failures.Count == 0 ? 0 : 1;
    }
}
