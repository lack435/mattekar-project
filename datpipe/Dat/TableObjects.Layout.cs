using System.Numerics;

namespace DatPipe.Dat;

// The UI layouts (0x21, client_local_English.dat) and the master property table (0x39000001) that types
// their properties, read through the Archive serializer: LayoutDesc_Serialize 0x69B370,
// PropertyCollection_Serialize 0x682420, BaseProperty_Serialize 0x42A330 (a property name, then a value
// typed by that name's BasePropertyDesc), the value serializers (BoolPropertyValue 0x423CE0,
// FloatPropertyValue 0x424900, StringPropertyValue 0x427F40, ArrayPropertyValue 0x4282C0 with
// SmartArray<BaseProperty> 0x4282D0, Bitfield64PropertyValue 0x423AD0, TriStatePropertyValue 0x427120),
// StringInfo_Serialize 0x42E0D0, EnumMapper_Serialize 0x41C110, BasePropertyDesc_Serialize 0x42A600 and
// AvailableProperty_Serialize 0x68B220. The master property table's top level, the ElementDesc, StateDesc
// and MediaDesc bodies and the struct value are not in the client; they are fitted from the DAT bytes,
// where every layout and the master property table parse to their exact ends.

/// <summary>A property's value type (retail BasePropertyType).</summary>
internal enum DatPropertyType : uint
{
    Invalid, Bool, Integer, LongInteger, Float, Vector, Color, String, StringInfo, Enum, DataFile, Waveform,
    InstanceId, Position, TimeStamp, Bitfield32, Bitfield64, Array, Struct, StringToken, PropertyName, TriState,
}

/// <summary>A localized string reference (retail StringInfo): a string table and string id, or with
/// <see cref="Override"/> 1 a literal; <see cref="Token"/> and its English and comment texts are present
/// only when the record carries them.</summary>
internal sealed record DatStringInfo(byte Override, string? Literal, uint StringId, uint TableId, string? Token,
    string? English, string? Comment)
{
    public static DatStringInfo Unpack(ref DatCursor cursor)
    {
        var overrideKind = cursor.Byte();
        string? literal = null;
        uint stringId = 0, tableId = 0;
        if (overrideKind == 1)
        {
            literal = cursor.ArchiveWideString();
        }
        else
        {
            stringId = cursor.UInt32();
            tableId = cursor.UInt32();
        }
        string? token = null, english = null, comment = null;
        var hasToken = cursor.Byte();
        if (hasToken > 1)
        {
            throw new InvalidDataException($"string info token flag {hasToken} at {cursor.Position - 1}");
        }
        if (hasToken == 1)
        {
            token = cursor.ArchiveString();
            english = cursor.ArchiveString();
            comment = cursor.ArchiveString();
        }
        // The variables table holds typed StringInfoData; no DAT string carries one.
        if (cursor.HashTableCount(1) != 0)
        {
            throw new InvalidDataException($"string info variables at {cursor.Position}; no DAT has them");
        }
        return new DatStringInfo(overrideKind, literal, stringId, tableId, token, english, comment);
    }
}

/// <summary>A typed property value (retail BaseProperty). <see cref="Value"/> holds the word of a bool,
/// integer (as stored bits), enum, data file, colour or tri-state value.</summary>
internal sealed class DatProperty
{
    private static readonly IReadOnlyDictionary<uint, DatProperty> NoProperties = new Dictionary<uint, DatProperty>();

    public uint Name { get; private init; }
    public DatPropertyType Type { get; private init; }
    public uint Value { get; private init; }
    public ulong LongValue { get; private init; }
    public float FloatValue { get; private init; }
    public Vector3 VectorValue { get; private init; }
    public string? StringValue { get; private init; }
    public DatStringInfo? StringInfo { get; private init; }
    public IReadOnlyList<DatProperty> ArrayValue { get; private init; } = Array.Empty<DatProperty>();
    public IReadOnlyDictionary<uint, DatProperty> StructValue { get; private init; } = NoProperties;

    /// <summary>A property: its u32 name, then its value as the master property table types that name.</summary>
    public static DatProperty Unpack(ref DatCursor cursor, DatMasterProperty master)
    {
        var name = cursor.UInt32();
        var type = master.TypeOf(name) ?? throw new InvalidDataException(
            $"property 0x{name:X8} at {cursor.Position - 4} is not in the master property table");
        return UnpackValue(ref cursor, master, name, type);
    }

