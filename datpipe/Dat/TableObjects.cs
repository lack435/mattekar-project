namespace DatPipe.Dat;

// The table family (issue #3982, stage 5b): 0x10 clothing tables, the 0x0E skill, experience and spell
// tables, the CharGen table (TableObjects.CharGen.cs), and the UI layouts with the master property table
// they are typed by (TableObjects.Layout.cs). These records use two encodings:
//  - the legacy PackObj one: a PackableHashTable is a u32 whose low 16 bits count the entries and high
//    16 bits size the table (PackableHashTable UnPack, e.g. 0x5968F0), then key/value pairs; a legacy
//    PString aligns the cursor to four bytes after it;
//  - the Archive one (CharGen, layouts, the master property table): an IntrusiveHashTable is a u8
//    bucket-prime index and a packed count (the SerializeIntrusiveHashTable bodies, e.g. the one
//    LayoutDesc_Serialize 0x69B370 calls), archive strings carry a packed length, and nothing is
//    aligned except where an embedded PackObj asks for it.
// Retail's unpackers for the clothing, skill and experience tables are not in the client; their layouts
// are fitted from the DAT bytes: every record of each type parses to its exact end.

/// <summary>A surface texture a clothing piece swaps on its part (retail CloTextureEffect).</summary>
internal sealed record DatCloTextureEffect(uint OldTexture, uint NewTexture);

/// <summary>One part a clothing piece replaces on a setup (retail CloObjectEffect): the part index, its
/// new GfxObj and the texture swaps on it.</summary>
internal sealed record DatCloObjectEffect(uint Index, uint ModelId, IReadOnlyList<DatCloTextureEffect> CloTextureEffects);

/// <summary>A clothing table's parts for one setup (retail ClothingBase).</summary>
internal sealed record DatClothingBaseEffect(IReadOnlyList<DatCloObjectEffect> CloObjectEffects);

/// <summary>A palette range a sub-palette recolours: first entry and entry count.</summary>
internal sealed record DatCloSubPaletteRange(uint Offset, uint NumColors);

/// <summary>A palette set and the ranges it recolours.</summary>
internal sealed record DatCloSubPalette(IReadOnlyList<DatCloSubPaletteRange> Ranges, uint PaletteSet);

/// <summary>One palette template of a clothing table (retail CloPaletteTemplate): its icon and sub-palettes.</summary>
internal sealed record DatCloSubPalEffect(uint Icon, IReadOnlyList<DatCloSubPalette> CloSubPalettes);

/// <summary>A clothing table (0x10, retail ClothingTable): parts per setup and colours per palette
/// template, each in file order.</summary>
internal sealed class DatClothingTable : IDatObject<DatClothingTable>
{
    private DatClothingTable(uint id, IReadOnlyDictionary<uint, DatClothingBaseEffect> baseEffects,
        IReadOnlyDictionary<uint, DatCloSubPalEffect> subPalEffects)
    {
        Id = id;
        ClothingBaseEffects = baseEffects;
        ClothingSubPalEffects = subPalEffects;
    }

    public uint Id { get; }

    /// <summary>Keyed by setup (0x02).</summary>
    public IReadOnlyDictionary<uint, DatClothingBaseEffect> ClothingBaseEffects { get; }

    /// <summary>Keyed by palette template.</summary>
    public IReadOnlyDictionary<uint, DatCloSubPalEffect> ClothingSubPalEffects { get; }

