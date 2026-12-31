using System.Text.Encodings.Web;
using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Deterministic ADR 0018 presentation catalog exported from the user's retail
/// portal data. Dynamic character values and action legality never come from
/// this file.
/// </summary>
internal static class CharacterDefinitions
{
    private sealed record StatDefinition(uint Id, string Name, string Description);
    private sealed record FormulaDefinition(
        uint W, uint X, uint Y, uint Z, uint Attribute1, uint Attribute2);
    private sealed record SkillDefinition(
        uint Id, string Name, string Description, bool Active, uint Category,
        int TrainedCost, int SpecializedCost, uint MinimumClass,
        FormulaDefinition? Formula);
    private sealed record AugmentationDefinition(
        uint Id, string Name, string Description, string Category, uint MaximumRank);
    private sealed record Catalog(
        string Schema, uint Version, IReadOnlyList<StatDefinition> Primaries,
        IReadOnlyList<StatDefinition> Vitals, IReadOnlyList<SkillDefinition> Skills,
        IReadOnlyList<AugmentationDefinition> Augmentations,
        IReadOnlyList<string> LevelThresholds);

    private static readonly string[] SkillNames =
    {
        "",
        "Axe", "Bow", "Crossbow", "Dagger", "Mace", "Melee Defense",
        "Missile Defense", "Sling", "Spear", "Staff", "Sword",
        "Thrown Weapon", "Unarmed Combat", "Arcane Lore", "Magic Defense",
        "Mana Conversion", "Spellcraft", "Item Tinkering", "Assess Person",
        "Deception", "Healing", "Jump", "Lockpick", "Run", "Awareness",
        "Arms and Armor Repair", "Assess Creature", "Weapon Tinkering",
        "Armor Tinkering", "Magic Item Tinkering", "Creature Enchantment",
        "Item Enchantment", "Life Magic", "War Magic", "Leadership",
        "Loyalty", "Fletching", "Alchemy", "Cooking", "Salvaging",
        "Two Handed Combat", "Gearcraft", "Void Magic", "Heavy Weapons",
        "Light Weapons", "Finesse Weapons", "Missile Weapons", "Shield",
        "Dual Wield", "Recklessness", "Sneak Attack", "Dirty Fighting",
        "Challenge", "Summoning",
    };

    private static readonly AugmentationDefinition[] Augmentations =
    {
        new(1, "Reinforcement of the Lugians", "+5 Strength per rank.", "Attributes", 10),
        new(2, "Bleeargh's Fortitude", "+5 Endurance per rank.", "Attributes", 10),
        new(3, "Oswald's Enhancement", "+5 Coordination per rank.", "Attributes", 10),
        new(4, "Siraluun's Blessing", "+5 Quickness per rank.", "Attributes", 10),
        new(5, "Enduring Calm", "+5 Focus per rank.", "Attributes", 10),
        new(6, "Steadfast Will", "+5 Self per rank.", "Attributes", 10),
        new(7, "Ciandra's Essence", "Specializes Salvaging without a skill-credit cost.", "Skills", 1),
        new(8, "Yoshi's Essence", "Specializes Item Tinkering without a skill-credit cost.", "Skills", 1),
        new(9, "Jibril's Essence", "Specializes Armor Tinkering without a skill-credit cost.", "Skills", 1),
        new(10, "Celdiseth's Essence", "Specializes Magic Item Tinkering without a skill-credit cost.", "Skills", 1),
        new(11, "Koga's Essence", "Specializes Weapon Tinkering without a skill-credit cost.", "Skills", 1),
        new(12, "Shadow of the Seventh Mule", "Adds one pack slot.", "Inventory", 1),
        new(13, "Might of the Seventh Mule", "Increases carrying capacity per rank.", "Inventory", 5),
        new(14, "Clutch of the Miser", "Reduces item loss on death per rank.", "Death", 3),
        new(15, "Enduring Enchantment", "Retains spells through death.", "Death", 1),
        new(16, "Critical Protection", "Adds a chance to nullify critical damage.", "Combat", 1),
        new(17, "Quick Learner", "Increases experience earned from defeating creatures.", "Experience", 1),
        new(18, "Ciandra's Fortune", "Increases salvaged material output per rank.", "Crafting", 4),
        new(19, "Charmed Smith", "Increases the chance of a successful imbue.", "Crafting", 1),
        new(20, "Innate Renewal", "Improves vital regeneration per rank.", "Vitals", 2),
        new(21, "Archmage's Endurance", "Increases spell duration per rank.", "Magic", 5),
        new(22, "Enhancement of the Blade Turner", "Reduces slash damage.", "Resistances", 2),
        new(23, "Enhancement of the Arrow Turner", "Reduces pierce damage.", "Resistances", 2),
        new(24, "Enhancement of the Mace Turner", "Reduces bludgeon damage.", "Resistances", 2),
        new(25, "Caustic Enhancement", "Reduces acid damage.", "Resistances", 2),
        new(26, "Fiery Enhancement", "Reduces fire damage.", "Resistances", 2),
        new(27, "Icy Enhancement", "Reduces cold damage.", "Resistances", 2),
        new(28, "Storm's Enhancement", "Reduces lightning damage.", "Resistances", 2),
        new(29, "Infused Creature Magic", "Removes the Creature Enchantment focus requirement.", "Magic", 1),
        new(30, "Infused Item Magic", "Removes the Item Enchantment focus requirement.", "Magic", 1),
        new(31, "Infused Life Magic", "Removes the Life Magic focus requirement.", "Magic", 1),
        new(32, "Infused War Magic", "Removes the War Magic focus requirement.", "Magic", 1),
        new(33, "Eye of the Remorseless", "Increases critical hit chance.", "Combat", 1),
        new(34, "Hand of the Remorseless", "Increases critical hit damage.", "Combat", 1),
        new(35, "Master of the Steel Circle", "+10 to melee weapon skills.", "Skills", 1),
        new(36, "Master of the Focused Eye", "+10 to missile weapon skills.", "Skills", 1),
        new(37, "Master of the Five Fold Path", "+10 to magic skills.", "Skills", 1),
        new(38, "Frenzy of the Slayer", "Increases damage rating.", "Combat", 1),
        new(39, "Iron Skin of the Invincible", "Increases damage resistance rating.", "Combat", 1),
        new(40, "Jack of All Trades", "+5 to all skills.", "Skills", 1),
        new(42, "Infused Void Magic", "Removes the Void Magic focus requirement.", "Magic", 1),
    };

