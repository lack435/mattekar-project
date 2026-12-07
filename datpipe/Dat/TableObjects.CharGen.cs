namespace DatPipe.Dat;

// The character-generation table (0x0E000002), read through the Archive serializer:
// ACCharGenData_Serialize 0x5C46B0 with Skill_CG_Serialize 0x5BEA90, HairStyle_CG_Serialize 0x5BEB50,
// EyesStrip_CG_Serialize 0x5BEC00, FaceStrip_CG_Serialize 0x5BECA0, Position_Serialize 0x5AA7A0, and
// each ObjDesc through SB_AsPackObj 0x5BE510 (align to four, then ObjDesc_UnPack 0x5ACDA0 with
// Subpalette_UnPack 0x5AEB60, TextureMapChange_UnPack 0x5AE9D0 and AnimPartChange_UnPack 0x5AEAC0).
// The start-area, heritage, sex, template and style bodies are not in the client; their field order is
// fitted from the DAT bytes, where the whole record parses to its end. Their lists carry packed counts.

/// <summary>A palette swap of an ObjDesc: the palette, its first entry and entry count.</summary>
internal sealed record DatSubPalette(uint SubId, uint Offset, uint NumColors);

/// <summary>A surface texture an ObjDesc swaps on one part.</summary>
internal sealed record DatTextureMapChange(byte PartIndex, uint OldTexture, uint NewTexture);

/// <summary>A part an ObjDesc replaces with another GfxObj.</summary>
internal sealed record DatAnimPartChange(byte PartIndex, uint PartId);

/// <summary>An appearance change set (retail ObjDesc). No CharGen ObjDesc repeats a part or texture, so
/// retail's removal of a repeated change on load never applies.</summary>
internal sealed record DatObjDesc(uint PaletteId, IReadOnlyList<DatSubPalette> SubPalettes,
    IReadOnlyList<DatTextureMapChange> TextureChanges, IReadOnlyList<DatAnimPartChange> AnimPartChanges)
{
    private const byte PackedTag = 0x11;

    public static DatObjDesc Unpack(ref DatCursor cursor)
    {
        cursor.Align4();
        if (cursor.Byte() != PackedTag)
        {
            throw new InvalidDataException($"ObjDesc without its 0x11 tag at {cursor.Position - 1}");
        }
        var subPalettes = new DatSubPalette[cursor.Byte()];
        var textures = new DatTextureMapChange[cursor.Byte()];
        var parts = new DatAnimPartChange[cursor.Byte()];
        uint palette = 0;
        if (subPalettes.Length != 0)
        {
            palette = cursor.KnownTypeId(0x04000000);
            for (var index = 0; index < subPalettes.Length; ++index)
            {
                var id = cursor.KnownTypeId(0x04000000);
                var offset = cursor.Byte() * 8u;
                var colors = cursor.Byte();
                subPalettes[index] = new DatSubPalette(id, offset, (colors == 0 ? 256u : colors) * 8u);
            }
        }
        for (var index = 0; index < textures.Length; ++index)
        {
            textures[index] = new DatTextureMapChange(cursor.Byte(), cursor.KnownTypeId(0x05000000),
                cursor.KnownTypeId(0x05000000));
        }
        for (var index = 0; index < parts.Length; ++index)
        {
            parts[index] = new DatAnimPartChange(cursor.Byte(), cursor.KnownTypeId(0x01000000));
        }
        cursor.Align4();
        return new DatObjDesc(palette, subPalettes, textures, parts);
    }
}

/// <summary>A start position (retail Position): cell and frame.</summary>
internal sealed record DatPosition(uint ObjCellId, DatFrame Frame);

/// <summary>A start town and its arrival positions (retail ACCharGenStartArea).</summary>
internal sealed record DatStartArea(string Name, IReadOnlyList<DatPosition> Locations);

/// <summary>A skill a heritage starts with and what it costs (retail Skill_CG).</summary>
internal sealed record DatCharGenSkill(uint SkillNum, int NormalCost, int PrimaryCost);

/// <summary>A profession template (retail Template_CG): attributes and skills.</summary>
internal sealed record DatCharGenTemplate(string Name, uint IconImage, uint Title, uint Strength, uint Endurance,
    uint Coordination, uint Quickness, uint Focus, uint Self, IReadOnlyList<uint> NormalSkillsList,
    IReadOnlyList<uint> PrimarySkillsList);

/// <summary>A hair style (retail HairStyle_CG); <see cref="AlternateSetup"/> replaces the body setup.</summary>
internal sealed record DatHairStyle(uint IconImage, bool Bald, uint AlternateSetup, DatObjDesc ObjDesc);

