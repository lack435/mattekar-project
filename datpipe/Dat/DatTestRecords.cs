namespace DatPipe.Dat;

/// <summary>Synthetic DAT records for the DAT-independent self-tests: each is written in the retail
/// layout and read back through the real parser, so a test exercises the same path a DAT does.</summary>
internal static class DatTestRecords
{
    /// <summary>A setup with the given parts (and parent indices when given) and nothing else.</summary>
    internal static DatSetup Setup(IReadOnlyList<uint> parts, IReadOnlyList<uint>? parents = null,
        uint id = 0x02000000)
    {
        using var bytes = new MemoryStream();
        using var writer = new BinaryWriter(bytes);
        writer.Write(id);
        writer.Write(parents is null ? 0u : 1u); // flags: parent indices present
        writer.Write((uint)parts.Count);
        foreach (var part in parts)
        {
            writer.Write(part);
        }
        if (parents is not null)
        {
            if (parents.Count != parts.Count)
            {
                throw new ArgumentException("one parent index per part", nameof(parents));
            }
            foreach (var parent in parents)
            {
                writer.Write(parent);
            }
        }
        for (var empty = 0; empty < 5; ++empty)
        {
            writer.Write(0u); // holding locations, connection points, placements, cylinders, spheres
        }
        for (var value = 0; value < 4 + 4 + 4; ++value)
        {
            writer.Write(0f); // heights and radius, sorting sphere, selection sphere
        }
        writer.Write(0u); // lights
        for (var value = 0; value < 5; ++value)
        {
            writer.Write(0u); // default animation, script, motion, sound and script tables
        }
        var cursor = new DatCursor(bytes.ToArray());
        return DatSetup.Unpack(id, ref cursor);
    }
}