    /// <summary>
    /// The pre-2013 weapon skills, which the 2015 portal DAT's skill table no longer lists (that update
    /// folded them into Heavy, Light, Finesse and Missile Weapons) but which a character on the server may
    /// still have. They stay active with the game's documented rules: (Strength + Coordination) / 3 for
    /// the melee skills, (Quickness + Coordination) / 3 for Dagger, Coordination / 2 for the missile ones.
    /// Fields are (W, X, Y, divisor, attribute 1, attribute 2): (X * a1 + Y * a2 + W) / divisor.
    /// </summary>
    private static readonly Dictionary<uint, FormulaDefinition> RetiredSkillFormulas = new()
    {
        [1] = new(0, 1, 1, 3, 1, 4),  // Axe
        [2] = new(0, 1, 0, 2, 4, 0),  // Bow
        [3] = new(0, 1, 0, 2, 4, 0),  // Crossbow
        [4] = new(0, 1, 1, 3, 3, 4),  // Dagger
        [5] = new(0, 1, 1, 3, 1, 4),  // Mace
        [9] = new(0, 1, 1, 3, 1, 4),  // Spear
        [10] = new(0, 1, 1, 3, 1, 4), // Staff
        [11] = new(0, 1, 1, 3, 1, 4), // Sword
        [12] = new(0, 1, 0, 2, 4, 0), // Thrown Weapon
        [13] = new(0, 1, 1, 3, 1, 4), // Unarmed Combat
    };

    public static int Export(string outDir)
    {
        var table = Dats.Portal.Get<DatSkillTable>(DatSkillTable.FileId);
        var skills = new List<SkillDefinition>(54);
        for (uint id = 1; id <= 54; id++)
        {
            if (table.Skills.TryGetValue(id, out var entry))
            {
                skills.Add(new(
                    id,
                    string.IsNullOrWhiteSpace(entry.Name) ? SkillNames[id] : entry.Name,
                    entry.Description,
                    true,
                    entry.Category,
                    entry.TrainedCost,
                    entry.SpecializedCost,
                    entry.MinLevel,
                    new(entry.Formula.W, entry.Formula.X, entry.Formula.Y,
                        entry.Formula.Z, entry.Formula.Attr1, entry.Formula.Attr2)));
            }
            else if (RetiredSkillFormulas.TryGetValue(id, out var retired))
            {
                skills.Add(new(id, SkillNames[id], "", true, 0, 0, 0, 0, retired));
            }
            else
            {
                skills.Add(new(
                    id, SkillNames[id], "Unavailable in this client build.", false,
                    0, 0, 0, 0, null));
            }
        }

        var catalog = new Catalog(
            "mattekar.character.definitions.v1",
            1,
            new[]
            {
                new StatDefinition(1, "Strength", "How strong you are. More melee damage, and you can carry more."),
                new StatDefinition(2, "Endurance", "How tough you are. More health and stamina."),
                new StatDefinition(3, "Quickness", "How fast you are. You run and attack faster."),
                new StatDefinition(4, "Coordination", "Your reflexes and precision. Helps you fight and do other skilled work."),
                new StatDefinition(5, "Focus", "How sharp your mind is. Helps with magic and other mental skills."),
                new StatDefinition(6, "Self", "How strong your will is. More mana, and helps with magic."),
            },
            new[]
            {
                new StatDefinition(1, "Health", "Current and maximum health."),
                new StatDefinition(3, "Stamina", "Current and maximum stamina."),
                new StatDefinition(5, "Mana", "Current and maximum mana."),
            },
            skills,
            Augmentations,
            Dats.Portal.Get<DatXpTable>(DatXpTable.FileId).CharacterLevelXpList
                .Select(value => value.ToString(System.Globalization.CultureInfo.InvariantCulture))
                .ToArray());

        Directory.CreateDirectory(outDir);
        var path = Path.Combine(outDir, "character_definitions_v1.json");
        var options = new JsonSerializerOptions
        {
            WriteIndented = true,
            PropertyNamingPolicy = JsonNamingPolicy.SnakeCaseLower,
            Encoder = JavaScriptEncoder.Default,
        };
        File.WriteAllText(path, JsonSerializer.Serialize(catalog, options) + "\n",
            new System.Text.UTF8Encoding(false));
        Console.WriteLine($"export-character-definitions: 54 skills, " +
            $"{Augmentations.Length} augmentations -> {path}");
        return 0;
    }
}
