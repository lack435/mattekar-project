using System.Text.Json;
using DatPipe.Dat;

namespace DatPipe;

/// <summary>
/// Export the player's retail spell table (0x0E00000E) as plain JSON: per spell the name, school,
/// category (the stacking family), power, duration, component formula and the caster/target
/// play-script types. The
/// estimated-effects work (#2345) reads it to map an observed target play script back to the spell
/// families that use it. Generated locally from the player's DATs; never committed or shipped.
/// </summary>
internal static class SpellTableExport
{
    private static readonly JsonSerializerOptions Json = new() { WriteIndented = true };

    public static int Export(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var spells = new List<Dictionary<string, object>>();
        foreach (var (spellId, spell) in Dats.Portal.Get<DatSpellTable>(DatSpellTable.FileId).Spells.OrderBy(pair => pair.Key))
        {
            spells.Add(new Dictionary<string, object>
            {
                ["id"] = spellId,
                ["name"] = spell.Name,
                ["school"] = spell.School,
                ["category"] = spell.Category,
                ["power"] = spell.Power,
                ["bitfield"] = spell.Bitfield,
                ["meta_spell_type"] = spell.MetaSpellType,
                ["duration"] = spell.Duration,
                ["caster_effect"] = spell.CasterEffect,
                ["target_effect"] = spell.TargetEffect,
                // The component ids; the first scarab among them sets the script's speed on the wire.
                ["formula"] = spell.Formula,
                ["icon"] = spell.Icon,
            });
        }

        var path = Path.Combine(outDir, "spell_table.json");
        File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["schema"] = "mattekar.datpipe.spell-table.v1",
            ["generator"] = "datpipe",
            ["source"] = "client_portal.dat SpellTable 0x0E00000E",
            ["spell_count"] = spells.Count,
            ["spells"] = spells,
        }, Json));
        Console.WriteLine($"spell table: {spells.Count} spells -> {path}");
        return spells.Count > 0 ? 0 : 1;
    }

    /// <summary>
    /// Scarab component id -> the speed a cast sends with its scripts (the scarab's scale; I 0.05 ... V 0.6, VI-VIII
    /// 1.0), live-verified for I-VII (re/offsets/chat.md "Estimated effects (#2345)"). Mirrors
    /// tools/spell_effect_census.py's SCARAB_SPEED.
    /// </summary>
    private static readonly Dictionary<uint, float> ScarabSpeed = new()
    {
        [1] = 0.05f, [2] = 0.2f, [3] = 0.4f, [4] = 0.5f, [5] = 0.6f, [6] = 1.0f,
        [110] = 1.0f, [112] = 1.0f, [192] = 1.0f, [193] = 1.0f,
    };

    /// <summary>The speed of the formula's first scarab, or 0 when it has none (unknown).</summary>
    private static float ScriptSpeed(IEnumerable<uint> formula)
    {
        foreach (var component in formula)
        {
            if (ScarabSpeed.TryGetValue(component, out var speed))
                return speed;
        }
        return 0.0f;
    }

    /// <summary>
    /// The runtime export for estimated effects on nameplates (#2345 S1): every named spell with what the estimator
    /// needs -- name, category (the stacking family), power, duration (0 or less: not timed, never estimated; its name
    /// still parses a Magic line, a dispel's), target play script, bitfield (helpful/harmful) and icon DID. Compact
    /// JSON, written into the player's Local set like the other DAT-derived runtime semantics; never committed or
    /// shipped.
    /// </summary>
    public static int ExportEffects(string outDir)
    {
        Directory.CreateDirectory(outDir);
        var spells = new List<Dictionary<string, object>>();
        foreach (var (spellId, spell) in Dats.Portal.Get<DatSpellTable>(DatSpellTable.FileId).Spells.OrderBy(pair => pair.Key))
        {
            if (string.IsNullOrWhiteSpace(spell.Name))
                continue;
            spells.Add(new Dictionary<string, object>
            {
                ["id"] = spellId,
                ["name"] = spell.Name,
                ["category"] = spell.Category,
                ["power"] = spell.Power,
                ["duration"] = spell.Duration,
                ["target_effect"] = spell.TargetEffect,
                ["bitfield"] = spell.Bitfield,
                ["icon"] = spell.Icon,
                // #2345 S2: the speed its scripts play at (an observed cast's level) and its school (a
                // dispel script's reach). Readers treat a missing field as unknown.
                ["speed"] = ScriptSpeed(spell.Formula),
                ["school"] = spell.School,
            });
        }

        var path = Path.Combine(outDir, "spell_effects.json");
        File.WriteAllText(path, JsonSerializer.Serialize(new Dictionary<string, object>
        {
            ["schema"] = "mattekar.datpipe.spell-effects.v1",
            ["generator"] = "datpipe",
            ["source"] = "client_portal.dat SpellTable 0x0E00000E",
            ["spell_count"] = spells.Count,
            ["spells"] = spells,
        }));
        Console.WriteLine($"spell effects: {spells.Count} spells -> {path}");
        return spells.Count > 0 ? 0 : 1;
    }
}
