using System.Buffers;
using System.Buffers.Binary;
using System.Numerics;

namespace DatPipe;

/// <summary>
/// The LZ4 block format (https://github.com/lz4/lz4/blob/dev/doc/lz4_Block_format.md), which the game unpacks with
/// the engine's own LZ4. The same bytes always pack to the same block.
/// </summary>
internal static class Lz4Block
{
    private const int MinimumMatch = 4;
    // The format's end rules: the last match starts at least 12 bytes before the end, and the last 5 are literals.
    private const int LastMatchStart = 12;
    private const int LastLiterals = 5;
    private const int MaximumOffset = 65535;
    private const int WindowMask = 65535;
    private const int LargestHashBits = 15;
    private const int SmallestHashBits = 8;

    /// <summary>The packed bytes in <paramref name="target"/>, or 0 when they do not fit there.</summary>
    /// <param name="attempts">How many earlier matches to compare at each position.</param>
    internal static int Compress(ReadOnlySpan<byte> source, Span<byte> target, int attempts)
    {
        // A small payload gets a small table: clearing a full one would cost more than packing it.
        var hashBits = Math.Clamp(BitOperations.Log2((uint)source.Length | 1), SmallestHashBits, LargestHashBits);
        var heads = ArrayPool<int>.Shared.Rent(1 << hashBits);
        var previous = ArrayPool<int>.Shared.Rent(WindowMask + 1);
        try
        {
            heads.AsSpan(0, 1 << hashBits).Fill(-1);
            return Compress(source, target, attempts, hashBits, heads, previous);
        }
        finally
        {
            ArrayPool<int>.Shared.Return(heads);
            ArrayPool<int>.Shared.Return(previous);
        }
    }

    private static int Compress(ReadOnlySpan<byte> source, Span<byte> target, int attempts, int hashBits,
        int[] heads, int[] previous)
    {
        var written = 0;
        var anchor = 0;
        var position = 0;
        var misses = 0;
        var matchLimit = source.Length - LastLiterals;
        while (position <= source.Length - LastMatchStart - 1)
        {
            var (length, start) = FindMatch(source, position, matchLimit, attempts, hashBits, heads, previous);
            if (length < MinimumMatch)
            {
                // Data that does not pack is stepped through faster and faster.
                position += 1 + (misses++ >> 6);
                continue;
            }
            misses = 0;
            while (position > anchor && start > 0 && source[position - 1] == source[start - 1])
            {
                --position;
                --start;
                ++length;
            }
            if (!WriteSequence(source[anchor..position], target, ref written, position - start, length))
            {
                return 0;
            }
            var end = position + length;
            for (var inside = position + 1; inside < end && inside <= source.Length - LastMatchStart - 1; ++inside)
            {
                Insert(source, inside, hashBits, heads, previous);
            }
            position = anchor = end;
        }
        return WriteSequence(source[anchor..], target, ref written, 0, 0) ? written : 0;
    }

    private static int Insert(ReadOnlySpan<byte> source, int position, int hashBits, int[] heads, int[] previous)
    {
        var value = BinaryPrimitives.ReadUInt32LittleEndian(source[position..]);
        ref var head = ref heads[(int)((value * 2654435761u) >> (32 - hashBits))];
        var earlier = head;
        if (earlier == position)
        {
            return previous[position & WindowMask];
        }
        previous[position & WindowMask] = earlier;
        head = position;
        return earlier;
    }

    private static (int Length, int Start) FindMatch(ReadOnlySpan<byte> source, int position, int limit, int attempts,
        int hashBits, int[] heads, int[] previous)
    {
        var bestLength = 0;
        var bestStart = 0;
        var value = BinaryPrimitives.ReadUInt32LittleEndian(source[position..]);
        var candidate = Insert(source, position, hashBits, heads, previous);
        for (var attempt = 0; attempt < attempts && candidate >= 0 && position - candidate <= MaximumOffset; ++attempt)
        {
            if (BinaryPrimitives.ReadUInt32LittleEndian(source[candidate..]) == value)
            {
                var length = MatchLength(source, candidate, position, limit);
                if (length > bestLength)
                {
                    bestLength = length;
                    bestStart = candidate;
                }
            }
            var next = previous[candidate & WindowMask];
            if (next >= candidate)
            {
                break;
            }
            candidate = next;
        }
        return (bestLength, bestStart);
    }

    private static int MatchLength(ReadOnlySpan<byte> source, int earlier, int position, int limit)
    {
        var length = 0;
        while (position + length + 8 <= limit)
        {
            var difference = BinaryPrimitives.ReadUInt64LittleEndian(source[(earlier + length)..])
                ^ BinaryPrimitives.ReadUInt64LittleEndian(source[(position + length)..]);
            if (difference != 0)
            {
                return length + (BitOperations.TrailingZeroCount(difference) >> 3);
            }
            length += 8;
        }
        while (position + length < limit && source[earlier + length] == source[position + length])
        {
            ++length;
        }
        return length;
    }

    // One sequence: the literals before a match, then the match. The last sequence has no match (length 0).
    private static bool WriteSequence(ReadOnlySpan<byte> literals, Span<byte> target, ref int written, int offset, int length)
    {
        var worst = 1 + literals.Length / 255 + 1 + literals.Length + 2 + length / 255 + 1;
        if (written + worst > target.Length)
        {
            return false;
        }
        var token = written++;
        target[token] = (byte)(Math.Min(literals.Length, 15) << 4);
        WriteLength(target, ref written, literals.Length);
        literals.CopyTo(target[written..]);
        written += literals.Length;
        if (length > 0)
        {
            BinaryPrimitives.WriteUInt16LittleEndian(target[written..], (ushort)offset);
            written += 2;
            target[token] |= (byte)Math.Min(length - MinimumMatch, 15);
            WriteLength(target, ref written, length - MinimumMatch);
        }
        return true;
    }

    private static void WriteLength(Span<byte> target, ref int written, int length)
    {
        for (length -= 15; length >= 0; length -= 255)
        {
            target[written++] = (byte)Math.Min(length, 255);
        }
    }

    /// <summary>Unpack a block into <paramref name="target"/>, whose length is the unpacked size.</summary>
    internal static void Decompress(ReadOnlySpan<byte> source, Span<byte> target)
    {
        var read = 0;
        var written = 0;
        while (true)
        {
            var token = source[read++];
            var literals = ReadLength(source, ref read, token >> 4);
            source.Slice(read, literals).CopyTo(target[written..]);
            read += literals;
            written += literals;
            if (read == source.Length)
            {
                break;
            }
            var offset = BinaryPrimitives.ReadUInt16LittleEndian(source[read..]);
            read += 2;
            var length = ReadLength(source, ref read, token & 15) + MinimumMatch;
            if (offset == 0 || offset > written)
            {
                throw new InvalidDataException("an LZ4 match starts before its block");
            }
            // A match may overlap its own output, so it is copied in pieces of its offset.
            for (var piece = target.Slice(written - offset, offset); length > 0;)
            {
                var take = Math.Min(length, offset);
                piece[..take].CopyTo(target[written..]);
                written += take;
                length -= take;
            }
        }
        if (written != target.Length)
        {
            throw new InvalidDataException("an LZ4 block unpacked to another size");
        }
    }

    private static int ReadLength(ReadOnlySpan<byte> source, ref int read, int length)
    {
        if (length == 15)
        {
            byte more;
            do
            {
                more = source[read++];
                length += more;
            }
            while (more == 255);
        }
        return length;
    }
}
