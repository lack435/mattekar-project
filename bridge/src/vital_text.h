#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ac_bridge_protocol.h"

// #2341 S3 (protocol v126, ADR 0013 amendment): ACE reports heals, restores and periodic ticks to the
// client only as F7E0 ServerMessage text -- no typed event exists for them -- so the bridge reads ACE's
// canonical sentences at the already-hooked TextboxString receive, as AcMagicCombatTextParse does for
// spell damage. Deliberately narrow: each grammar below is one ACE format string (the grammar of record
// with its ACE source and live evidence is re/offsets/ui-semantic-events.md "Text-only combat
// channels"); anything else parses as nothing. Pure, so bridge/tests/vital_text_channel_test.cpp runs it.
struct AcVitalText {
    uint32_t vital;   // AcUiVital
    int32_t amount;   // magnitude, >= 0
    uint32_t flags;   // AcUiVitalChangeFlags
    char name[AC_UI_NAME_MAX];
};

namespace AcVitalTextParse {
    // ACE's chat types for these lines: Broadcast 0x00 (kits, food, potions; periodic healing under
    // the aetheria_heal_color option), Combat 0x06 (periodic healing and damage), Magic 0x07 (spells,
    // transfers, nether ticks) and CombatSelf 0x16 (an outgoing bleed tick).
    inline bool IsVitalChatType(uint32_t chatType) {
        return chatType == 0x00u || chatType == 0x06u || chatType == 0x07u || chatType == 0x16u;
    }

    inline bool StartsWith(const char* text, const char* prefix) {
        return strncmp(text, prefix, strlen(prefix)) == 0;
    }

    // Copies [begin, end) into out (cap bytes, NUL-terminated); false when empty. A name longer than
    // the field is cut (display only).
    inline bool CopyName(const char* begin, const char* end, char* out, size_t cap) {
        if (!begin || !end || end <= begin || cap == 0) return false;
        size_t count = static_cast<size_t>(end - begin);
        if (count >= cap) count = cap - 1;
        memcpy(out, begin, count);
        out[count] = 0;
        return count != 0;
    }

    // A decimal amount at text (no sign, no grouping); *end is just past it.
    inline bool ParseAmount(const char* text, const char** end, int32_t* amount) {
        if (*text < '0' || *text > '9') return false;
        char* parsedEnd = nullptr;
        const unsigned long value = strtoul(text, &parsedEnd, 10);
        if (parsedEnd == text || value > static_cast<unsigned long>(INT32_MAX)) return false;
        *end = parsedEnd;
        *amount = static_cast<int32_t>(value);
        return true;
    }

    // The vital word at text, either case ("health" from a spell, "Health" from a kit or food).
    inline bool ParseVital(const char* text, const char** end, uint32_t* vital) {
        static const struct { const char* word; uint32_t vital; } Words[] = {
            { "health", AC_UI_VITAL_HEALTH }, { "Health", AC_UI_VITAL_HEALTH },
            { "stamina", AC_UI_VITAL_STAMINA }, { "Stamina", AC_UI_VITAL_STAMINA },
            { "mana", AC_UI_VITAL_MANA }, { "Mana", AC_UI_VITAL_MANA },
        };
        for (size_t i = 0; i < sizeof(Words) / sizeof(Words[0]); ++i) {
            if (StartsWith(text, Words[i].word)) {
                *end = text + strlen(Words[i].word);
                *vital = Words[i].vital;
                return true;
            }
        }
        return false;
    }

    // "<amount><middle><vital><tail>" at text: the amount and the vital, with the exact words between
    // and after them. tail is matched as a prefix (a kit line continues with its uses).
    inline bool ParseAmountVital(const char* text, const char* middle, const char* tail,
                                 int32_t* amount, uint32_t* vital, const char** end = nullptr) {
        const char* at = nullptr;
        if (!ParseAmount(text, &at, amount) || !StartsWith(at, middle)) return false;
        at += strlen(middle);
        if (!ParseVital(at, &at, vital) || !StartsWith(at, tail)) return false;
        if (end) *end = at + strlen(tail);
        return true;
    }

    // The line's length with trailing whitespace (ACE's lines end in a newline) left off.
    inline size_t TrimmedLength(const char* text) {
        size_t length = strlen(text);
        while (length > 0 && (text[length - 1] == '\n' || text[length - 1] == '\r' || text[length - 1] == ' ')) {
            --length;
        }
        return length;
    }

    inline bool EndsWith(const char* text, size_t length, const char* suffix) {
        const size_t suffixLength = strlen(suffix);
        return length >= suffixLength && strncmp(text + length - suffixLength, suffix, suffixLength) == 0;
    }

    inline bool Finish(AcVitalText& result, AcVitalText* out) {
        *out = result;
        return true;
    }