    public static DatClothingTable Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var baseEffects = new Dictionary<uint, DatClothingBaseEffect>();
        for (int entry = 0, count = cursor.PackableTableCount(8); entry < count; ++entry)
        {
            var setup = cursor.UInt32();
            var objectEffects = new DatCloObjectEffect[cursor.Count(cursor.UInt32(), 12)];
            for (var index = 0; index < objectEffects.Length; ++index)
            {
                var part = cursor.UInt32();
                var model = cursor.UInt32();
                var textures = new DatCloTextureEffect[cursor.Count(cursor.UInt32(), 8)];
                for (var texture = 0; texture < textures.Length; ++texture)
                {
                    textures[texture] = new DatCloTextureEffect(cursor.UInt32(), cursor.UInt32());
                }
                objectEffects[index] = new DatCloObjectEffect(part, model, textures);
            }
            DatTables.Add(baseEffects, setup, new DatClothingBaseEffect(objectEffects));
        }
        var subPalEffects = new Dictionary<uint, DatCloSubPalEffect>();
        for (int entry = 0, count = cursor.PackableTableCount(12); entry < count; ++entry)
        {
            var template = cursor.UInt32();
            var icon = cursor.UInt32();
            var subPalettes = new DatCloSubPalette[cursor.Count(cursor.UInt32(), 8)];
            for (var index = 0; index < subPalettes.Length; ++index)
            {
                var ranges = new DatCloSubPaletteRange[cursor.Count(cursor.UInt32(), 8)];
                for (var range = 0; range < ranges.Length; ++range)
                {
                    ranges[range] = new DatCloSubPaletteRange(cursor.UInt32(), cursor.UInt32());
                }
                subPalettes[index] = new DatCloSubPalette(ranges, cursor.UInt32());
            }
            DatTables.Add(subPalEffects, template, new DatCloSubPalEffect(icon, subPalettes));
        }
        return new DatClothingTable(id, baseEffects, subPalEffects);
    }
}

/// <summary>A skill's base value formula (retail SkillFormula), kept as stored.</summary>
internal sealed record DatSkillFormula(uint W, uint X, uint Y, uint Z, uint Attr1, uint Attr2);

/// <summary>One skill (retail SkillBase).</summary>
internal sealed record DatSkillBase(string Description, string Name, uint IconId, int TrainedCost, int SpecializedCost,
    uint Category, uint ChargenUse, uint MinLevel, DatSkillFormula Formula, double UpperBound, double LowerBound,
    double LearnMod);

/// <summary>The skill table (0x0E000004, retail SkillTable): skills by id, in file order. Retired skills
/// are absent.</summary>
internal sealed class DatSkillTable : IDatObject<DatSkillTable>
{
    public const uint FileId = 0x0E000004;

    private DatSkillTable(uint id, IReadOnlyDictionary<uint, DatSkillBase> skills)
    {
        Id = id;
        Skills = skills;
    }

    public uint Id { get; }
    public IReadOnlyDictionary<uint, DatSkillBase> Skills { get; }

    public static DatSkillTable Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var skills = new Dictionary<uint, DatSkillBase>();
        for (int entry = 0, count = cursor.PackableTableCount(80); entry < count; ++entry)
        {
            var skill = cursor.UInt32();
            var description = cursor.PString();
            var name = cursor.PString();
            var icon = cursor.UInt32();
            var trained = cursor.Int32();
            var specialized = cursor.Int32();
            var category = cursor.UInt32();
            var chargenUse = cursor.UInt32();
            var minLevel = cursor.UInt32();
            var formula = new DatSkillFormula(cursor.UInt32(), cursor.UInt32(), cursor.UInt32(), cursor.UInt32(),
                cursor.UInt32(), cursor.UInt32());
            DatTables.Add(skills, skill, new DatSkillBase(description, name, icon, trained, specialized, category,
                chargenUse, minLevel, formula, cursor.Double(), cursor.Double(), cursor.Double()));
        }
        return new DatSkillTable(id, skills);
    }
}

/// <summary>The experience table (0x0E000018, retail ExperienceTable): the cost of each level of an
/// attribute, a vital and a trained and a specialized skill, and each character level's total experience
/// and skill credits. Each list runs from level 0 to its maximum.</summary>
internal sealed class DatXpTable : IDatObject<DatXpTable>
{
    public const uint FileId = 0x0E000018;

