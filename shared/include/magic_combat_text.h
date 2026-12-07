#pragma once

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "ac_bridge_protocol.h"

// F7E0 ServerMessage is the only structured client boundary available for spell
// damage: ACE sends the rendered message plus ChatMessageType::Magic (0x07), and
// does not emit Attacker/DefenderNotification for magic projectiles. Keep this
// parser deliberately limited to the canonical combat sentences emitted by ACE.
struct AcMagicCombatText {
    bool outgoing;
    bool critical;
    bool evasion;
    int32_t amount;
    uint32_t conditions; // AcUiCombatConditions the line's prefixes name (v110, #2097)
    uint32_t vital;      // AcUiVital the amount came out of: a drain line names it (v126, #2376), else health
    uint32_t damage_type; // DAMAGE_TYPE mask the line's verb names (v129, #2409); 0 when it names none
    char name[64];
};

namespace AcMagicCombatTextParse {
    inline bool StartsWith(const char* text, const char* prefix) {
        return strncmp(text, prefix, strlen(prefix)) == 0;
    }

    inline bool CopyRange(const char* begin, const char* end, char* out, size_t cap) {
        if (!begin || !end || end <= begin || cap == 0) return false;
        while (begin < end && *begin == ' ') ++begin;
        while (end > begin && (end[-1] == ' ' || end[-1] == '.')) --end;
        if (end <= begin) return false;
        size_t count = static_cast<size_t>(end - begin);
        if (count >= cap) count = cap - 1;
        memcpy(out, begin, count);
        out[count] = 0;
        return count != 0;
    }

    inline bool ParseAmount(const char* begin, const char** end, int32_t* amount) {
        char* parsedEnd = nullptr;
        long value = strtol(begin, &parsedEnd, 10);
        if (parsedEnd == begin || value < 0 || value > INT32_MAX) return false;
        *end = parsedEnd;
        *amount = static_cast<int32_t>(value);
        return true;
    }

    // The vital a drain line names after "points of " / "points of your " (v126, #2376); health otherwise.
    inline uint32_t DrainedVital(const char* word) {
        if (StartsWith(word, "stamina")) return AC_UI_VITAL_STAMINA;
        if (StartsWith(word, "mana")) return AC_UI_VITAL_MANA;
        return AC_UI_VITAL_HEALTH;
    }

    // The record flags a drained vital adds (AC_UI_COMBAT_STAMINA / AC_UI_COMBAT_MANA; none for health).
    inline uint32_t DrainedVitalFlags(uint32_t vital) {
        if (vital == AC_UI_VITAL_STAMINA) return AC_UI_COMBAT_STAMINA;
        if (vital == AC_UI_VITAL_MANA) return AC_UI_COMBAT_MANA;
        return 0u;
    }

    // v129 (#2409): the DAMAGE_TYPE mask a spell hit's verb names. ACE words the line from the spell's
    // damage type and the share of the target's health it took (Strings.GetAttackVerb): each type has its
    // own four verbs, singular for your line ("You scorch X for ...") and plural for one on you ("X
    // scorches you for ..."). "hit" (an untyped spell) and anything else are 0. `length` is the verb's.
    inline uint32_t AttackVerbDamageType(const char* verb, size_t length) {
        struct VerbType { const char* singular; const char* plural; uint32_t type; };
        static const VerbType verbs[] = {
            { "mangle", "mangles", 0x1u }, { "slash", "slashes", 0x1u }, { "cut", "cuts", 0x1u },
            { "scratch", "scratches", 0x1u },
            { "gore", "gores", 0x2u }, { "impale", "impales", 0x2u }, { "stab", "stabs", 0x2u },
            { "nick", "nicks", 0x2u },
            { "crush", "crushes", 0x4u }, { "smash", "smashes", 0x4u }, { "bash", "bashes", 0x4u },
            { "graze", "grazes", 0x4u },
            { "freeze", "freezes", 0x8u }, { "frost", "frosts", 0x8u }, { "chill", "chills", 0x8u },
            { "numb", "numbs", 0x8u },
            { "incinerate", "incinerates", 0x10u }, { "burn", "burns", 0x10u }, { "scorch", "scorches", 0x10u },
            { "singe", "singes", 0x10u },
            { "dissolve", "dissolves", 0x20u }, { "corrode", "corrodes", 0x20u }, { "sear", "sears", 0x20u },
            { "blister", "blisters", 0x20u },
            { "blast", "blasts", 0x40u }, { "jolt", "jolts", 0x40u }, { "shock", "shocks", 0x40u },
            { "spark", "sparks", 0x40u },
            { "deplete", "depletes", 0x80u }, { "siphon", "siphons", 0x80u }, { "exhaust", "exhausts", 0x80u },
            { "drain", "drains", 0x80u },
            { "eradicate", "eradicates", 0x400u }, { "wither", "withers", 0x400u }, { "twist", "twists", 0x400u },
            { "scar", "scars", 0x400u },
        };
        if (!verb) return 0u;
        for (size_t i = 0; i < sizeof(verbs) / sizeof(verbs[0]); ++i) {
            const char* forms[] = { verbs[i].singular, verbs[i].plural };
            for (const char* form : forms) {
                if (strlen(form) == length && strncmp(verb, form, length) == 0) return verbs[i].type;
            }
        }
        return 0u;
    }

