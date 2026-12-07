namespace DatPipe.Dat;

// The audio and string family (issue #3982), read from the retail layouts: DBWave_UnPack 0x5527B0,
// CSoundTable_UnPack 0x5528F0 with SoundTableData_UnPack 0x552F90, StringTable_Serialize 0x430B60 with
// StringTableString_Serialize 0x430620, EnumMapper_Serialize 0x41C110 and EnumIDMap_Serialize 0x416890.
// The last three use the archive serializer: hash tables are a u8 bucket-prime index, a compressed
// count and key/value pairs; strings carry a compressed length; nothing is aligned (checked against
// the DAT bytes, where every record parses to its exact end).

/// <summary>A 0x0A wave: the WAVEFORMATEX header bytes and the sample data bytes, as stored.</summary>
internal sealed class DatWave : IDatObject<DatWave>
{
    private DatWave(uint id, byte[] header, byte[] data)
    {
        Id = id;
        Header = header;
        Data = data;
    }

    public uint Id { get; }
    public byte[] Header { get; }
    public byte[] Data { get; }

    /// <summary>Write the wave as a canonical RIFF/WAVE file: the first 16 bytes of the stored
    /// WAVEFORMATEX as the fmt chunk, then the sample data.</summary>
    public void WriteRiff(Stream stream)
    {
        if (Header.Length < 16)
        {
            throw new InvalidDataException($"wave 0x{Id:X8} has a {Header.Length}-byte format header");
        }
        using var writer = new BinaryWriter(stream, System.Text.Encoding.ASCII, leaveOpen: true);
        writer.Write("RIFF"u8);
        writer.Write(checked(36 + Data.Length));
        writer.Write("WAVEfmt "u8);
        writer.Write(16);
        writer.Write(Header, 0, 16);
        writer.Write("data"u8);
        writer.Write(Data.Length);
        writer.Write(Data);
    }

    public static DatWave Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var formatSize = cursor.Int32();
        var dataSize = cursor.Int32();
        var header = cursor.Bytes(cursor.Count(formatSize, 1));
        var data = cursor.Bytes(cursor.Count(dataSize, 1));
        return new DatWave(id, header, data);
    }
}

/// <summary>One weighted sound of a sound set (retail SoundData).</summary>
internal sealed record DatSoundEntry(uint SoundId, float Priority, float Probability, float Volume);

/// <summary>A sound table node: its key (the sound type below the root), its sounds and its child nodes
/// (retail SoundTableData, recursive).</summary>
internal sealed class DatSoundSet
{
    private DatSoundSet(uint key, DatSoundEntry[] entries, Dictionary<uint, DatSoundSet> children)
    {
        Key = key;
        Entries = entries;
        Children = children;
    }

    public uint Key { get; }
    public IReadOnlyList<DatSoundEntry> Entries { get; }
    public IReadOnlyDictionary<uint, DatSoundSet> Children { get; }

    public static DatSoundSet Unpack(ref DatCursor cursor, int depth = 0)
    {
        if (depth > 16)
        {
            throw new InvalidDataException("sound table nests deeper than any valid table");
        }
        var key = cursor.UInt32();
        var entries = new DatSoundEntry[cursor.Count(cursor.Int32(), 16)];
        for (var index = 0; index < entries.Length; ++index)
        {
            entries[index] = new DatSoundEntry(cursor.UInt32(), cursor.Single(), cursor.Single(), cursor.Single());
        }
        var childCount = cursor.Count(cursor.Int32(), 12);
        var children = new Dictionary<uint, DatSoundSet>(childCount);
        for (var index = 0; index < childCount; ++index)
        {
            var child = Unpack(ref cursor, depth + 1);
            children[child.Key] = child;
        }
        return new DatSoundSet(key, entries, children);
    }
}

/// <summary>A 0x20 sound table (retail CSoundTable): sound type to its weighted sounds.</summary>
internal sealed class DatSoundTable : IDatObject<DatSoundTable>
{
    private DatSoundTable(uint id, DatSoundSet root)
    {
        Id = id;
        Root = root;
    }

    public uint Id { get; }

    /// <summary>The root node; its key is the table's header word.</summary>
    public DatSoundSet Root { get; }

    /// <summary>The sound sets by sound type: the root's children.</summary>
    public IReadOnlyDictionary<uint, DatSoundSet> Data => Root.Children;

    public static DatSoundTable Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var root = DatSoundSet.Unpack(ref cursor);
        cursor.Align4();
        return new DatSoundTable(id, root);
    }
}

