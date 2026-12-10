using System.Numerics;
using DatPipe.Dat;

namespace DatPipe;

internal static class EnvCellArchesTests
{
    private static DatCellStruct Shape(float width = 8f, float depth = 3.93334f, float yaw = 0,
        bool brokenCurve = false, bool extraGeometry = false, short floor = 2, int dropPortal = -1)
    {
        var builder = new CellStructBuilder();
        var rotation = Quaternion.CreateFromAxisAngle(Vector3.UnitZ, yaw);
        var center = new Vector3(-2.5f, 2.5f, 0);
        Vector3 Point(float x, float y, float z) => Vector3.Transform(new Vector3(x, y, z), rotation) + center;
        Vector3 Curve(float x, int i) => Point(x, -width / 2 * MathF.Cos(i * MathF.PI / 8),
            5 * MathF.Sin(i * MathF.PI / 8) + (brokenCurve && i == 3 ? .5f : 0));
        foreach (var x in new[] { -depth / 2, depth / 2 })
            builder.Add(Enumerable.Range(0, 9).Select(i => Curve(x, i)).ToArray(),
                Vector3.Transform(Vector3.UnitX, rotation), portal: true);
        builder.Add(new[] { Point(-depth/2, -width/2, 0), Point(-depth/2, width/2, 0),
            Point(depth/2, width/2, 0), Point(depth/2, -width/2, 0) }, Vector3.UnitZ, surface: floor);
        for (int i = 0; i < 8; i++)
            builder.Add(new[] { Curve(-depth/2, i), Curve(depth/2, i), Curve(depth/2, i+1), Curve(-depth/2, i+1) },
                Vector3.UnitZ, surface: (short)(i >= 2 && i < 6 ? 4 : 1));
        if (extraGeometry)
            builder.Add(new[] { Point(0, 0, 0), Point(0, 1, 0), Point(0, 1, 6), Point(0, 0, 6) }, Vector3.UnitX);
        return builder.Build(dropPortal);
    }

    public static int Run()
    {
        var failures = new List<string>();
        void Check(bool value, string message) { if (!value) failures.Add(message); }
        var wide = EnvCellArches.Analyze(Shape());
        Check(wide is { Profile: 1, Floor: 2 } && wide.StyleSlots.SequenceEqual(new ushort[] { 1 }) &&
            wide.MaskSlots.SequenceEqual(new ushort[] { 1, 4 }), "wide curve recognizes floor, finish and masked skin slots");
        var narrow = EnvCellArches.Analyze(Shape(3.2f, 2.78128f, .73f));
        Check(narrow is { Profile: 2 } && Vector3.Distance(narrow.Center, new Vector3(-2.5f, 2.5f, 0)) < .001f &&
            MathF.Abs(Vector2.Dot(narrow.Normal, new Vector2(MathF.Cos(.73f), MathF.Sin(.73f)))) > .999f,
            "rotated/translated narrow opening carries its actual frame");
        Check(EnvCellArches.Analyze(Shape(depth: 2)) is null, "uncovered depth stays native");
        Check(EnvCellArches.Analyze(Shape(brokenCurve: true)) is null, "similar bounds with a different curve stay native");
        Check(EnvCellArches.Analyze(Shape(extraGeometry: true)) is null, "a shell containing other geometry is not hidden");
        Check(EnvCellArches.Analyze(Shape(floor: 1)) is null, "a shared floor/skin slot cannot be masked safely");
        var split = Shape(dropPortal: 1);
        Check(EnvCellArches.Analyze(split) is null, "split or unpaired opening stays native");
        using var bytes = new MemoryStream();
        using var writer = new BinaryWriter(bytes);
        EnvCellPortals.Encode(writer,
            new() { [7] = new() }, new() { [0x8C04] = new() { (0x101, new()) } },
            new() { [7] = narrow! });
        bytes.Position = 4;
        using var reader = new BinaryReader(bytes);
        Check(reader.ReadUInt32() == 6, "recognized opening writer versions the persisted portal format");
        bytes.Position = 22;
        Check(reader.ReadByte() == 2 && MathF.Abs(reader.ReadSingle() + 2.5f) < .001f,
            "opening profile and canonical-frame position serialize after the shape polygons");
        foreach (var failure in failures) Console.Error.WriteLine("arch extraction: " + failure);
        Console.WriteLine($"arch extraction self-test: {(failures.Count == 0 ? "passed" : "FAILED")}");
        return failures.Count == 0 ? 0 : 1;
    }
}
