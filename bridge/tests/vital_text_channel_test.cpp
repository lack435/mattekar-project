#include <cassert>
#include <cstring>

#include "vital_text.h"

// #2341 S3 (v126): the narrow ACE heal / restore / periodic grammar (re/offsets/ui-semantic-events.md
// "Text-only combat channels"). Named *_channel_test so the contract build runs it.

static bool Parses(const char* text, uint32_t chatType, AcVitalText& out) {
    out = AcVitalText{};
    return AcVitalTextParse::Parse(text, chatType, &out);
}

static void Expect(const char* text, uint32_t chatType, uint32_t vital, int32_t amount, uint32_t flags,
                   const char* name) {
    AcVitalText parsed{};
    assert(Parses(text, chatType, parsed));
    assert(parsed.vital == vital);
    assert(parsed.amount == amount);
    assert(parsed.flags == flags);
    assert(std::strcmp(parsed.name, name) == 0);
}

int main() {
    const uint32_t Restore = AC_UI_VITAL_CHANGE_RESTORE;
    const uint32_t Outgoing = AC_UI_VITAL_CHANGE_OUTGOING;
    const uint32_t Periodic = AC_UI_VITAL_CHANGE_PERIODIC;
    const uint32_t Critical = AC_UI_VITAL_CHANGE_CRITICAL;

    // Live (+Rethree, 2026-10-03, combat_text_probe.js): ACE's lines end in a newline.
    Expect("You cast Incantation of Heal Self and restore 124 points of your health.\n", 0x07,
           AC_UI_VITAL_HEALTH, 124, Restore, "");
    Expect("The Health Draught restores 10 points of your Health.\n", 0x00, AC_UI_VITAL_HEALTH, 10, Restore, "");
    Expect("The Potion of Healing restores 25 points of your Health.", 0x00, AC_UI_VITAL_HEALTH, 25, Restore, "");

    // Spells (WorldObject.HandleCastSpell boost and transfer).
    Expect("You cast Revitalize Self I and restore 40 points of your stamina.", 0x07,
           AC_UI_VITAL_STAMINA, 40, Restore, "");
    Expect("You cast Harm Self I and drain 9 points of your health.", 0x07, AC_UI_VITAL_HEALTH, 9, 0u, "");
    Expect("With Heal Other I you restore 40 points of health to Drudge Skulker.", 0x07,
           AC_UI_VITAL_HEALTH, 40, Outgoing | Restore, "Drudge Skulker");
    Expect("+Retwo casts Heal Other I and restores 40 points of your health.", 0x07,
           AC_UI_VITAL_HEALTH, 40, Restore, "+Retwo");
    Expect("You gain 52 points of health due to casting Drain Health Other I on Olthoi Warrior", 0x07,
           AC_UI_VITAL_HEALTH, 52, Restore, "");
    Expect("You lose 22 points of mana due to casting Incantation of Infuse Mana Other on High-Voltage VI", 0x07,
           AC_UI_VITAL_MANA, 22, 0u, "");
    // Cast on you by someone else, the transfer names them.
    Expect("You lose 12 points of mana due to Zofrit Zefir casting Drain Mana Other II on you", 0x07,
           AC_UI_VITAL_MANA, 12, 0u, "Zofrit Zefir");
    Expect("You gain 30 points of health due to +Retwo casting Infuse Health Other I on you", 0x07,
           AC_UI_VITAL_HEALTH, 30, Restore, "+Retwo");

    // Healing kits (Healer.DoHealing): "expertly" is the critical; the uses sentence follows.
    Expect("You heal yourself for 61 Health points. Your Handy Healing Kit has 9 uses left.", 0x00,
           AC_UI_VITAL_HEALTH, 61, Restore, "");
    Expect("You expertly heal yourself for 88 Health points. Your Handy Healing Kit is used up.", 0x00,
           AC_UI_VITAL_HEALTH, 88, Restore | Critical, "");
    Expect("You heal +Retwo for 30 Health points.", 0x00, AC_UI_VITAL_HEALTH, 30, Outgoing | Restore, "+Retwo");
    Expect("You expertly heal +Retwo for 31 Stamina points. Your Kit has 1 use left.", 0x00,
           AC_UI_VITAL_STAMINA, 31, Outgoing | Restore | Critical, "+Retwo");
    Expect("+Retwo heals you for 61 Health points.", 0x00, AC_UI_VITAL_HEALTH, 61, Restore, "+Retwo");

    // Food (Food.BoostVital), a loss too.
    Expect("The Spectral Fountain Sip takes 5 points of your Health.", 0x00, AC_UI_VITAL_HEALTH, 5, 0u, "");
    Expect("The Apple restores 8 points of your Stamina.", 0x00, AC_UI_VITAL_STAMINA, 8, Restore, "");

    // Periodic ticks both ways.
    Expect("You receive 15 points of periodic healing.", 0x06, AC_UI_VITAL_HEALTH, 15, Periodic | Restore, "");
    Expect("You receive 15 points of periodic healing.", 0x00, AC_UI_VITAL_HEALTH, 15, Periodic | Restore, "");
    Expect("You receive 4 points of periodic harm.", 0x06, AC_UI_VITAL_HEALTH, 4, Periodic, "");
    Expect("You receive 12 points of periodic damage.", 0x06, AC_UI_VITAL_HEALTH, 12, Periodic, "");
    Expect("You receive 9 points of periodic nether damage.", 0x07, AC_UI_VITAL_HEALTH, 9, Periodic, "");
    Expect("You bleed Drudge Skulker for 12 points of periodic health damage!", 0x16,
           AC_UI_VITAL_HEALTH, 12, Outgoing | Periodic, "Drudge Skulker");
    Expect("You scar Drudge Skulker for 7 points of periodic nether damage!", 0x07,
           AC_UI_VITAL_HEALTH, 7, Outgoing | Periodic, "Drudge Skulker");
    Expect("With Surge of Affliction you drain 30 points of health from Drudge Skulker!", 0x07,
           AC_UI_VITAL_HEALTH, 30, Outgoing | Periodic, "Drudge Skulker");

    // Negatives: no heal, a full target, other spells, the damage lines the magic parse owns, and the
    // admin and audit noise of the same chat types.
    AcVitalText parsed{};
    assert(!Parses("You fail to heal yourself. Your Handy Healing Kit has 8 uses left.", 0x00, parsed));
    assert(!Parses("+Retwo fails to heal you.", 0x00, parsed));
    assert(!Parses("Drudge Skulker is already at full health!", 0x00, parsed));
    assert(!Parses("You cast Armor Self I on yourself.", 0x07, parsed));
    assert(!Parses("You cast Stamina to Mana Self I on yourself and lose 50 points of stamina and also gain 45 "
                   "points of mana", 0x07, parsed));
    assert(!Parses("You sear Olthoi Queen for 93 points with Acid Streak I.", 0x07, parsed));
    assert(!Parses("Critical hit! Olthoi Queen sears you for 93 points with Acid Streak I.", 0x07, parsed));
    assert(!Parses("With Stamina Bolt I you drain 12 points of stamina from Drudge Prowler.", 0x07, parsed));
    assert(!Parses("Olthoi Queen casts Mana Bolt I and drains 8 points of your mana.", 0x07, parsed));
    assert(!Parses("You resist the spell cast by Mosswart Shaman", 0x07, parsed));
    assert(!Parses("Attempting to set health to 100...", 0x00, parsed));
    assert(!Parses("You receive 15 points of periodic joy.", 0x06, parsed));
    assert(!Parses("You receive -15 points of periodic healing.", 0x06, parsed));
    assert(!Parses("You heal yourself for many Health points.", 0x00, parsed));
    // The right words on the wrong channel: a tell or a room line is speech, never a vital change.
    assert(!Parses("You receive 15 points of periodic healing.", 0x03, parsed));
    assert(!Parses("+Retwo heals you for 61 Health points.", 0x1B, parsed));
    assert(!Parses("", 0x00, parsed));
    assert(!AcVitalTextParse::Parse(nullptr, 0x00, &parsed));

    // A long name is cut to the field, never overrun.
    assert(Parses("You heal An Exceedingly Long Name That Will Not Fit The Field for 5 Health points.", 0x00,
                  parsed));
    assert(std::strlen(parsed.name) == AC_UI_NAME_MAX - 1 && (parsed.flags & Outgoing) != 0u);

    // The record carries the parse.
    assert(Parses("+Retwo heals you for 61 Health points.", 0x00, parsed));
    static AcUiEvent record{};
    record = AcVitalTextParse::BuildEvent(parsed);
    assert(record.type == AC_UI_EVENT_VITAL_CHANGE && record.flags == Restore);
    assert(record.u.vital_change.vital == AC_UI_VITAL_HEALTH && record.u.vital_change.amount == 61);
    assert(std::strcmp(record.u.vital_change.name, "+Retwo") == 0);
    // The vital change rides inside the existing union: the record stride is unchanged.
    static_assert(sizeof(AcUiEvent) == 2120, "v126 keeps the 2120-byte UI event");
    return 0;
}