    /// <summary>A property collection (PropertyCollection_Serialize 0x682420): key/property pairs.</summary>
    public static IReadOnlyDictionary<uint, DatProperty> UnpackCollection(ref DatCursor cursor, DatMasterProperty master)
    {
        var count = cursor.HashTableCount(8);
        if (count == 0)
        {
            return NoProperties;
        }
        var properties = new Dictionary<uint, DatProperty>(count);
        for (var entry = 0; entry < count; ++entry)
        {
            var key = cursor.UInt32();
            DatTables.Add(properties, key, Unpack(ref cursor, master));
        }
        return properties;
    }

    internal static DatProperty UnpackValue(ref DatCursor cursor, DatMasterProperty master, uint name,
        DatPropertyType type)
    {
        switch (type)
        {
            case DatPropertyType.Bool:
            case DatPropertyType.TriState:
                return new DatProperty { Name = name, Type = type, Value = cursor.Byte() };
            case DatPropertyType.Integer:
            case DatPropertyType.Enum:
            case DatPropertyType.DataFile:
            case DatPropertyType.Color:
                return new DatProperty { Name = name, Type = type, Value = cursor.UInt32() };
            case DatPropertyType.Float:
                return new DatProperty { Name = name, Type = type, FloatValue = cursor.Single() };
            case DatPropertyType.Vector:
                return new DatProperty { Name = name, Type = type, VectorValue = cursor.Vector3() };
            case DatPropertyType.Bitfield64:
                return new DatProperty { Name = name, Type = type, LongValue = cursor.UInt32() | (ulong)cursor.UInt32() << 32 };
            case DatPropertyType.String:
                return new DatProperty { Name = name, Type = type, StringValue = cursor.ArchiveString() };
            case DatPropertyType.StringInfo:
                return new DatProperty { Name = name, Type = type, StringInfo = DatStringInfo.Unpack(ref cursor) };
            case DatPropertyType.Array:
            {
                var items = new DatProperty[cursor.Count(cursor.UInt32(), 4)];
                for (var index = 0; index < items.Length; ++index)
                {
                    items[index] = Unpack(ref cursor, master);
                }
                return new DatProperty { Name = name, Type = type, ArrayValue = items };
            }
            case DatPropertyType.Struct:
                return new DatProperty { Name = name, Type = type, StructValue = UnpackCollection(ref cursor, master) };
            default:
                // The remaining types have no layout here; no layout or default value uses them.
                throw new InvalidDataException($"property 0x{name:X8} has type {type}, which no DAT stores");
        }
    }
}

/// <summary>A property's description (retail BasePropertyDesc): its type, group and limits.</summary>
internal sealed class DatPropertyDesc
{
    public uint Name { get; init; }
    public DatPropertyType Type { get; init; }
    public uint Group { get; init; }
    public uint Provider { get; init; }
    public uint Data { get; init; }
    public uint PatchFlags { get; init; }
    public DatProperty? DefaultValue { get; init; }
    public DatProperty? MinValue { get; init; }
    public DatProperty? MaxValue { get; init; }
    public float PredictionTimeout { get; init; }
    public byte InheritanceType { get; init; }
    public byte DatFileType { get; init; }
    public byte PropagationType { get; init; }
    public byte CachingType { get; init; }

    /// <summary>Required, ReadOnly, NoCheckpoint, Recorded, DoNotReplay, AbsoluteTimeStamp, Groupable and
    /// PropagateToChildren, in file order.</summary>
    public IReadOnlyList<bool> Flags { get; init; } = Array.Empty<bool>();

    /// <summary>The property names this one may hold (an array's or struct's members).</summary>
    public IReadOnlyList<uint> AvailableProperties { get; init; } = Array.Empty<uint>();
}

/// <summary>The master property table (0x39000001): every property name and its description.</summary>
internal sealed class DatMasterProperty : IDatObject<DatMasterProperty>
{
    public const uint FileId = 0x39000001;

    private DatMasterProperty(uint id, IReadOnlyDictionary<uint, string> names,
        IReadOnlyDictionary<uint, DatPropertyDesc> properties)
    {
        Id = id;
        PropertyNames = names;
        Properties = properties;
    }

    public uint Id { get; }

    /// <summary>Property name by id (the table's own EnumMapper), in file order.</summary>
    public IReadOnlyDictionary<uint, string> PropertyNames { get; }

    /// <summary>Property descriptions by id, in file order.</summary>
    public IReadOnlyDictionary<uint, DatPropertyDesc> Properties { get; }

