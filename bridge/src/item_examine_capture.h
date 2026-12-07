#pragma once

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>
#include <float.h>
#include "ac_bridge_protocol.h"

// Retail's AppraisalProfile accessors and pure formatting helpers; sources and live
// probes: re/offsets/item-examine-panel.md. No profile or refcounted string escapes.
static bool CopyExamineString(uintptr_t buffer, char* out, uint32_t capacity)
{
    const uint32_t length = *reinterpret_cast<const uint32_t*>(buffer + 8);
    const char* source = reinterpret_cast<const char*>(buffer + 0x14);
    const uint32_t payload = length ? length - 1 : 0;
    const uint32_t count = payload < capacity ? payload : capacity - 1;
    for (uint32_t index = 0; index < count; ++index) {
        const unsigned char value = static_cast<unsigned char>(source[index]);
        out[index] = value < 0x80 ? static_cast<char>(value) : '?';
    }
    out[count] = 0;
    return payload >= capacity;
}

static void ReleaseExamineString(uintptr_t buffer)
{
    if (InterlockedDecrement(reinterpret_cast<volatile LONG*>(buffer + 4)) == 0) {
        void** table = *reinterpret_cast<void***>(buffer);
        reinterpret_cast<void(__thiscall*)(void*, int)>(table[0])(
            reinterpret_cast<void*>(buffer), 1);
    }
}

static void ReadExamineString(void* profile, uintptr_t base, uint32_t ordinal,
    uint32_t bit, char* out, uint32_t capacity, AcItemExamineRecord* record)
{
    using Inquire = int(__thiscall*)(void*, uint32_t, uintptr_t*);
    volatile LONG seed[2] = { 0, 0x40000000 };
    uintptr_t buffer = reinterpret_cast<uintptr_t>(seed);
    __try {
        if (reinterpret_cast<Inquire>(base + 0x1B4A00)(profile, ordinal, &buffer) &&
            buffer != reinterpret_cast<uintptr_t>(seed)) {
            if (CopyExamineString(buffer, out, capacity)) {
                record->truncated |= bit;
            }
            record->present |= bit;
        }
    } __finally {
        if (buffer != reinterpret_cast<uintptr_t>(seed)) {
            ReleaseExamineString(buffer);
        }
    }
}

static bool ReadExamineCreature(uintptr_t base, int32_t type, char* out)
{
    using Describe = int(__cdecl*)(int32_t, uintptr_t*);
    volatile LONG seed[2] = { 0, 0x40000000 };
    uintptr_t buffer = reinterpret_cast<uintptr_t>(seed);
    bool known = false;
    __try {
        known = reinterpret_cast<Describe>(base + 0x1B6A90)(type, &buffer) != 0;
        if (known && buffer != reinterpret_cast<uintptr_t>(seed)) {
            CopyExamineString(buffer, out, AC_ITEM_EXAMINE_NAME_MAX);
        } else {
            known = false;
        }
    } __finally {
        if (buffer != reinterpret_cast<uintptr_t>(seed)) {
            ReleaseExamineString(buffer);
        }
    }
    return known;
}

