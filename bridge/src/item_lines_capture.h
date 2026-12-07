#pragma once

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include "ac_bridge_protocol.h"
#include "hook_profile.h"
#include "item_examine_capture.h"
#include "object_walk.h"

// v164 (#4641): the rest of what retail's item examine panel shows, read from the same AppraisalProfile as the
// examine and use records and gated as ItemExamineUI gates each line (static disassembly of the 2015 client;
// re/offsets/item-examine-panel.md "The v164 lines"):
//   ShowWeaponAndArmorData 0x4B1780: ammunition (0x4B20A2), missile range (0x4B1EE3), a weapon's elemental damage
//     bonus (0x4B1CE2); its shield lines read int 28 and the player's Shield skill, which the reader has.
//   ShowTinkeringInfo 0x4B164D: a salvage's "Salvaged from %d items."
//   ShowItemLevelInfo 0x4B4494: the cloak line.
//   ShowActivationRequirements 0x4B3910: Allegiance Rank, heritage, attribute and vital, then the activator line.
//   ShowWieldRequirements 0x4B0051: the allowed wielder.
// A hook reads its hook profile's valid locations and ammunition type in place of the weenie's (hook_profile.h).
static const uint32_t ITEM_LINES_PROFILE_SUCCESS = 0x04;  // AppraisalProfile success flag (the activation gate)
static const uint32_t ITEM_LINES_PROFILE_WEAPON = 0x10;   // AppraisalProfile -> weapon profile
static const uint32_t ITEM_LINES_WEAPON_MAX_VELOCITY = 0x30;  // double
static const uint32_t ITEM_LINES_WEAPON_VELOCITY_ESTIMATED = 0x40;  // int
static const uint32_t ITEM_LINES_MISSILE_WEAPON = 0x400000;  // EquipMask
static const uint32_t ITEM_LINES_RANGED_LOCATIONS = 0x2500000;  // the range block's own location test
static const uint32_t ITEM_LINES_HERITAGE_NAME_RVA = 0x1B57C0;   // cdecl(int, PStringBase<char>*) -> int
static const uint32_t ITEM_LINES_ATTRIBUTE_NAME_RVA = 0x1C97E0;  // cdecl(int, PStringBase<char>*) -> bool
static const uint32_t ITEM_LINES_VITAL_NAME_RVA = 0x1C9880;      // cdecl(int, PStringBase<char>*) -> bool

// The client names an id through one of its name helpers (InqSkillName's convention: the caller hands an empty
// PString it then releases). False, with out empty, when the helper did not name it. A helper that returns int is
// tested whole, one that returns bool by its low byte.
template <typename ResultType>
static bool ReadClientName(uintptr_t base, uint32_t rva, int32_t id, char* out, uint32_t capacity)
{
    using Name = ResultType(__cdecl*)(int32_t, uintptr_t*);
    out[0] = '\0';
    volatile LONG seed[2] = { 0, 0x40000000 };
    uintptr_t buffer = reinterpret_cast<uintptr_t>(seed);
    bool named = false;
    __try {
        named = reinterpret_cast<Name>(base + rva)(id, &buffer) != 0;
        if (named && buffer != reinterpret_cast<uintptr_t>(seed)) {
            CopyExamineString(buffer, out, capacity);
        } else {
            named = false;
        }
    } __finally {
        if (buffer != reinterpret_cast<uintptr_t>(seed)) {
            ReleaseExamineString(buffer);
        }
    }
    return named && out[0] != '\0';
}

// The record only keeps its own present bits: ReadExamineString marks a scratch examine record.
static void ReadItemLinesString(void* profile, uintptr_t base, uint32_t ordinal, uint32_t bit, char* out,
    uint32_t capacity, AcItemLinesRecord* record)
{
    AcItemExamineRecord scratch{};
    ReadExamineString(profile, base, ordinal, 1u, out, capacity, &scratch);
    if (scratch.present & 1u) {
        record->present |= bit;
    }
    if (scratch.truncated & 1u) {
        record->truncated |= bit;
    }
}