    // Parses one TextboxString line of chat type chatType. A line the magic combat parse takes is the
    // caller's to publish as combat; the hook asks that parser first.
    inline bool Parse(const char* text, uint32_t chatType, AcVitalText* out) {
        if (!text || !out || !IsVitalChatType(chatType)) return false;
        char line[AC_UI_SYSTEM_TEXT_MAX];
        size_t length = TrimmedLength(text);
        if (length == 0 || length >= sizeof(line)) return false;
        memcpy(line, text, length);
        line[length] = 0;

        AcVitalText result{};
        const char* at = nullptr;

        // "You receive 15 points of periodic healing." / "... periodic harm." (EnchantmentManager
        // ApplyHealingTick), "You receive 12 points of periodic damage." / "... periodic nether damage."
        // (Player.TakeDamageOverTime).
        if (StartsWith(line, "You receive ")) {
            if (!ParseAmount(line + 12, &at, &result.amount) || !StartsWith(at, " points of periodic ")) return false;
            at += strlen(" points of periodic ");
            result.vital = AC_UI_VITAL_HEALTH;
            result.flags = AC_UI_VITAL_CHANGE_PERIODIC;
            if (strcmp(at, "healing.") == 0) {
                result.flags |= AC_UI_VITAL_CHANGE_RESTORE;
                return Finish(result, out);
            }
            if (strcmp(at, "harm.") == 0 || strcmp(at, "damage.") == 0 || strcmp(at, "nether damage.") == 0) {
                return Finish(result, out);
            }
            return false;
        }

        // "You cast Heal Self I and restore 124 points of your health." / "... and drain 9 points of your
        // health." (WorldObject.HandleCastSpell boost, on yourself).
        if (StartsWith(line, "You cast ")) {
            const char* restore = strstr(line + 9, " and restore ");
            const char* drain = strstr(line + 9, " and drain ");
            if (restore && ParseAmountVital(restore + 13, " points of your ", ".", &result.amount, &result.vital, &at)
                && *at == 0) {
                result.flags = AC_UI_VITAL_CHANGE_RESTORE;
                return Finish(result, out);
            }
            if (drain && ParseAmountVital(drain + 11, " points of your ", ".", &result.amount, &result.vital, &at)
                && *at == 0) {
                return Finish(result, out);
            }
            return false;
        }

        // "With Heal Other I you restore 40 points of health to Drudge Skulker." (boost, on another).
        if (StartsWith(line, "With ")) {
            const char* restore = strstr(line + 5, " you restore ");
            const char* to = nullptr;
            if (restore && ParseAmountVital(restore + 13, " points of ", " to ", &result.amount, &result.vital, &to)
                && line[length - 1] == '.' && CopyName(to, line + length - 1, result.name, sizeof(result.name))) {
                result.flags = AC_UI_VITAL_CHANGE_OUTGOING | AC_UI_VITAL_CHANGE_RESTORE;
                return Finish(result, out);
            }
            // "With Surge of Affliction you <verb> 30 points of health from Drudge!" (an aetheria DoT
            // tick; Creature.TakeDamageOverTime_NotifySource).
            const char* surge = "With Surge of Affliction you ";
            if (StartsWith(line, surge)) {
                const char* verbEnd = strchr(line + strlen(surge), ' ');
                const char* from = nullptr;
                if (verbEnd && ParseAmountVital(verbEnd + 1, " points of ", " from ", &result.amount, &result.vital, &from)
                    && line[length - 1] == '!' && CopyName(from, line + length - 1, result.name, sizeof(result.name))) {
                    result.flags = AC_UI_VITAL_CHANGE_OUTGOING | AC_UI_VITAL_CHANGE_PERIODIC;
                    return Finish(result, out);
                }
            }
            return false;
        }

        // "You gain 52 points of health due to casting Drain Health Other I on Olthoi Warrior" / "You lose
        // 22 points of mana due to ..." (a vital transfer; the line has no period). Cast on you by someone
        // else, the line names them: "... due to Zofrit Zefir casting Drain Mana Other II on you".
        if (StartsWith(line, "You gain ") || StartsWith(line, "You lose ")) {
            const bool bGain = line[4] == 'g';
            const char* cause = nullptr;
            if (ParseAmountVital(line + 9, " points of ", " due to ", &result.amount, &result.vital, &cause)) {
                result.flags = bGain ? AC_UI_VITAL_CHANGE_RESTORE : 0u;
                const char* casting = strstr(cause, " casting ");
                if (!StartsWith(cause, "casting ") && casting && EndsWith(line, length, " on you")) {
                    CopyName(cause, casting, result.name, sizeof(result.name));
                }
                return Finish(result, out);
            }
            return false;
        }

        // "You bleed Drudge Skulker for 12 points of periodic health damage!" (CombatSelf) and "You
        // <verb> Drudge Skulker for 9 points of periodic nether damage!" (Magic): outgoing DoT ticks.
        if (StartsWith(line, "You ") && (EndsWith(line, length, " points of periodic health damage!") ||
                                         EndsWith(line, length, " points of periodic nether damage!"))) {
            const char* verbEnd = strchr(line + 4, ' ');
            const char* forAt = verbEnd ? strstr(verbEnd + 1, " for ") : nullptr;
            // The last " for " before the amount, so a name with " for " in it stays whole.
            while (forAt) {
                const char* next = strstr(forAt + 1, " for ");
                if (!next) break;
                forAt = next;
            }
            if (forAt && ParseAmount(forAt + 5, &at, &result.amount) && StartsWith(at, " points of periodic ")
                && CopyName(verbEnd + 1, forAt, result.name, sizeof(result.name))) {
                result.vital = AC_UI_VITAL_HEALTH;
                result.flags = AC_UI_VITAL_CHANGE_OUTGOING | AC_UI_VITAL_CHANGE_PERIODIC;
                return Finish(result, out);
            }
            return false;
        }

        // "You heal yourself for 61 Health points." / "You expertly heal Drudge for 61 Health points.
        // Your Healing Kit has 9 uses left." (Healer.DoHealing; "expertly" is its critical).
        if (StartsWith(line, "You heal ") || StartsWith(line, "You expertly heal ")) {
            const bool bCritical = line[4] == 'e';
            const char* target = line + (bCritical ? strlen("You expertly heal ") : strlen("You heal "));
            const char* forAt = strstr(target, " for ");
            if (!forAt || !ParseAmount(forAt + 5, &at, &result.amount) || *at != ' '
                || !ParseVital(at + 1, &at, &result.vital) || !StartsWith(at, " points.")) {
                return false;
            }
            result.flags = AC_UI_VITAL_CHANGE_RESTORE | (bCritical ? AC_UI_VITAL_CHANGE_CRITICAL : 0u);
            const size_t targetLength = static_cast<size_t>(forAt - target);
            if (!(targetLength == strlen("yourself") && strncmp(target, "yourself", targetLength) == 0)) {
                if (!CopyName(target, forAt, result.name, sizeof(result.name))) return false;
                result.flags |= AC_UI_VITAL_CHANGE_OUTGOING;
            }
            return Finish(result, out);
        }

        // "The Health Draught restores 10 points of your Health." / "The ... takes 5 points of your
        // Stamina." (Food.BoostVital).
        if (StartsWith(line, "The ")) {
            const char* restores = strstr(line + 4, " restores ");
            const char* takes = strstr(line + 4, " takes ");
            if (restores && ParseAmountVital(restores + 10, " points of your ", ".", &result.amount, &result.vital, &at)
                && *at == 0) {
                result.flags = AC_UI_VITAL_CHANGE_RESTORE;
                return Finish(result, out);
            }
            if (takes && ParseAmountVital(takes + 7, " points of your ", ".", &result.amount, &result.vital, &at)
                && *at == 0) {
                return Finish(result, out);
            }
            return false;
        }

        // "+Retwo heals you for 61 Health points." (Healer.DoHealing, to the target).
        const char* healsYou = strstr(line, " heals you for ");
        if (healsYou && ParseAmount(healsYou + 15, &at, &result.amount) && *at == ' '
            && ParseVital(at + 1, &at, &result.vital) && strcmp(at, " points.") == 0
            && CopyName(line, healsYou, result.name, sizeof(result.name))) {
            result.flags = AC_UI_VITAL_CHANGE_RESTORE;
            return Finish(result, out);
        }

        // "+Retwo casts Heal Other I and restores 40 points of your health." (boost, to the target).
        const char* casts = strstr(line, " casts ");
        if (casts) {
            const char* restores = strstr(casts + 7, " and restores ");
            if (restores && ParseAmountVital(restores + 14, " points of your ", ".", &result.amount, &result.vital, &at)
                && *at == 0 && CopyName(line, casts, result.name, sizeof(result.name))) {
                result.flags = AC_UI_VITAL_CHANGE_RESTORE;
                return Finish(result, out);
            }
        }
        return false;
    }

    // The ring record for a parse.
    inline AcUiEvent BuildEvent(const AcVitalText& parsed) {
        AcUiEvent ev{};
        ev.type = AC_UI_EVENT_VITAL_CHANGE;
        ev.flags = parsed.flags;
        ev.u.vital_change.vital = parsed.vital;
        ev.u.vital_change.amount = parsed.amount;
        memcpy(ev.u.vital_change.name, parsed.name, sizeof(ev.u.vital_change.name));
        return ev;
    }
}