static void FillItemExamine(uint32_t iid, void* profile, const AcItemDetailRecord& detail,
    AcItemExamineRecord* record)
{
    *record = AcItemExamineRecord{};
    record->iid = iid;
    if (!profile) {
        return;
    }
    __try {
        const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
        using InquireInt = int(__thiscall*)(void*, uint32_t, int32_t*);
        using InquireFloat = int(__thiscall*)(void*, uint32_t, double*);
        using InquireInt64 = int(__thiscall*)(void*, uint32_t, uint64_t*);
        const InquireInt integer = reinterpret_cast<InquireInt>(base + 0x1B48E0);
        const InquireInt boolean = reinterpret_cast<InquireInt>(base + 0x1B4940);
        const InquireInt dataId = reinterpret_cast<InquireInt>(base + 0x1B49A0);
        const InquireFloat floating = reinterpret_cast<InquireFloat>(base + 0x1B4970);
        const InquireInt64 integer64 = reinterpret_cast<InquireInt64>(base + 0x1B4910);
        ReadExamineString(profile, base, 16, AC_ITEM_EXAMINE_DESCRIPTION,
            record->description, sizeof(record->description), record);
        ReadExamineString(profile, base, 39, AC_ITEM_EXAMINE_TINKER,
            record->last_tinkered_by, sizeof(record->last_tinkered_by), record);
        ReadExamineString(profile, base, 40, AC_ITEM_EXAMINE_IMBUER,
            record->imbued_by, sizeof(record->imbued_by), record);
        if (integer(profile, 279, &record->unique_count)) {
            record->present |= AC_ITEM_EXAMINE_UNIQUE;
        }
        if (integer(profile, 292, &record->cleave_count)) {
            record->present |= AC_ITEM_EXAMINE_CLEAVE;
        }
        if (integer(profile, 280, &record->shared_cooldown)) {
            record->present |= AC_ITEM_EXAMINE_SHARED_COOLDOWN;
        }
        if (floating(profile, 167, &record->cooldown_seconds) && _finite(record->cooldown_seconds)) {
            record->present |= AC_ITEM_EXAMINE_COOLDOWN;
        }
        int32_t value = 0;
        if (integer(profile, 166, &value) && ReadExamineCreature(base, value, record->slayer)) {
            if (value == 31) {
                strcpy_s(record->slayer, "Bael'Zharon's Hate");
            } else {
                if (strncat_s(record->slayer, " slayer", _TRUNCATE) == STRUNCATE) {
                    record->truncated |= AC_ITEM_EXAMINE_SLAYER;
                }
            }
            record->present |= AC_ITEM_EXAMINE_SLAYER;
        }
        if (integer(profile, 47, &value) && (value & 0x79E0)) {
            record->special |= AC_ITEM_EXAMINE_MULTI_STRIKE;
        }
        double number = 0.0;
        const uint32_t ordinals[] = {159, 136, 147, 155};
        const uint32_t bits[] = {AC_ITEM_EXAMINE_MAGIC_ABSORBING, AC_ITEM_EXAMINE_CRUSHING_BLOW,
            AC_ITEM_EXAMINE_BITING_STRIKE, AC_ITEM_EXAMINE_ARMOR_CLEAVING};
        for (uint32_t index = 0; index < 4; ++index) {
            // ShowSpecialProperties tests presence, not the magnitude (even zero).
            if (floating(profile, ordinals[index], &number)) {
                record->special |= bits[index];
            }
        }
        if (floating(profile, 157, &number) && integer(profile, 263, &record->resistance_type)) {
            record->special |= AC_ITEM_EXAMINE_RESISTANCE_CLEAVING;
        }
        if (dataId(profile, 55, &value)) {
            record->special |= AC_ITEM_EXAMINE_CAST_ON_STRIKE;
        }
        if (boolean(profile, 130, &value) && value == 1) {
            record->special |= AC_ITEM_EXAMINE_LEFT_TETHER;
        }
        // The panel's property requirement names are a small literal switch; kind 11
        // instead names the creature in difficulty, NOT the property/skill id.
        for (uint32_t index = 0; index < 4; ++index) {
            const uint32_t first = index ? 270 + 3 * (index - 1) : 158;
            int32_t kind = 0, id = 0, difficulty = 0;
            if (!integer(profile, first, &kind) || !integer(profile, first + 1, &id) ||
                !integer(profile, first + 2, &difficulty)) {
                continue;
            }
            char* name = record->requirement_names[index];
            if (kind == 9 || kind == 10) {
                const char* text = id == 287 ? "Standing with the Celestial Hand" :
                    id == 288 ? "Standing with the Eldrytch Web" :
                    id == 289 ? "Standing with the Radiant Blood" : "unknown quality";
                strcpy_s(name, AC_ITEM_EXAMINE_NAME_MAX, text);
            } else if (kind != 11 || !ReadExamineCreature(base, difficulty, name)) {
                continue;
            }
            record->present |= AC_ITEM_EXAMINE_REQUIREMENT_1 << index;
        }
        if (floating(profile, 152, &number) && _finite(number)) {
            using Convert = double(__cdecl*)(double);
            const double converted = reinterpret_cast<Convert>(base + 0x1CA000)(number);
            if (_finite(converted) && converted <= FLT_MAX && converted >= -FLT_MAX) {
                record->player_damage = static_cast<float>(converted);
                record->present |= AC_ITEM_EXAMINE_PLAYER_DAMAGE;
            }
        }
        uint64_t baseXp = 0;
        int32_t maximum = 0, style = 0;
        if ((detail.extra_present_mask & AC_ITEM_DETAIL_EXTRA_ITEM_LEVEL) &&
            integer64(profile, 5, &baseXp) && baseXp && integer(profile, 319, &maximum) && maximum > 0 &&
            integer(profile, 320, &style) && style > 0) {
            // Retail initializes absent earned XP to zero. All three XP configuration
            // getters must succeed before either number is meaningful.
            integer64(profile, 4, &record->total_xp);
            using Threshold = uint64_t(__cdecl*)(int32_t, uint64_t, int32_t, int32_t);
            const int32_t next = detail.item_level < maximum ? detail.item_level + 1 : maximum;
            record->next_level_xp = reinterpret_cast<Threshold>(base + 0x1C90E0)(next, baseXp, maximum, style);
            record->present |= AC_ITEM_EXAMINE_XP;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Preserve completed fields; the rest remain absent.
    }
}