static void FillItemLines(uint32_t iid, void* profile, AcItemLinesRecord* record)
{
    *record = AcItemLinesRecord{};
    record->iid = iid;
    if (!profile) {
        return;
    }
    uint32_t validLocations = 0;
    int32_t ammoType = 0;
    bool bEquip = AcBridge_ReadWeenieEquip(iid, &validLocations, &ammoType);
    AcHookProfile hook;
    const bool bHook = ReadHookProfile(iid, profile, &hook);
    if (hook.bFaulted) {
        return;
    }
    if (bHook) {
        validLocations = hook.validLocations;
        ammoType = hook.ammoType;
        bEquip = true;
    }
    __try {
        const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
        using InquireInt = int(__thiscall*)(void*, uint32_t, int32_t*);
        const InquireInt integer = reinterpret_cast<InquireInt>(base + 0x1B48E0);
        const InquireInt boolean = reinterpret_cast<InquireInt>(base + 0x1B4940);
        const uintptr_t profileAddress = reinterpret_cast<uintptr_t>(profile);
        const bool bSuccess = *reinterpret_cast<const int32_t*>(profileAddress + ITEM_LINES_PROFILE_SUCCESS) != 0;
        int32_t value = 0, other = 0;

        if (bEquip) {
            record->valid_locations = validLocations;
            record->ammo_type = ammoType;
            record->present |= AC_ITEM_LINES_EQUIP;
        }
        // The range: a missile weapon's profile, inside the block retail enters for ranged locations.
        const uintptr_t weapon = *reinterpret_cast<const uintptr_t*>(profileAddress + ITEM_LINES_PROFILE_WEAPON);
        if (bEquip && weapon && (validLocations & ITEM_LINES_RANGED_LOCATIONS) != 0 &&
            (validLocations & ITEM_LINES_MISSILE_WEAPON) != 0) {
            record->max_velocity = *reinterpret_cast<const double*>(weapon + ITEM_LINES_WEAPON_MAX_VELOCITY);
            record->velocity_estimated = *reinterpret_cast<const int32_t*>(weapon + ITEM_LINES_WEAPON_VELOCITY_ESTIMATED);
            record->present |= AC_ITEM_LINES_RANGE;
        }
        value = 0;
        integer(profile, 204, &value);
        if (value > 0) {
            record->elemental_damage_bonus = value;
            record->present |= AC_ITEM_LINES_ELEMENTAL_BONUS;
        }
        if (integer(profile, 105, &other) && integer(profile, 170, &value)) {
            record->salvaged_count = value;
            record->present |= AC_ITEM_LINES_SALVAGED;
        }
        if (integer(profile, 352, &value) && value == 2) {
            record->present |= AC_ITEM_LINES_CLOAK;
        }
        // ShowActivationRequirements runs only for a successful appraisal; a piece the client cannot name is dropped.
        if (bSuccess) {
            if (integer(profile, 110, &value) && value >= 1) {
                record->allegiance_rank = value;
                record->present |= AC_ITEM_LINES_ALLEGIANCE_RANK;
            }
            if (integer(profile, 188, &value) && value != 0 &&
                ReadClientName<int>(base, ITEM_LINES_HERITAGE_NAME_RVA, value, record->heritage_name,
                    sizeof(record->heritage_name))) {
                record->heritage = value;
                record->present |= AC_ITEM_LINES_HERITAGE;
            }
            if (integer(profile, 258, &other) && other > 0 && integer(profile, 257, &value) &&
                ReadClientName<bool>(base, ITEM_LINES_ATTRIBUTE_NAME_RVA, value, record->attribute_name,
                    sizeof(record->attribute_name))) {
                record->attribute = value;
                record->attribute_level = other;
                record->present |= AC_ITEM_LINES_ATTRIBUTE;
            }
            if (integer(profile, 260, &other) && other > 0 && integer(profile, 259, &value) &&
                ReadClientName<bool>(base, ITEM_LINES_VITAL_NAME_RVA, value, record->vital_name,
                    sizeof(record->vital_name))) {
                record->vital = value;
                record->vital_level = other;
                record->present |= AC_ITEM_LINES_VITAL;
            }
            if (boolean(profile, 94, &value) && value == 1) {
                record->present |= AC_ITEM_LINES_ALLOWED_ACTIVATOR;
            }
        }
        if (boolean(profile, 85, &value) && value == 1) {
            record->present |= AC_ITEM_LINES_ALLOWED_WIELDER;
        }
        if ((record->present & (AC_ITEM_LINES_ALLOWED_WIELDER | AC_ITEM_LINES_ALLOWED_ACTIVATOR)) != 0) {
            ReadItemLinesString(profile, base, 25, AC_ITEM_LINES_ALLOWED_NAME, record->allowed_name,
                sizeof(record->allowed_name), record);
        }
        record->present |= AC_ITEM_LINES_READ;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Preserve completed fields; the record stays unread, so a reader shows none of it.
    }
}
