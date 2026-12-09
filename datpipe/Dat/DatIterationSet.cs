using System.Buffers.Binary;

namespace DatPipe.Dat;

internal static class DatIterationSet
{
    // Mirrors the DDD packed iteration set in AcDatDownloadMessages.cpp. The first word is a count.
    internal static uint ReadHighest(ReadOnlySpan<byte> record)
    {
        const uint runBit = 0x80000000;
        const uint singletonSignBit = 0x40000000;
        const uint maximumIterations = 100000;

        if (!TryReadWord(ref record, out uint remaining) || remaining > maximumIterations)
        {
            return 0;
        }
        uint highest = 0;
        while (remaining > 0)
        {
            if (!TryReadWord(ref record, out uint token))
            {
                return 0;
            }
            uint count = 1;
            uint first = (token & singletonSignBit) == 0 ? token : token | runBit;
            if ((token & runBit) != 0)
            {
                count = unchecked(0u - token);
                if (count > remaining || !TryReadWord(ref record, out first))
                {
                    return 0;
                }
            }
            if (first > uint.MaxValue - (count - 1))
            {
                return 0;
            }
            highest = Math.Max(highest, first + (count - 1));
            remaining -= count;
        }
        return highest;
    }

    private static bool TryReadWord(ref ReadOnlySpan<byte> record, out uint word)
    {
        if (!BinaryPrimitives.TryReadUInt32LittleEndian(record, out word))
        {
            return false;
        }
        record = record[sizeof(uint)..];
        return true;
    }
}