/// <summary>An eye strip (retail EyesStrip_CG), with its look on a bald head.</summary>
internal sealed record DatEyeStrip(uint IconImage, uint IconImageBald, DatObjDesc ObjDesc, DatObjDesc ObjDescBald);

/// <summary>A nose or mouth strip (retail FaceStrip_CG).</summary>
internal sealed record DatFaceStrip(uint IconImage, DatObjDesc ObjDesc);

/// <summary>A starting clothing choice (retail Style_CG): its clothing table and weenie.</summary>
internal sealed record DatCharGenStyle(string Name, uint ClothingTable, uint WeenieDefault);

/// <summary>One gender of a heritage (retail Sex_CG): its body, tables and appearance choices.</summary>
internal sealed class DatCharGenSex
{
    public string Name { get; init; } = "";
    public uint Scale { get; init; }
    public uint SetupId { get; init; }
    public uint SoundTable { get; init; }
    public uint IconImage { get; init; }
    public uint BasePalette { get; init; }
    public uint SkinPalSet { get; init; }
    public uint PhysicsTable { get; init; }
    public uint MotionTable { get; init; }
    public uint CombatTable { get; init; }
    public DatObjDesc BaseObjDesc { get; init; } = null!;
    public IReadOnlyList<uint> HairColorList { get; init; } = Array.Empty<uint>();
    public IReadOnlyList<DatHairStyle> HairStyleList { get; init; } = Array.Empty<DatHairStyle>();
    public IReadOnlyList<uint> EyeColorList { get; init; } = Array.Empty<uint>();
    public IReadOnlyList<DatEyeStrip> EyeStripList { get; init; } = Array.Empty<DatEyeStrip>();
    public IReadOnlyList<DatFaceStrip> NoseStripList { get; init; } = Array.Empty<DatFaceStrip>();
    public IReadOnlyList<DatFaceStrip> MouthStripList { get; init; } = Array.Empty<DatFaceStrip>();
    public IReadOnlyList<DatCharGenStyle> HeadgearList { get; init; } = Array.Empty<DatCharGenStyle>();
    public IReadOnlyList<DatCharGenStyle> ShirtList { get; init; } = Array.Empty<DatCharGenStyle>();
    public IReadOnlyList<DatCharGenStyle> PantsList { get; init; } = Array.Empty<DatCharGenStyle>();
    public IReadOnlyList<DatCharGenStyle> FootwearList { get; init; } = Array.Empty<DatCharGenStyle>();
    public IReadOnlyList<uint> ClothingColorsList { get; init; } = Array.Empty<uint>();
}

/// <summary>A heritage (retail HeritageGroup_CG): credits, start areas, skills, templates and genders.</summary>
internal sealed class DatHeritageGroup
{
    public string Name { get; init; } = "";
    public uint IconImage { get; init; }
    public uint SetupId { get; init; }
    public uint EnvironmentSetupId { get; init; }
    public uint AttributeCredits { get; init; }
    public uint SkillCredits { get; init; }
    public IReadOnlyList<int> PrimaryStartAreas { get; init; } = Array.Empty<int>();
    public IReadOnlyList<int> SecondaryStartAreas { get; init; } = Array.Empty<int>();
    public IReadOnlyList<DatCharGenSkill> Skills { get; init; } = Array.Empty<DatCharGenSkill>();
    public IReadOnlyList<DatCharGenTemplate> Templates { get; init; } = Array.Empty<DatCharGenTemplate>();

    /// <summary>Keyed by gender, in file order.</summary>
    public IReadOnlyDictionary<int, DatCharGenSex> Genders { get; init; } = new Dictionary<int, DatCharGenSex>();
}

/// <summary>The character-generation table (0x0E000002, retail ACCharGenData).</summary>
internal sealed class DatCharGen : IDatObject<DatCharGen>
{
    public const uint FileId = 0x0E000002;

    private DatCharGen(uint id, IReadOnlyList<DatStartArea> starterAreas,
        IReadOnlyDictionary<uint, DatHeritageGroup> heritageGroups)
    {
        Id = id;
        StarterAreas = starterAreas;
        HeritageGroups = heritageGroups;
    }

    public uint Id { get; }
    public IReadOnlyList<DatStartArea> StarterAreas { get; }

    /// <summary>Keyed by heritage, in file order.</summary>
    public IReadOnlyDictionary<uint, DatHeritageGroup> HeritageGroups { get; }