    private DatXpTable(uint id)
    {
        Id = id;
    }

    public uint Id { get; }
    public IReadOnlyList<uint> AttributeXpList { get; private init; } = Array.Empty<uint>();
    public IReadOnlyList<uint> VitalXpList { get; private init; } = Array.Empty<uint>();
    public IReadOnlyList<uint> TrainedSkillXpList { get; private init; } = Array.Empty<uint>();
    public IReadOnlyList<uint> SpecializedSkillXpList { get; private init; } = Array.Empty<uint>();
    public IReadOnlyList<ulong> CharacterLevelXpList { get; private init; } = Array.Empty<ulong>();
    public IReadOnlyList<uint> CharacterLevelSkillCreditList { get; private init; } = Array.Empty<uint>();

    public static DatXpTable Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        // The five maxima come first (retail ExperienceTable's _max_* members); each table holds max + 1.
        var maxima = new long[5];
        for (var index = 0; index < maxima.Length; ++index)
        {
            maxima[index] = cursor.UInt32() + 1L;
        }
        var attributes = Words(ref cursor, maxima[0]);
        var vitals = Words(ref cursor, maxima[1]);
        var trained = Words(ref cursor, maxima[2]);
        var specialized = Words(ref cursor, maxima[3]);
        var levels = new ulong[cursor.Count(maxima[4], 12)];
        for (var index = 0; index < levels.Length; ++index)
        {
            levels[index] = cursor.UInt32() | (ulong)cursor.UInt32() << 32;
        }
        return new DatXpTable(id)
        {
            AttributeXpList = attributes, VitalXpList = vitals, TrainedSkillXpList = trained,
            SpecializedSkillXpList = specialized, CharacterLevelXpList = levels,
            CharacterLevelSkillCreditList = Words(ref cursor, maxima[4]),
        };
    }

    private static uint[] Words(ref DatCursor cursor, long count)
    {
        var words = new uint[cursor.Count(count, 4)];
        for (var index = 0; index < words.Length; ++index)
        {
            words[index] = cursor.UInt32();
        }
        return words;
    }
}

/// <summary>One spell (retail CSpellBase) with its MetaSpell's stored part. Name and description are
/// stored with each byte's nibbles swapped; the component formula is stored offset by a key derived from
/// them (<see cref="DatSpellTable"/>). Duration and degrade values belong to enchantments, the portal
/// lifetime to portal summons; other spells read 0.</summary>
internal sealed class DatSpellBase
{
    public string Name { get; init; } = "";
    public string Desc { get; init; } = "";
    public uint School { get; init; }
    public uint Icon { get; init; }
    public uint Category { get; init; }
    public uint Bitfield { get; init; }
    public uint BaseMana { get; init; }
    public float BaseRangeConstant { get; init; }
    public float BaseRangeMod { get; init; }
    public uint Power { get; init; }
    public float SpellEconomyMod { get; init; }
    public uint FormulaVersion { get; init; }
    public float ComponentLoss { get; init; }
    public uint MetaSpellType { get; init; }
    public uint MetaSpellId { get; init; }
    public double Duration { get; init; }
    public float DegradeModifier { get; init; }
    public float DegradeLimit { get; init; }
    public double PortalLifetime { get; init; }

    /// <summary>The spell components, decoded, without the empty slots.</summary>
    public IReadOnlyList<uint> Formula { get; init; } = Array.Empty<uint>();
    public uint CasterEffect { get; init; }
    public uint TargetEffect { get; init; }
    public uint FizzleEffect { get; init; }
    public double RecoveryInterval { get; init; }
    public float RecoveryAmount { get; init; }
    public uint DisplayOrder { get; init; }
    public uint NonComponentTargetType { get; init; }
    public uint ManaMod { get; init; }
}

/// <summary>One tier of a spell set: the spells active with at least <see cref="PieceCount"/> pieces
/// worn (retail SpellSetTierList).</summary>
internal sealed record DatSpellSetTier(uint PieceCount, IReadOnlyList<uint> Spells);

