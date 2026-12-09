using System.Buffers.Binary;
using Microsoft.Win32.SafeHandles;

namespace DatPipe.Dat;

/// <summary>
/// The native client's per-server DAT overlay (issue #7539; AcClientCore AcDatOverlay.cpp): records a DAT-patching
/// server sent at login, kept beside the player's DATs instead of in them. One file per DAT
/// (<c>client_portal.ovl</c>, ...): an 8-byte header (magic "MKDO", version 1), then records appended in arrival
/// order, each u8 kind (1 stored, 2 purged, 3 iteration applied), u32 id, u32 iteration, u8 compressed, u32 size
/// and size payload bytes, which are the record exactly as a DAT entry stores it. The last record for an id wins.
/// A record that does not fit ends the scan (the client cuts such a tail off when it next opens the overlay).
/// </summary>
internal static class DatOverlay
{
    private const uint Magic = 0x4F444B4D;
    private const uint Version = 1;
    private const int HeaderBytes = 8;
    private const int RecordHeaderBytes = 14;
    private const byte KindStored = 1;
    private const byte KindPurged = 2;
    private const byte KindIterationApplied = 3;

    /// <summary>One id's last record: its payload's place in the overlay file, or a purge.</summary>
    internal readonly record struct Record(long PayloadOffset, uint Size, uint Iteration, bool IsCompressed, bool IsPurged);

    /// <summary>The overlay file for a DAT (client_portal.dat -> client_portal.ovl) in an overlay folder.</summary>
    public static string FileFor(string overlayDirectory, string datPath) =>
        System.IO.Path.Combine(overlayDirectory, System.IO.Path.GetFileNameWithoutExtension(datPath) + ".ovl");

    /// <summary>Every id's last record; empty for a missing, short or foreign file.</summary>
    public static Dictionary<uint, Record> Read(SafeFileHandle handle, out uint highestAppliedIteration)
    {
        highestAppliedIteration = 0;
        var records = new Dictionary<uint, Record>();
        var length = RandomAccess.GetLength(handle);
        var header = new byte[RecordHeaderBytes];
        if (length < HeaderBytes || RandomAccess.Read(handle, header.AsSpan(0, HeaderBytes), 0) != HeaderBytes ||
            BinaryPrimitives.ReadUInt32LittleEndian(header) != Magic ||
            BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(4)) != Version)
        {
            return records;
        }
        long position = HeaderBytes;
        while (length - position >= RecordHeaderBytes &&
               RandomAccess.Read(handle, header, position) == RecordHeaderBytes)
        {
            var kind = header[0];
            var id = BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(1));
            var iteration = BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(5));
            var compressed = header[9];
            var size = BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(10));
            var payload = position + RecordHeaderBytes;
            var knownKind = kind is KindStored or KindPurged or KindIterationApplied;
            if (!knownKind || compressed > 1 || (kind != KindStored && size != 0) || size > length - payload)
            {
                break;
            }
            if (kind == KindIterationApplied)
            {
                highestAppliedIteration = Math.Max(highestAppliedIteration, iteration);
            }
            else
            {
                records[id] = new Record(payload, size, iteration, compressed != 0, kind == KindPurged);
            }
            position = payload + size;
        }
        return records;
    }
}