    public static DatCharGen Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id (DBObj_Serialize)
        cursor.UInt32(); // the data id ACCharGenData_Serialize reads next, the same id again
        var areas = List(ref cursor, 2, static (ref DatCursor c) =>
            new DatStartArea(c.ArchiveString(), List(ref c, 32, static (ref DatCursor p) =>
                new DatPosition(p.UInt32(), DatFrame.Unpack(ref p)))));
        var heritages = new Dictionary<uint, DatHeritageGroup>();
        for (int entry = 0, count = cursor.HashTableCount(24); entry < count; ++entry)
        {
            var key = cursor.UInt32();
            DatTables.Add(heritages, key, Heritage(ref cursor));
        }
        return new DatCharGen(id, areas, heritages);
    }

    private delegate ItemType Reader<ItemType>(ref DatCursor cursor);

    private static ItemType[] List<ItemType>(ref DatCursor cursor, int minimumBytesEach, Reader<ItemType> read)
    {
        var items = new ItemType[cursor.Count(cursor.PackedUInt32(), minimumBytesEach)];
        for (var index = 0; index < items.Length; ++index)
        {
            items[index] = read(ref cursor);
        }
        return items;
    }

    private static uint[] Words(ref DatCursor cursor) =>
        List(ref cursor, 4, static (ref DatCursor c) => c.UInt32());

    private static DatHeritageGroup Heritage(ref DatCursor cursor)
    {
        var name = cursor.ArchiveString();
        var icon = cursor.UInt32();
        var setup = cursor.UInt32();
        var environment = cursor.UInt32();
        var attributeCredits = cursor.UInt32();
        var skillCredits = cursor.UInt32();
        var primary = List(ref cursor, 4, static (ref DatCursor c) => c.Int32());
        var secondary = List(ref cursor, 4, static (ref DatCursor c) => c.Int32());
        var skills = List(ref cursor, 12, static (ref DatCursor c) =>
            new DatCharGenSkill(c.UInt32(), c.Int32(), c.Int32()));
        var templates = List(ref cursor, 35, static (ref DatCursor c) =>
            new DatCharGenTemplate(c.ArchiveString(), c.UInt32(), c.UInt32(), c.UInt32(), c.UInt32(), c.UInt32(),
                c.UInt32(), c.UInt32(), c.UInt32(), Words(ref c), Words(ref c)));
        var genders = new Dictionary<int, DatCharGenSex>();
        for (int entry = 0, count = cursor.HashTableCount(48); entry < count; ++entry)
        {
            var key = cursor.Int32();
            DatTables.Add(genders, key, Sex(ref cursor));
        }
        return new DatHeritageGroup
        {
            Name = name, IconImage = icon, SetupId = setup, EnvironmentSetupId = environment,
            AttributeCredits = attributeCredits, SkillCredits = skillCredits, PrimaryStartAreas = primary,
            SecondaryStartAreas = secondary, Skills = skills, Templates = templates, Genders = genders,
        };
    }

    private static DatCharGenSex Sex(ref DatCursor cursor)
    {
        static DatCharGenStyle Style(ref DatCursor c) => new(c.ArchiveString(), c.UInt32(), c.UInt32());
        static DatFaceStrip Face(ref DatCursor c) => new(c.UInt32(), DatObjDesc.Unpack(ref c));
        return new DatCharGenSex
        {
            Name = cursor.ArchiveString(), Scale = cursor.UInt32(), SetupId = cursor.UInt32(),
            SoundTable = cursor.UInt32(), IconImage = cursor.UInt32(), BasePalette = cursor.UInt32(),
            SkinPalSet = cursor.UInt32(), PhysicsTable = cursor.UInt32(), MotionTable = cursor.UInt32(),
            CombatTable = cursor.UInt32(), BaseObjDesc = DatObjDesc.Unpack(ref cursor),
            HairColorList = Words(ref cursor),
            HairStyleList = List(ref cursor, 13, static (ref DatCursor c) =>
                new DatHairStyle(c.UInt32(), c.Byte() != 0, c.UInt32(), DatObjDesc.Unpack(ref c))),
            EyeColorList = Words(ref cursor),
            EyeStripList = List(ref cursor, 16, static (ref DatCursor c) =>
                new DatEyeStrip(c.UInt32(), c.UInt32(), DatObjDesc.Unpack(ref c), DatObjDesc.Unpack(ref c))),
            NoseStripList = List(ref cursor, 8, Face),
            MouthStripList = List(ref cursor, 8, Face),
            HeadgearList = List(ref cursor, 9, Style),
            ShirtList = List(ref cursor, 9, Style),
            PantsList = List(ref cursor, 9, Style),
            FootwearList = List(ref cursor, 9, Style),
            ClothingColorsList = Words(ref cursor),
        };
    }
}