    inline bool Parse(const char* text, AcMagicCombatText* out) {
        if (!text || !out) return false;
        AcMagicCombatText result{};
        result.vital = AC_UI_VITAL_HEALTH;
        const char* body = text;
        const char* prefixes[] = { "Critical hit! ", "Overpower! ", "Sneak Attack! " };
        bool advanced = true;
        while (advanced) {
            advanced = false;
            for (size_t i = 0; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
                if (StartsWith(body, prefixes[i])) {
                    if (i == 0) result.critical = true;
                    if (i == 1) result.conditions |= AC_UI_COMBAT_CONDITION_OVERPOWER;
                    if (i == 2) result.conditions |= AC_UI_COMBAT_CONDITION_SNEAK_ATTACK;
                    body += strlen(prefixes[i]);
                    advanced = true;
                    break;
                }
            }
        }

        // "You sear Olthoi Queen for 93 points with Acid Streak I."
        if (StartsWith(body, "You ")) {
            const char* verbEnd = strchr(body + 4, ' ');
            const char* forPos = verbEnd ? strstr(verbEnd + 1, " for ") : nullptr;
            const char* amountEnd = nullptr;
            if (verbEnd && forPos && ParseAmount(forPos + 5, &amountEnd, &result.amount)
                && StartsWith(amountEnd, " points with ")
                && CopyRange(verbEnd + 1, forPos, result.name, sizeof(result.name))) {
                result.outgoing = true;
                result.damage_type = AttackVerbDamageType(body + 4, static_cast<size_t>(verbEnd - (body + 4)));
                *out = result;
                return true;
            }
        }

        // "Olthoi Queen sears you for 93 points with Acid Streak I."
        const char* youFor = strstr(body, " you for ");
        if (youFor) {
            const char* amountEnd = nullptr;
            const char* verb = youFor;
            while (verb > body && verb[-1] != ' ') --verb;
            if (verb > body && ParseAmount(youFor + 9, &amountEnd, &result.amount)
                && StartsWith(amountEnd, " points with ")
                && CopyRange(body, verb - 1, result.name, sizeof(result.name))) {
                result.damage_type = AttackVerbDamageType(verb, static_cast<size_t>(youFor - verb));
                *out = result;
                return true;
            }
        }

        // "With Acid Streak I you drain 12 points of stamina from Drudge."
        if (StartsWith(body, "With ")) {
            const char* drain = strstr(body, " you drain ");
            const char* amountEnd = nullptr;
            if (drain && ParseAmount(drain + 11, &amountEnd, &result.amount)
                && StartsWith(amountEnd, " points of ")) {
                const char* from = strstr(amountEnd, " from ");
                if (from && CopyRange(from + 6, body + strlen(body), result.name, sizeof(result.name))) {
                    result.outgoing = true;
                    result.vital = DrainedVital(amountEnd + 11);
                    *out = result;
                    return true;
                }
            }
        }

        // "Drudge casts Mana Drain I and drains 12 points of your mana."
        const char* casts = strstr(body, " casts ");
        if (casts) {
            const char* drain = strstr(casts + 7, " and drains ");
            const char* amountEnd = nullptr;
            if (drain && ParseAmount(drain + 12, &amountEnd, &result.amount)
                && StartsWith(amountEnd, " points of your ")
                && CopyRange(body, casts, result.name, sizeof(result.name))) {
                result.vital = DrainedVital(amountEnd + 16);
                *out = result;
                return true;
            }
        }

        // A resisted hostile spell is the magic equivalent of an incoming evasion.
        const char* resist = "You resist the spell cast by ";
        if (StartsWith(body, resist)
            && CopyRange(body + strlen(resist), body + strlen(body), result.name, sizeof(result.name))) {
            result.evasion = true;
            *out = result;
            return true;
        }
        return false;
    }

    // A resisted spell has retail's own line ("You resist the spell cast by X"), so its evasion
    // record carries that line verbatim as prose (EVASION | TEXT, no name) rather than a name for
    // Chat to compose (v114, #2174). False for any other parse: those publish a structured record.
    inline bool BuildResistEvent(const char* text, const AcMagicCombatText& parsed, AcUiEvent* out) {
        static_assert(AC_UI_SYSTEM_TEXT_MAX <= AC_UI_COMBAT_TEXT_MAX,
            "a parsed Magic line must fit the combat text whole");
        if (!text || !out || !parsed.evasion) return false;
        size_t length = strlen(text);
        if (length == 0) return false;
        if (length >= AC_UI_COMBAT_TEXT_MAX) length = AC_UI_COMBAT_TEXT_MAX - 1;
        AcUiEvent ev{};
        ev.type = AC_UI_EVENT_COMBAT;
        ev.flags = AC_UI_COMBAT_EVASION | AC_UI_COMBAT_TEXT;
        ev.u.combat.hit_part = -1;
        memcpy(ev.u.combat.text, text, length);
        ev.u.combat.text[length] = 0;
        *out = ev;
        return true;
    }
}
