using System.Buffers.Binary;
using System.IO;
using System.Security.Cryptography;

namespace ACSetupWizard;

/// <summary>One landblock's part of a world set tier file: where its bytes are, and the digest the
/// file lists for them.</summary>
internal sealed record WorldSetBlock(string Digest, long Offset, int Size, byte[] Prefix)
{
    /// <summary>Whether these bytes are the block the digest names (tier writers hash the block's
    /// word, base height and count before its payload).</summary>
    internal bool Matches(ReadOnlySpan<byte> payload)
    {
        using IncrementalHash hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        hash.AppendData(Prefix);
        hash.AppendData(payload);
        return Convert.ToHexStringLower(hash.GetHashAndReset()) == Digest;
    }
}

/// <summary>
/// The list of blocks at the start of a ground coverage (ACBC) or family dressing (ACBK) file, as
/// tools/biome/compact_coverage_v1.py and family_dressing_v1.py write it. Setup uses it to fetch
/// only the blocks a player does not have (#10013). It is a hint, never an authority: a file built
/// from it counts only once it matches its SHA-256 in the signed world set manifest, and a list
/// this does not understand means the whole file is fetched.
/// </summary>
internal sealed record WorldSetBlockList(int HeadBytes, IReadOnlyList<WorldSetBlock> Blocks)
{
    /// <summary>The bytes that say how long the list is.</summary>
    internal const int PreambleBytes = 64;
    private const int MaximumHeadBytes = 1 << 20;
    private const int EntryBytes = 64;
    private const int DigestOffset = 24;

    // Byte offsets of the fields each header holds; TableBytesAt is -1 for a header with no table.
    private sealed record Layout(uint Version, int HeaderBytes, int BlockCountAt, int EntryBytesAt,
                                 int TableBytesAt, int PayloadOffsetAt, bool Coverage);

    private static readonly Layout CoverageLayout = new(3, 176, 28, 36, -1, 40, Coverage: true);
    private static readonly Layout DressingLayout = new(1, 242, 26, 30, 38, 42, Coverage: false);

    internal static bool AppliesTo(string path) =>
        path.EndsWith(".acbc", StringComparison.Ordinal) || path.EndsWith(".acbk", StringComparison.Ordinal);

    /// <summary>The length of the header and block list, from the file's first PreambleBytes; null when it
    /// is not a file this reads.</summary>
    internal static int? ReadHeadBytes(ReadOnlySpan<byte> start)
    {
        if (LayoutOf(start) is not Layout layout)
        {
            return null;
        }
        long table = layout.TableBytesAt < 0 ? 0 : U32(start, layout.TableBytesAt);
        long blocks = U32(start, layout.BlockCountAt);
        long head = layout.HeaderBytes + table + blocks * EntryBytes;
        return blocks > 0 && head <= MaximumHeadBytes && U32(start, layout.EntryBytesAt) == EntryBytes
            && BinaryPrimitives.ReadUInt64LittleEndian(start[layout.PayloadOffsetAt..]) == (ulong)head
            ? (int)head : null;
    }

    /// <summary>The list in a file's head, or null unless its blocks fill a file of exactly fileBytes.</summary>
    internal static WorldSetBlockList? Parse(ReadOnlySpan<byte> head, long fileBytes)
    {
        if (ReadHeadBytes(head) is not int headBytes || head.Length < headBytes
            || BinaryPrimitives.ReadUInt64LittleEndian(head[12..]) != (ulong)fileBytes)
        {
            return null;
        }
        Layout layout = LayoutOf(head)!;
        int count = (int)U32(head, layout.BlockCountAt);
        var blocks = new WorldSetBlock[count];
        long next = headBytes;
        for (int index = 0; index < count; index++)
        {
            ReadOnlySpan<byte> entry = head.Slice(headBytes - (count - index) * EntryBytes, EntryBytes);
            // Coverage lists its mask and height parts separately; they are one run of bytes.
            long size = layout.Coverage
                ? (long)U32(entry, 16) - U32(entry, 12) + U32(entry, 20)
                : U32(entry, 16);
            if (headBytes + (long)U32(entry, 12) != next || size <= 0 || size > fileBytes - next)
            {
                return null;
            }
            blocks[index] = new(Convert.ToHexStringLower(entry.Slice(DigestOffset, SHA256.HashSizeInBytes)),
                                next, (int)size, entry[..12].ToArray());
            next += size;
        }
        return next == fileBytes ? new(headBytes, blocks) : null;
    }

    /// <summary>The list of an installed file, or null when it cannot be read.</summary>
    internal static WorldSetBlockList? ReadInstalled(string path)
    {
        try
        {
            using FileStream stream = new(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
            byte[] start = new byte[PreambleBytes];
            if (stream.ReadAtLeast(start, start.Length, throwOnEndOfStream: false) != start.Length
                || ReadHeadBytes(start) is not int headBytes || headBytes > stream.Length)
            {
                return null;
            }
            byte[] head = new byte[headBytes];
            stream.Position = 0;
            stream.ReadExactly(head);
            return Parse(head, stream.Length);
        }
        catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private static Layout? LayoutOf(ReadOnlySpan<byte> start)
    {
        if (start.Length < PreambleBytes)
        {
            return null;
        }
        Layout? layout = start[..4].SequenceEqual("ACBC"u8) ? CoverageLayout
            : start[..4].SequenceEqual("ACBK"u8) ? DressingLayout : null;
        return layout is not null && U32(start, 4) == layout.Version && U32(start, 8) == layout.HeaderBytes
            ? layout : null;
    }

    private static uint U32(ReadOnlySpan<byte> bytes, int offset) =>
        BinaryPrimitives.ReadUInt32LittleEndian(bytes[offset..]);
}