/// <summary>The spell table (0x0E00000E, retail CSpellTable): spells by id and equipment spell sets by
/// id, each in file order.</summary>
internal sealed class DatSpellTable : IDatObject<DatSpellTable>
{
    public const uint FileId = 0x0E00000E;

    private const uint EnchantmentSpell = 1;
    private const uint PortalSummonSpell = 7;
    private const uint FellowshipEnchantmentSpell = 12;
    private const uint LastSpellType = 15;

    private DatSpellTable(uint id, IReadOnlyDictionary<uint, DatSpellBase> spells,
        IReadOnlyDictionary<uint, IReadOnlyList<DatSpellSetTier>> spellSets)
    {
        Id = id;
        Spells = spells;
        SpellSets = spellSets;
    }

    public uint Id { get; }
    public IReadOnlyDictionary<uint, DatSpellBase> Spells { get; }

    /// <summary>Each set's tiers in file order.</summary>
    public IReadOnlyDictionary<uint, IReadOnlyList<DatSpellSetTier>> SpellSets { get; }

    public static DatSpellTable Unpack(uint id, ref DatCursor cursor)
    {
        cursor.UInt32(); // object id
        var spells = new Dictionary<uint, DatSpellBase>();
        for (int entry = 0, count = cursor.PackableTableCount(100); entry < count; ++entry)
        {
            var spell = cursor.UInt32();
            DatTables.Add(spells, spell, UnpackSpell(ref cursor));
        }
        // PHashTable<unsigned long, SpellSet>::StreamPack 0x5990A0: a u32 header with the bucket-prime
        // index in the high byte and the entry count in the low 24 bits, then key/SpellSet pairs. A
        // SpellSet (SpellSet_UnPack 0x5BE290) is a counted list of tiers, each a piece count and a counted
        // spell list (SpellSetTierList_UnPack 0x5BE200).
        var spellSets = new Dictionary<uint, IReadOnlyList<DatSpellSetTier>>();
        for (int entry = 0, count = cursor.Count(cursor.UInt32() & 0xFFFFFF, 8); entry < count; ++entry)
        {
            var set = cursor.UInt32();
            var tiers = new DatSpellSetTier[cursor.Count(cursor.UInt32(), 8)];
            for (var tier = 0; tier < tiers.Length; ++tier)
            {
                var pieces = cursor.UInt32();
                var tierSpells = new uint[cursor.Count(cursor.UInt32(), 4)];
                for (var index = 0; index < tierSpells.Length; ++index)
                {
                    tierSpells[index] = cursor.UInt32();
                }
                tiers[tier] = new DatSpellSetTier(pieces, tierSpells);
            }
            DatTables.Add(spellSets, set, tiers);
        }
        return new DatSpellTable(id, spells, spellSets);
    }

    /// <summary>The key a spell's stored components are offset by: the sum of the retail string hashes
    /// of its name and description (AC1Legacy::PStringBase&lt;char&gt;::compute_hash 0x4FE440), which
    /// SpellFormula::Decrypt 0x5BDAC0 subtracts from every nonzero component.</summary>
    internal static uint FormulaKey(string name, string description) => Hash(name) + Hash(description);

    /// <summary>AC1Legacy::PStringBase&lt;char&gt;::compute_hash 0x4FE440 over Windows-1252 bytes, which
    /// retail adds as signed chars.</summary>
    internal static uint Hash(string text)
    {
        uint hash = 0;
        foreach (var value in System.Text.Encoding.GetEncoding(1252).GetBytes(text))
        {
            if (value == 0)
            {
                break;
            }
            hash = hash * 16 + (uint)(int)(sbyte)value;
            if ((hash & 0xF0000000) != 0)
            {
                hash = (((hash & 0xF0000000) >> 24) ^ hash) & 0x0FFFFFFF;
            }
        }
        return hash == 0xFFFFFFFF ? 0xFFFFFFFE : hash;
    }