/// <summary>One string of a string table: literal pieces interleaved with variables (retail
/// StringTableString). Table is a redirect to another table, or 0.</summary>
internal sealed class DatStringTableEntry
{
    private DatStringTableEntry(uint id, uint table, string[] strings, uint[] variables, string[] varNames)
    {
        Id = id;
        Table = table;
        Strings = strings;
        Variables = variables;
        VarNames = varNames;
    }

    public uint Id { get; }
    public uint Table { get; }
    public IReadOnlyList<string> Strings { get; }
    public IReadOnlyList<uint> Variables { get; }

    /// <summary>The variables' names; empty when the record does not store them.</summary>
    public IReadOnlyList<string> VarNames { get; }

    public static DatStringTableEntry Unpack(uint id, ref DatCursor cursor)
    {
        var table = cursor.UInt32();
        var strings = new string[cursor.Count(cursor.Int32(), 1)];
        for (var index = 0; index < strings.Length; ++index)
        {
            strings[index] = cursor.ArchiveWideString();
        }
        var variables = new uint[cursor.Count(cursor.Int32(), 4)];
        for (var index = 0; index < variables.Length; ++index)
        {
            variables[index] = cursor.UInt32();
        }
        var names = Array.Empty<string>();
        var hasNames = cursor.Byte();
        if (hasNames > 1)
        {
            throw new InvalidDataException($"string table bool holds {hasNames}");
        }
        if (hasNames == 1)
        {
            names = new string[cursor.Count(cursor.Int32(), 1)];
            for (var index = 0; index < names.Length; ++index)
            {
                names[index] = cursor.ArchiveWideString();
            }
        }
        return new DatStringTableEntry(id, table, strings, variables, names);
    }
}

/// <summary>A 0x23 string table in client_local_English.dat (retail StringTable); the language DAT holds no
/// other string-table type.</summary>
internal sealed class DatStringTable : IDatObject<DatStringTable>
{
    private DatStringTable(uint id, uint version, DatStringTableEntry[] entries)
    {
        Id = id;
        Version = version;
        StringTableData = entries;
    }

    public uint Id { get; }
    public uint Version { get; }

    /// <summary>The strings in stored (bucket) order.</summary>
    public IReadOnlyList<DatStringTableEntry> StringTableData { get; }

    public static DatStringTable Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var version = cursor.UInt32();
        var count = cursor.ArchiveHashCount();
        var entries = new DatStringTableEntry[cursor.Count(count, 12)];
        for (var index = 0; index < entries.Length; ++index)
        {
            entries[index] = DatStringTableEntry.Unpack(cursor.UInt32(), ref cursor);
        }
        return new DatStringTable(id, version, entries);
    }
}

/// <summary>A 0x22 enum mapper: enum value to name, and the map it extends (retail EnumMapper).</summary>
internal sealed class DatEnumMapper : IDatObject<DatEnumMapper>
{
    private DatEnumMapper(uint id, uint baseMap, Dictionary<uint, string> names)
    {
        Id = id;
        BaseEnumMap = baseMap;
        IdToStringMap = names;
    }

    public uint Id { get; }
    public uint BaseEnumMap { get; }

    /// <summary>Names by value, in stored order.</summary>
    public IReadOnlyDictionary<uint, string> IdToStringMap { get; }

    public static DatEnumMapper Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var baseMap = cursor.UInt32();
        return new DatEnumMapper(id, baseMap, cursor.ArchiveNameTable());
    }
}

/// <summary>A 0x25 data-id mapper (retail EnumIDMap): enum to id and name, client and internal halves.</summary>
internal sealed class DatDidMapper : IDatObject<DatDidMapper>
{
    private DatDidMapper(uint id)
    {
        Id = id;
    }

    public uint Id { get; }
    public IReadOnlyDictionary<uint, uint> ClientEnumToID { get; private set; } = null!;
    public IReadOnlyDictionary<uint, string> ClientEnumToName { get; private set; } = null!;
    public IReadOnlyDictionary<uint, uint> ServerEnumToID { get; private set; } = null!;
    public IReadOnlyDictionary<uint, string> ServerEnumToName { get; private set; } = null!;

    public static DatDidMapper Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        return new DatDidMapper(id)
        {
            ClientEnumToID = cursor.ArchiveIdTable(),
            ClientEnumToName = cursor.ArchiveNameTable(),
            ServerEnumToID = cursor.ArchiveIdTable(),
            ServerEnumToName = cursor.ArchiveNameTable(),
        };
    }
}
