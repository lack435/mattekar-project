using System.Numerics;

using DatPipe.Dat;

namespace DatPipe;

internal static class EnvCellTunnelsTests
{
    private static DatCellStruct Straight(bool brokenCurve = false, bool extraGeometry = false, int dropPortal = -1)
    {
        var builder = new CellStructBuilder();
        var profile = new[] { new Vector2(-2.3f, 0), new Vector2(-2.66667f, 2.1f),
            new Vector2(-2.3029f, 3.1f), new Vector2(-1.45f, 3.75f),
            new Vector2(1.45f, 3.75f), new Vector2(2.3029f, 3.1f),
            new Vector2(2.66667f, 2.1f), new Vector2(2.3f, 0) };
        if (brokenCurve) profile[1] = new(-2.3f, 2.1f);
        Vector3 Point(int i, float y) => new(profile[i].X, y, profile[i].Y);
        foreach (var y in new[] { -5f, 5f })
            builder.Add(Enumerable.Range(0, 8).Select(i => Point(i, y)).ToArray(), Vector3.UnitY, portal: true);
        for (int i = 0; i < 8; i++)
            builder.Add(new[] { Point(i, -5), Point((i+1)%8, -5), Point((i+1)%8, 5), Point(i, 5) },
                Vector3.UnitZ, surface: (short)(i%4));
        if (extraGeometry)
            builder.Add(new[] { new Vector3(0,0,1), new Vector3(0,1,1), new Vector3(0,1,2) }, Vector3.UnitX);
        return builder.Build(dropPortal);
    }

    public static int Run()
    {
        var failures = new List<string>();
        void Check(bool value, string message) { if (!value) failures.Add(message); }
        var tunnel = EnvCellTunnels.Analyze(Straight());
        Check(tunnel.Part == 4 && tunnel.MaskSlots.SequenceEqual(new ushort[] {0,1,2,3}) && tunnel.Openings.Length == 2,
            "profile recognizes straight shell and actual drawable slot indices without shape IDs");
        Check(EnvCellTunnels.Analyze(Straight(brokenCurve: true)).Part == 0, "equal bounds with another curve stays native");
        Check(EnvCellTunnels.Analyze(Straight(extraGeometry: true)).Part == 0, "internal extra geometry stays native");
        var split = Straight(dropPortal: 1);
        var boundary = EnvCellTunnels.Analyze(split);
        Check(boundary.Part == 0 && boundary.MaskSlots.Length == 0 && boundary.Openings.Length == 1,
            "unsupported shell retains independently recognized boundary opening");
        using var bytes = new MemoryStream();
        using var writer = new BinaryWriter(bytes);
        EnvCellTunnels.Encode(writer, tunnel);
        bytes.Position = 0;
        using var reader = new BinaryReader(bytes);
        Check(reader.ReadByte() == 4 && reader.ReadByte() == 4 && reader.ReadUInt16() == 0,
            "descriptor serializes part and actual mask indices");
        using var sidecar = new MemoryStream();
        using var sidecarWriter = new BinaryWriter(sidecar);
        EnvCellPortals.Encode(sidecarWriter,
            new() { [7] = new() { (3, Vector3.Zero, Vector3.One, Vector3.UnitX, 0f) } }, new(),
            tunnels: new() { [7] = new(0, Array.Empty<ushort>(), new ushort[] {3, 4}) });
        // Header + shape key/count + one polygon box + absent arch/regions/part/masks.
        sidecar.Position = 16 + 6 + 42 + 4;
        using var sidecarReader = new BinaryReader(sidecar);
        Check(sidecarReader.ReadByte() == 1 && sidecarReader.ReadUInt16() == 3,
            "unused structure opening without exported bounds is omitted from the sidecar");
        foreach (var failure in failures) Console.Error.WriteLine("tunnel extraction: " + failure);
        Console.WriteLine($"tunnel extraction self-test: {(failures.Count == 0 ? "passed" : "FAILED")}");
        return failures.Count == 0 ? 0 : 1;
    }
}