    private static DatSpellBase UnpackSpell(ref DatCursor cursor)
    {
        var name = SwappedPString(ref cursor);
        var description = SwappedPString(ref cursor);
        var school = cursor.UInt32();
        var icon = cursor.UInt32();
        var category = cursor.UInt32();
        var bitfield = cursor.UInt32();
        var baseMana = cursor.UInt32();
        var rangeConstant = cursor.Single();
        var rangeMod = cursor.Single();
        var power = cursor.UInt32();
        var economyMod = cursor.Single();
        var formulaVersion = cursor.UInt32();
        var componentLoss = cursor.Single();
        // The MetaSpell: its type, then the spell's own id and what that type stores of it.
        var metaType = cursor.UInt32();
        var metaId = cursor.UInt32();
        double duration = 0, portalLifetime = 0;
        float degradeModifier = 0, degradeLimit = 0;
        if (metaType is EnchantmentSpell or FellowshipEnchantmentSpell)
        {
            duration = cursor.Double();
            degradeModifier = cursor.Single();
            degradeLimit = cursor.Single();
        }
        else if (metaType == PortalSummonSpell)
        {
            portalLifetime = cursor.Double();
        }
        else if (metaType is 0 or > LastSpellType)
        {
            throw new InvalidDataException($"spell type {metaType} at {cursor.Position}");
        }
        // SpellFormula_UnPack 0x5BDBB0: eight component words.
        var key = FormulaKey(name, description);
        var formula = new List<uint>(8);
        for (var index = 0; index < 8; ++index)
        {
            var component = cursor.UInt32();
            if (component != 0)
            {
                formula.Add(component - key);
            }
        }
        return new DatSpellBase
        {
            Name = name, Desc = description, School = school, Icon = icon, Category = category,
            Bitfield = bitfield, BaseMana = baseMana, BaseRangeConstant = rangeConstant, BaseRangeMod = rangeMod,
            Power = power, SpellEconomyMod = economyMod, FormulaVersion = formulaVersion,
            ComponentLoss = componentLoss, MetaSpellType = metaType, MetaSpellId = metaId, Duration = duration,
            DegradeModifier = degradeModifier, DegradeLimit = degradeLimit, PortalLifetime = portalLifetime,
            Formula = formula, CasterEffect = cursor.UInt32(), TargetEffect = cursor.UInt32(),
            FizzleEffect = cursor.UInt32(), RecoveryInterval = cursor.Double(), RecoveryAmount = cursor.Single(),
            DisplayOrder = cursor.UInt32(), NonComponentTargetType = cursor.UInt32(), ManaMod = cursor.UInt32(),
        };
    }

    /// <summary>A legacy PString whose bytes each have their two nibbles swapped (fitted from the DAT
    /// bytes against the oracle's spell names).</summary>
    private static string SwappedPString(ref DatCursor cursor)
    {
        int length = cursor.UInt16();
        if (length == 0xFFFF)
        {
            length = cursor.Int32();
        }
        var bytes = cursor.Bytes(cursor.Count(length, 1));
        for (var index = 0; index < bytes.Length; ++index)
        {
            bytes[index] = (byte)((bytes[index] >> 4) | (bytes[index] << 4));
        }
        cursor.Align4();
        return System.Text.Encoding.GetEncoding(1252).GetString(bytes);
    }
}

/// <summary>Shared table helpers.</summary>
internal static class DatTables
{
    /// <summary>Add one hash-table entry; retail's add-for-unpacking rejects a repeated key.</summary>
    public static void Add<KeyType, ValueType>(Dictionary<KeyType, ValueType> table, KeyType key, ValueType value)
        where KeyType : notnull
    {
        if (!table.TryAdd(key, value))
        {
            throw new InvalidDataException($"hash table repeats key {key}");
        }
    }
}