    /// <summary>The value type of property <paramref name="name"/>, or null for an unknown name.</summary>
    public DatPropertyType? TypeOf(uint name) => Properties.TryGetValue(name, out var desc) ? desc.Type : null;

    public static DatMasterProperty Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        // The embedded EnumMapper (EnumMapper_Serialize 0x41C110): its own DBObj id, its base mapper and
        // id/name pairs.
        cursor.UInt32();
        cursor.UInt32();
        var names = new Dictionary<uint, string>();
        for (int entry = 0, count = cursor.HashTableCount(5); entry < count; ++entry)
        {
            var key = cursor.UInt32();
            DatTables.Add(names, key, cursor.ArchiveString());
        }
        var properties = new Dictionary<uint, DatPropertyDesc>();
        var master = new DatMasterProperty(id, names, properties);
        for (int entry = 0, count = cursor.HashTableCount(48); entry < count; ++entry)
        {
            var key = cursor.UInt32();
            DatTables.Add(properties, key, UnpackDesc(ref cursor, master));
        }
        return master;
    }

    private static DatPropertyDesc UnpackDesc(ref DatCursor cursor, DatMasterProperty master)
    {
        var name = cursor.UInt32();
        var type = (DatPropertyType)cursor.UInt32();
        var group = cursor.UInt32();
        var provider = cursor.UInt32();
        var data = cursor.UInt32();
        var patchFlags = cursor.UInt32();
        // Default, minimum and maximum: a bool, then the value when set.
        DatProperty? Optional(ref DatCursor c) =>
            c.Byte() != 0 ? DatProperty.UnpackValue(ref c, master, name, type) : null;
        var defaultValue = Optional(ref cursor);
        var minValue = Optional(ref cursor);
        var maxValue = Optional(ref cursor);
        var timeout = cursor.Single();
        var inheritance = cursor.Byte();
        var datFileType = cursor.Byte();
        var propagation = cursor.Byte();
        var caching = cursor.Byte();
        var flags = new bool[8];
        for (var index = 0; index < flags.Length; ++index)
        {
            flags[index] = cursor.Byte() != 0;
        }
        // AvailablePropertySet: key/AvailableProperty pairs, each AvailableProperty its u32 name.
        var available = new uint[cursor.HashTableCount(8)];
        for (var index = 0; index < available.Length; ++index)
        {
            cursor.UInt32(); // key
            available[index] = cursor.UInt32();
        }
        return new DatPropertyDesc
        {
            Name = name, Type = type, Group = group, Provider = provider, Data = data, PatchFlags = patchFlags,
            DefaultValue = defaultValue, MinValue = minValue, MaxValue = maxValue, PredictionTimeout = timeout,
            InheritanceType = inheritance, DatFileType = datFileType, PropagationType = propagation,
            CachingType = caching, Flags = flags, AvailableProperties = available,
        };
    }
}

/// <summary>A UI media item's kind (the MD_Data_* classes).</summary>
internal enum DatMediaType : uint
{
    Undef, Movie, Alpha, Animation, Cursor, Image, Jump, Message, Pause, Sound, State, Fade,
}

/// <summary>One media item of a UI state (retail MediaDesc and its MD_Data_* kinds). Each kind sets only
/// its own fields: File (alpha, cursor, image, sound), DrawMode (image, animation), FileName and
/// StretchToFullScreen (movie), Duration and Frames (animation; Duration also fade), JumpItemIndex
/// (jump), MessageId (message), Probability (jump, message, state), MinDuration and MaxDuration (pause),
/// XHotspot and YHotspot (cursor), SoundType (sound), StateId (state), StartAlpha and EndAlpha (fade).</summary>
internal sealed class DatMedia
{
    public DatMediaType Type { get; private init; }
    public uint File { get; private init; }
    public uint DrawMode { get; private init; }
    public string? FileName { get; private init; }
    public bool StretchToFullScreen { get; private init; }
    public float Duration { get; private init; }
    public IReadOnlyList<uint> Frames { get; private init; } = Array.Empty<uint>();
    public uint JumpItemIndex { get; private init; }
    public uint MessageId { get; private init; }
    public float Probability { get; private init; }
    public float MinDuration { get; private init; }
    public float MaxDuration { get; private init; }
    public uint XHotspot { get; private init; }
    public uint YHotspot { get; private init; }
    public uint SoundType { get; private init; }
    public uint StateId { get; private init; }
    public float StartAlpha { get; private init; }
    public float EndAlpha { get; private init; }

