using System.IO.Compression;

namespace DatPipe;

/// <summary>Compresses one record of a blob in memory, so that records compress side by side and are written
/// in order. The bytes are those of a ZLibStream over the file itself.</summary>
internal static class ZlibPayload
{
    internal static byte[] Compress(params byte[][] parts)
    {
        using var output = new MemoryStream();
        using (var zlib = new ZLibStream(output, CompressionLevel.Optimal, leaveOpen: true))
        {
            foreach (var part in parts)
                zlib.Write(part, 0, part.Length);
        }
        return output.ToArray();
    }
}
