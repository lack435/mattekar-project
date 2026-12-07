using System.Buffers.Binary;

namespace DatPipe.Dat;

/// <summary>Little-endian reader over one DAT object's bytes, the shape retail UnPack routines
/// consume (a cursor advanced field by field, with 4-byte alignment after variable data).</summary>
internal ref struct DatCursor
{
    private readonly ReadOnlySpan<byte> Data;

    public DatCursor(ReadOnlySpan<byte> bytes)
    {
        Data = bytes;
    }

    public int Position { get; private set; } = 0;

    public readonly int Remaining => Data.Length - Position;

    public byte Byte() => Take(1)[0];

    public ushort UInt16() => BinaryPrimitives.ReadUInt16LittleEndian(Take(2));

    public uint UInt32() => BinaryPrimitives.ReadUInt32LittleEndian(Take(4));

    public int Int32() => BinaryPrimitives.ReadInt32LittleEndian(Take(4));

    public float Single() => BinaryPrimitives.ReadSingleLittleEndian(Take(4));

    public double Double() => BinaryPrimitives.ReadDoubleLittleEndian(Take(8));

    public System.Numerics.Vector3 Vector3() => new(Single(), Single(), Single());

    /// <summary>A record count, checked against the bytes left before anything is allocated for it:
    /// each element takes at least <paramref name="minimumBytesEach"/>.</summary>
    public readonly int Count(long count, int minimumBytesEach)
    {
        if (count < 0 || count * Math.Max(1, minimumBytesEach) > Remaining)
        {
            throw new InvalidDataException(
                $"count {count} needs at least {count * Math.Max(1, minimumBytesEach)} bytes; {Remaining} left at {Position}");
        }
        return (int)count;
    }

    /// <summary>Retail's compressed count (SB_As32Bit_Compressed_Serialize 0x65BD90): one byte below
    /// 0x80; else two bytes (15 bits) or, with bit 0x40 of the first, two bytes plus a u16 (30 bits).</summary>
    public uint PackedUInt32()
    {
        var first = Byte();
        if (first < 0x80)
        {
            return first;
        }
        var second = Byte();
        var high = (uint)((first << 8) | second);
        return (first & 0x40) != 0 ? ((high & 0x3FFF) << 16) | UInt16() : high & 0x7FFF;
    }

    /// <summary>A legacy PackableHashTable's entry count (PackableHashTable UnPack, e.g. 0x5968F0): a u32
    /// whose low 16 bits count the entries and high 16 bits size the table.</summary>
    public int PackableTableCount(int minimumBytesEach) => Count(UInt32() & 0xFFFF, minimumBytesEach);

    /// <summary>An archive IntrusiveHashTable's entry count (the SerializeIntrusiveHashTable bodies, e.g.
    /// the one LayoutDesc_Serialize 0x69B370 calls): a u8 bucket-prime index, which retail rejects past
    /// its 23 primes, then a <see cref="PackedUInt32"/> count.</summary>
    public int HashTableCount(int minimumBytesEach)
    {
        var bucket = Byte();
        if (bucket >= 23)
        {
            throw new InvalidDataException($"hash table bucket index {bucket} at {Position - 1}");
        }
        return Count(PackedUInt32(), minimumBytesEach);
    }

    public byte[] Bytes(int count) => Take(count).ToArray();

    /// <summary>An archive string (PStringBase&lt;char&gt; serialize): a compressed length, then that many
    /// Windows-1252 characters, no terminator or padding.</summary>
    public string ArchiveString()
    {
        var length = Count(PackedUInt32(), 1);
        return System.Text.Encoding.GetEncoding(1252).GetString(Take(length));
    }

    /// <summary>An archive wide string (PStringBase&lt;unsigned short&gt; serialize): a compressed
    /// count of UTF-16 code units, then the units.</summary>
    public string ArchiveWideString()
    {
        var units = Count(PackedUInt32(), 2);
        return System.Text.Encoding.Unicode.GetString(Take(units * 2));
    }

    /// <summary>An archive hash table's header (IntrusiveHashTable serialize): the bucket-prime
    /// index (below 23) and the compressed element count, which is returned.</summary>
    public long ArchiveHashCount()
    {
        var bucketIndex = Byte();
        if (bucketIndex >= 23)
        {
            throw new InvalidDataException($"hash table bucket index {bucketIndex}");
        }
        return PackedUInt32();
    }

    /// <summary>An archive hash table of u32 to archive string, in stored order.</summary>
    public Dictionary<uint, string> ArchiveNameTable()
    {
        var count = Count(ArchiveHashCount(), 5);
        var table = new Dictionary<uint, string>(count);
        for (var index = 0; index < count; ++index)
        {
            var key = UInt32();
            table[key] = ArchiveString();
        }
        return table;
    }

    /// <summary>An archive hash table of u32 to u32, in stored order.</summary>
    public Dictionary<uint, uint> ArchiveIdTable()
    {
        var count = Count(ArchiveHashCount(), 8);
        var table = new Dictionary<uint, uint>(count);
        for (var index = 0; index < count; ++index)
        {
            var key = UInt32();
            table[key] = UInt32();
        }
        return table;
    }

    /// <summary>Retail PString (AC1Legacy PStringBase::UnPack 0x4FD460): a u16 length (0xFFFF
    /// escapes to a u32 length), that many single-byte Windows-1252 characters, then alignment.</summary>
    public string PString()
    {
        int length = UInt16();
        if (length == 0xFFFF)
        {
            length = Int32();
        }
        var text = System.Text.Encoding.GetEncoding(1252).GetString(Take(length));
        Align4();
        return text;
    }

    /// <summary>A data id of a known type (Unpack_AsDataIDOfKnownType 0x6854F0): a u16 offset from
    /// <paramref name="typeBase"/>, or with bit 15 set, 14 high bits and a second u16.</summary>
    public uint KnownTypeId(uint typeBase)
    {
        uint head = UInt16();
        var offset = (head & 0x8000) != 0 ? ((head & 0x3FFF) << 16) | UInt16() : head;
        return typeBase + offset;
    }

    public void Skip(int count) => Take(count);

    /// <summary>Advance to the next multiple of four from the object's start.</summary>
    public void Align4() => Position = (Position + 3) & ~3;

    private ReadOnlySpan<byte> Take(int count)
    {
        if (count < 0 || count > Remaining)
        {
            throw new InvalidDataException(
                $"DAT object ends at {Data.Length} bytes; needed {count} more at {Position}");
        }
        var span = Data.Slice(Position, count);
        Position += count;
        return span;
    }
}