    /// <summary>The kind (written by the type-allocating resolver), the kind again (MediaDesc's own
    /// field), then the kind's fields.</summary>
    public static DatMedia Unpack(ref DatCursor cursor)
    {
        var allocated = cursor.UInt32();
        var type = cursor.UInt32();
        if (allocated != type)
        {
            throw new InvalidDataException($"media kind {allocated} then {type} at {cursor.Position - 4}");
        }
        switch ((DatMediaType)type)
        {
            case DatMediaType.Movie:
                return new DatMedia { Type = DatMediaType.Movie, FileName = cursor.ArchiveString(), StretchToFullScreen = cursor.Byte() != 0 };
            case DatMediaType.Alpha:
                return new DatMedia { Type = DatMediaType.Alpha, File = cursor.UInt32() };
            case DatMediaType.Animation:
            {
                var duration = cursor.Single();
                var drawMode = cursor.UInt32();
                var frames = new uint[cursor.Count(cursor.UInt32(), 4)];
                for (var index = 0; index < frames.Length; ++index)
                {
                    frames[index] = cursor.UInt32();
                }
                return new DatMedia { Type = DatMediaType.Animation, Duration = duration, DrawMode = drawMode, Frames = frames };
            }
            case DatMediaType.Cursor:
                return new DatMedia { Type = DatMediaType.Cursor, File = cursor.UInt32(), XHotspot = cursor.UInt32(), YHotspot = cursor.UInt32() };
            case DatMediaType.Image:
                return new DatMedia { Type = DatMediaType.Image, File = cursor.UInt32(), DrawMode = cursor.UInt32() };
            case DatMediaType.Jump:
                return new DatMedia { Type = DatMediaType.Jump, JumpItemIndex = cursor.UInt32(), Probability = cursor.Single() };
            case DatMediaType.Message:
                return new DatMedia { Type = DatMediaType.Message, MessageId = cursor.UInt32(), Probability = cursor.Single() };
            case DatMediaType.Pause:
                return new DatMedia { Type = DatMediaType.Pause, MinDuration = cursor.Single(), MaxDuration = cursor.Single() };
            case DatMediaType.Sound:
                return new DatMedia { Type = DatMediaType.Sound, File = cursor.UInt32(), SoundType = cursor.UInt32() };
            case DatMediaType.State:
                return new DatMedia { Type = DatMediaType.State, StateId = cursor.UInt32(), Probability = cursor.Single() };
            case DatMediaType.Fade:
                return new DatMedia { Type = DatMediaType.Fade, StartAlpha = cursor.Single(), EndAlpha = cursor.Single(), Duration = cursor.Single() };
            default:
                throw new InvalidDataException($"media kind {type} at {cursor.Position - 4}");
        }
    }
}

/// <summary>One state of a UI element (retail StateDesc): its properties and media.</summary>
internal class DatStateDesc
{
    public uint StateId { get; private set; }
    public bool PassToChildren { get; private set; }

    /// <summary>Which placement values the element sets: bit 1 x, 2 y, 3 width, 4 height, 5 z level.</summary>
    public uint IncorporationFlags { get; private set; }
    public IReadOnlyDictionary<uint, DatProperty> Properties { get; private set; } = new Dictionary<uint, DatProperty>();
    public IReadOnlyList<DatMedia> Media { get; private set; } = Array.Empty<DatMedia>();

    public static DatStateDesc Unpack(ref DatCursor cursor, DatMasterProperty master)
    {
        var state = new DatStateDesc();
        state.UnpackState(ref cursor, master);
        return state;
    }

    protected void UnpackState(ref DatCursor cursor, DatMasterProperty master)
    {
        StateId = cursor.UInt32();
        PassToChildren = cursor.Byte() != 0;
        IncorporationFlags = cursor.UInt32();
        Properties = DatProperty.UnpackCollection(ref cursor, master);
        var media = new DatMedia[cursor.Count(cursor.PackedUInt32(), 8)];
        for (var index = 0; index < media.Length; ++index)
        {
            media[index] = DatMedia.Unpack(ref cursor);
        }
        Media = media;
    }
}

/// <summary>A UI element (retail ElementDesc): its own state, placement, named states and children.
/// Placement values the incorporation flags leave out read 0.</summary>
internal sealed class DatElementDesc : DatStateDesc
{
    private const uint HasX = 0x02;
    private const uint HasY = 0x04;
    private const uint HasWidth = 0x08;
    private const uint HasHeight = 0x10;
    private const uint HasZLevel = 0x20;

