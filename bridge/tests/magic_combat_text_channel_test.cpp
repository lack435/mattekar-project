#include <cassert>
#include <cstring>

#include "magic_combat_text.h"

int main() {
    AcMagicCombatText event{};
    assert(AcMagicCombatTextParse::Parse(
        "Critical hit! Sneak Attack! You sear Olthoi Queen for 93 points with Acid Streak I.",
        &event));
    assert(event.outgoing && event.critical && !event.evasion);
    assert(event.amount == 93 && std::strcmp(event.name, "Olthoi Queen") == 0);
    // v110 (#2097): the condition prefixes become the record's attack-condition bits.
    assert(event.conditions == AC_UI_COMBAT_CONDITION_SNEAK_ATTACK);

    // ACE's order is crit, sneak, overpower (SpellProjectile); the parser takes any order.
    assert(AcMagicCombatTextParse::Parse(
        "Sneak Attack! Overpower! You sear Olthoi Queen for 5 points with Acid Streak I.", &event));
    assert(event.outgoing && !event.critical);
    assert(event.conditions == (AC_UI_COMBAT_CONDITION_SNEAK_ATTACK | AC_UI_COMBAT_CONDITION_OVERPOWER));

    assert(AcMagicCombatTextParse::Parse(
        "Mosswart Shaman burns you for 17 points with Flame Bolt II.", &event));
    assert(!event.outgoing && !event.critical && !event.evasion && event.conditions == 0u);
    assert(event.amount == 17 && std::strcmp(event.name, "Mosswart Shaman") == 0);

    assert(AcMagicCombatTextParse::Parse(
        "With Stamina Bolt I you drain 12 points of stamina from Drudge Prowler.", &event));
    assert(event.outgoing && event.amount == 12);
    assert(std::strcmp(event.name, "Drudge Prowler") == 0);
    // v126 (#2376): a drain names the vital it came out of, and the record says so.
    assert(event.vital == AC_UI_VITAL_STAMINA);
    assert(AcMagicCombatTextParse::DrainedVitalFlags(event.vital) == AC_UI_COMBAT_STAMINA);
    assert(AcMagicCombatTextParse::Parse(
        "With Harm Other I you drain 30 points of health from Drudge Prowler.", &event));
    assert(event.vital == AC_UI_VITAL_HEALTH && AcMagicCombatTextParse::DrainedVitalFlags(event.vital) == 0u);

    assert(AcMagicCombatTextParse::Parse(
        "Olthoi Queen casts Mana Bolt I and drains 8 points of your mana.", &event));
    assert(!event.outgoing && event.amount == 8);
    assert(std::strcmp(event.name, "Olthoi Queen") == 0);
    assert(event.vital == AC_UI_VITAL_MANA);
    assert(AcMagicCombatTextParse::DrainedVitalFlags(event.vital) == AC_UI_COMBAT_MANA);
    assert(AcMagicCombatTextParse::Parse(
        "Olthoi Queen casts Stamina Bolt I and drains 6 points of your stamina.", &event));
    assert(event.vital == AC_UI_VITAL_STAMINA);
    // A spell hit is health.
    assert(AcMagicCombatTextParse::Parse("Mosswart Shaman burns you for 17 points with Flame Bolt II.", &event));
    assert(event.vital == AC_UI_VITAL_HEALTH);

    assert(AcMagicCombatTextParse::Parse(
        "You resist the spell cast by Mosswart Shaman", &event));
    assert(!event.outgoing && event.evasion && event.amount == 0);
    assert(std::strcmp(event.name, "Mosswart Shaman") == 0);

    // v114 (#2174): the resist publishes as prose, retail's line verbatim, with no name or damage.
    static AcUiEvent record{};
    const char* resisted = "You resist the spell cast by Mosswart Shaman";
    assert(AcMagicCombatTextParse::BuildResistEvent(resisted, event, &record));
    assert(record.type == AC_UI_EVENT_COMBAT);
    assert(record.flags == (AC_UI_COMBAT_EVASION | AC_UI_COMBAT_TEXT));
    assert(std::strcmp(record.u.combat.text, resisted) == 0);
    assert(record.u.combat.name[0] == 0 && record.u.combat.amount == 0 && record.u.combat.damage_type == 0);
    assert(record.u.combat.hit_part == -1 && record.u.combat.other_iid == 0);
    // A damaging spell is not a resist: it keeps its structured record.
    assert(AcMagicCombatTextParse::Parse("Mosswart Shaman burns you for 17 points with Flame Bolt II.", &event));
    assert(!AcMagicCombatTextParse::BuildResistEvent("Mosswart Shaman burns you for 17 points with Flame Bolt II.",
        event, &record));

    // v129 (#2409): the verb names the spell's damage type (ACE Strings.GetAttackVerb), yours singular,
    // theirs plural. The sear above is acid; the burn on you fire.
    assert(AcMagicCombatTextParse::Parse("You sear Olthoi Queen for 93 points with Acid Streak I.", &event));
    assert(event.damage_type == 0x20u);
    assert(AcMagicCombatTextParse::Parse("Mosswart Shaman burns you for 17 points with Flame Bolt II.", &event));
    assert(event.damage_type == 0x10u);
    // Seen live (+Rethree, ACE): Flame Bolt I, Frost Bolt and Tectonic Rifts.
    assert(AcMagicCombatTextParse::Parse("You scorch Drudge Skulker for 32 points with Flame Bolt I.", &event));
    assert(event.damage_type == 0x10u && event.amount == 32 && std::strcmp(event.name, "Drudge Skulker") == 0);
    assert(AcMagicCombatTextParse::Parse("You crush Mud Golem for 45 points with Tectonic Rifts.", &event));
    assert(event.damage_type == 0x4u);
    assert(AcMagicCombatTextParse::Parse("Critical hit! You freeze Mud Golem for 60 points with Frost Bolt I.", &event));
    assert(event.damage_type == 0x8u && event.critical);
    struct { const char* verb; uint32_t type; } cases[] = {
        { "mangle", 0x1u }, { "scratches", 0x1u }, { "gore", 0x2u }, { "nicks", 0x2u }, { "graze", 0x4u },
        { "numbs", 0x8u }, { "singe", 0x10u }, { "dissolves", 0x20u }, { "blast", 0x40u }, { "sparks", 0x40u },
        { "drain", 0x80u }, { "eradicates", 0x400u }, { "scar", 0x400u },
    };
    for (const auto& each : cases) {
        assert(AcMagicCombatTextParse::AttackVerbDamageType(each.verb, std::strlen(each.verb)) == each.type);
    }
    // An untyped spell's "hit", a prefix of a verb, and a word that is none are 0.
    assert(AcMagicCombatTextParse::AttackVerbDamageType("hit", 3) == 0u);
    assert(AcMagicCombatTextParse::AttackVerbDamageType("burnt", 4) == 0x10u);
    assert(AcMagicCombatTextParse::AttackVerbDamageType("bur", 3) == 0u);
    assert(AcMagicCombatTextParse::Parse("You hit Drudge for 5 points with Martyr's Hecatomb.", &event));
    assert(event.damage_type == 0u);
    // A drain names a vital, not a damage type.
    assert(AcMagicCombatTextParse::Parse(
        "With Stamina Bolt I you drain 12 points of stamina from Drudge Prowler.", &event));
    assert(event.damage_type == 0u);

    assert(!AcMagicCombatTextParse::Parse("You cast Armor Self I on yourself.", &event));
    assert(!AcMagicCombatTextParse::Parse("Drudge Prowler died!", &event));
    return 0;
}