    private DatElementDesc()
    {
    }

    public uint ReadOrder { get; private set; }
    public uint ElementId { get; private set; }
    public uint Type { get; private set; }
    public uint BaseElement { get; private set; }
    public uint BaseLayout { get; private set; }
    public uint DefaultState { get; private set; }
    public uint X { get; private set; }
    public uint Y { get; private set; }
    public uint Width { get; private set; }
    public uint Height { get; private set; }
    public uint ZLevel { get; private set; }
    public uint LeftEdge { get; private set; }
    public uint TopEdge { get; private set; }
    public uint RightEdge { get; private set; }
    public uint BottomEdge { get; private set; }
    public IReadOnlyDictionary<uint, DatStateDesc> States { get; private set; } = new Dictionary<uint, DatStateDesc>();
    public IReadOnlyDictionary<uint, DatElementDesc> Children { get; private set; } = new Dictionary<uint, DatElementDesc>();

    public static DatElementDesc Unpack(ref DatCursor cursor, DatMasterProperty master, int depth)
    {
        if (depth > 64)
        {
            throw new InvalidDataException($"UI elements nest deeper than any layout at {cursor.Position}");
        }
        var element = new DatElementDesc();
        element.UnpackState(ref cursor, master);
        element.ReadOrder = cursor.UInt32();
        element.ElementId = cursor.UInt32();
        element.Type = cursor.UInt32();
        element.BaseElement = cursor.UInt32();
        element.BaseLayout = cursor.UInt32();
        element.DefaultState = cursor.UInt32();
        var flags = element.IncorporationFlags;
        element.X = (flags & HasX) != 0 ? cursor.UInt32() : 0;
        element.Y = (flags & HasY) != 0 ? cursor.UInt32() : 0;
        element.Width = (flags & HasWidth) != 0 ? cursor.UInt32() : 0;
        element.Height = (flags & HasHeight) != 0 ? cursor.UInt32() : 0;
        element.ZLevel = (flags & HasZLevel) != 0 ? cursor.UInt32() : 0;
        element.LeftEdge = cursor.UInt32();
        element.TopEdge = cursor.UInt32();
        element.RightEdge = cursor.UInt32();
        element.BottomEdge = cursor.UInt32();
        var states = new Dictionary<uint, DatStateDesc>();
        for (int entry = 0, count = cursor.HashTableCount(16); entry < count; ++entry)
        {
            var key = cursor.UInt32();
            DatTables.Add(states, key, DatStateDesc.Unpack(ref cursor, master));
        }
        element.States = states;
        var children = new Dictionary<uint, DatElementDesc>();
        for (int entry = 0, count = cursor.HashTableCount(48); entry < count; ++entry)
        {
            var key = cursor.UInt32();
            DatTables.Add(children, key, Unpack(ref cursor, master, depth + 1));
        }
        element.Children = children;
        return element;
    }
}

/// <summary>A UI layout (0x21, retail LayoutDesc): its display size and top-level elements.</summary>
internal sealed class DatLayout : IDatObject<DatLayout>
{
    private DatLayout(uint id, int displayWidth, int displayHeight, IReadOnlyDictionary<uint, DatElementDesc> elements)
    {
        Id = id;
        DisplayWidth = displayWidth;
        DisplayHeight = displayHeight;
        Elements = elements;
    }

    public uint Id { get; }
    public int DisplayWidth { get; }
    public int DisplayHeight { get; }

    /// <summary>Top-level elements by key, in file order.</summary>
    public IReadOnlyDictionary<uint, DatElementDesc> Elements { get; }

    /// <summary>Properties are typed by client_portal.dat's master property table.</summary>
    public static DatLayout Unpack(uint id, ref DatCursor cursor) =>
        Unpack(id, ref cursor, Dats.Portal.Get<DatMasterProperty>(DatMasterProperty.FileId));

    public static DatLayout Unpack(uint id, ref DatCursor cursor, DatMasterProperty master)
    {
        cursor.UInt32(); // object id
        var width = cursor.Int32();
        var height = cursor.Int32();
        var elements = new Dictionary<uint, DatElementDesc>();
        for (int entry = 0, count = cursor.HashTableCount(48); entry < count; ++entry)
        {
            var key = cursor.UInt32();
            DatTables.Add(elements, key, DatElementDesc.Unpack(ref cursor, master, depth: 0));
        }
        return new DatLayout(id, width, height, elements);
    }
}
