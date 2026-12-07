#pragma once

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include "ac_bridge_protocol.h"
#include "hook_profile.h"
#include "item_examine_capture.h"
#include "object_walk.h"

// v157 (#3832): what retail's item examine panel shows of an item's use, read from the same
// AppraisalProfile as the examine record and gated as ItemExamineUI gates each line (ShowUsage
// 0x4AFFD0, ShowLevelLimitInfo 0x4B2FC0, ShowUsageLimitInfo 0x4B3110, 0x4B2B20 boosts, 0x4B2C40
// healing kits, 0x4B2D20 capacity and pages, 0x4B2E30 locks, 0x4B3FA0 mana stones, 0x4B40C0 keys
// and uses, ShowCraftsman 0x4B1440; re/offsets/item-examine-panel.md "Use lines"). A hook adds its hook
// profile's healer and lockpick flags to the weenie's, as retail asks both (hook_profile.h).
static const uint32_t ITEM_USE_HEALER_BIT = 0x10000;   // PublicWeenieDesc._bitfield
static const uint32_t ITEM_USE_LOCKPICK_BIT = 0x20000;
static const uint32_t ITEM_USE_PROFILE_SUCCESS = 0x04;  // AppraisalProfile success flag
static const uint32_t ITEM_USE_PROFILE_SPELLBOOK = 0x30;
static const uint32_t ITEM_USE_TYPE_PORTAL = 0x10000;  // ITEM_TYPE TYPE_PORTAL

// SkillSystem::InqSkillName (RVA 0x1C96C0), cdecl(skill id, PStringBase<char>*) -> bool, as the panel
// names a use requirement's skill; "Unknown Skill" when it cannot, as the panel does.
static void ReadItemUseSkillName(uintptr_t base, int32_t skill, char* out)
{
    using Name = bool(__cdecl*)(int32_t, uintptr_t*);
    volatile LONG seed[2] = { 0, 0x40000000 };
    uintptr_t buffer = reinterpret_cast<uintptr_t>(seed);
    bool known = false;
    __try {
        known = reinterpret_cast<Name>(base + 0x1C96C0)(skill, &buffer);
        if (known && buffer != reinterpret_cast<uintptr_t>(seed)) {
            CopyExamineString(buffer, out, AC_ITEM_USE_NAME_MAX);
        } else {
            known = false;
        }
    } __finally {
        if (buffer != reinterpret_cast<uintptr_t>(seed)) {
            ReleaseExamineString(buffer);
        }
    }
    if (!known) {
        strcpy_s(out, AC_ITEM_USE_NAME_MAX, "Unknown Skill");
    }
}

// The use record only keeps its own present bits: ReadExamineString marks a scratch examine record.
static void ReadItemUseString(void* profile, uintptr_t base, uint32_t ordinal, uint32_t bit, char* out,
    uint32_t capacity, AcItemUseRecord* record)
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

static int32_t ItemUsePercent(double value)
{
    // Retail prints _ftol(value * 100): truncated toward zero.
    const double scaled = value * 100.0;
    return scaled >= 2147483647.0 ? 2147483647 : scaled <= -2147483648.0 ? (-2147483647 - 1) : static_cast<int32_t>(scaled);
}

static void FillItemUse(uint32_t iid, void* profile, AcItemUseRecord* record)
{
    *record = AcItemUseRecord{};
    record->iid = iid;
    if (!profile) {
        return;
    }
    uint32_t bitfield = 0;
    AcBridge_ReadWeenieBitfield(iid, &bitfield);
    AcHookProfile hook;
    const bool bHook = ReadHookProfile(iid, profile, &hook);
    if (hook.bFaulted) {
        return;
    }
    if (bHook) {
        bitfield |= (hook.flags & HOOK_PROFILE_HEALER) != 0 ? ITEM_USE_HEALER_BIT : 0u;
        bitfield |= (hook.flags & HOOK_PROFILE_LOCKPICK) != 0 ? ITEM_USE_LOCKPICK_BIT : 0u;
    }
    const bool bHealer = (bitfield & ITEM_USE_HEALER_BIT) != 0;
    int32_t itemsCapacity = 0, containersCapacity = 0;
    AcBridge_ReadWeenieCapacity(iid, &itemsCapacity, &containersCapacity);
    uint32_t itemType = 0;
    AcBridge_ReadWeenieIdentity(iid, &itemType, nullptr, 0);
    __try {
        const uintptr_t base = reinterpret_cast<uintptr_t>(AcClientModule());
        using InquireInt = int(__thiscall*)(void*, uint32_t, int32_t*);
        using InquireFloat = int(__thiscall*)(void*, uint32_t, double*);
        const InquireInt integer = reinterpret_cast<InquireInt>(base + 0x1B48E0);
        const InquireInt boolean = reinterpret_cast<InquireInt>(base + 0x1B4940);
        const InquireFloat floating = reinterpret_cast<InquireFloat>(base + 0x1B4970);
        const uintptr_t profileAddress = reinterpret_cast<uintptr_t>(profile);
        int32_t value = 0, other = 0;
        double number = 0.0;

        ReadItemUseString(profile, base, 14, AC_ITEM_USE_TEXT, record->use_text, sizeof(record->use_text), record);
        if (integer(profile, 86, &value) && value > 0) {
            record->min_level = value;
            record->present |= AC_ITEM_USE_MIN_LEVEL;
        }
        if (integer(profile, 87, &value) && value > 0) {
            record->max_level = value;
            record->present |= AC_ITEM_USE_MAX_LEVEL;
        }
        ReadItemUseString(profile, base, 38, AC_ITEM_USE_DESTINATION, record->destination,
            sizeof(record->destination), record);
        if (integer(profile, 369, &value) && value > 0) {
            record->use_level = value;
            record->present |= AC_ITEM_USE_LEVEL;
        }
        if (integer(profile, 366, &value) && value != 0 && integer(profile, 367, &other) && other != 0) {
            record->use_skill = value;
            record->use_skill_level = other;
            ReadItemUseSkillName(base, value, record->use_skill_name);
            record->present |= AC_ITEM_USE_SKILL;
        }
        if (integer(profile, 368, &value) && value != 0) {
            record->specialized_skill = value;
            ReadItemUseSkillName(base, value, record->specialized_skill_name);
            record->present |= AC_ITEM_USE_SPECIALIZED;
        }
        // A healer's int 90 is its skill bonus; anything else's, with int 89, what it restores.
        if (bHealer) {
            if (integer(profile, 90, &value)) {
                record->boost_value = value;
                record->present |= AC_ITEM_USE_HEALING_BONUS;
            }
            if (floating(profile, 100, &number)) {
                record->restoration_percent = ItemUsePercent(number);
                record->present |= AC_ITEM_USE_RESTORATION;
            }
        } else if (integer(profile, 90, &value) && integer(profile, 89, &other) &&
                   (other == 2 || other == 4 || other == 6)) {
            record->boost_value = value;
            record->booster_vital = other;
            record->present |= AC_ITEM_USE_BOOST;
        }
        // A hook holding an item (its appraisal carries a hook profile) shows that item, not its own room.
        if ((itemsCapacity > 0 || containersCapacity > 0) && !(bHook && hook.bPresent)) {
            record->items_capacity = itemsCapacity;
            record->containers_capacity = containersCapacity;
            record->present |= AC_ITEM_USE_CAPACITY;
        }
        if (integer(profile, 175, &other) && integer(profile, 174, &value)) {
            record->pages_used = value;
            record->pages_max = other;
            record->present |= AC_ITEM_USE_PAGES;
        }
        if (boolean(profile, 3, &value)) {
            record->locked = value ? 1 : 0;
            record->present |= AC_ITEM_USE_LOCK;
        }
        if (integer(profile, 38, &value)) {
            record->lock_resistance = value;
            record->present |= AC_ITEM_USE_LOCK_RESISTANCE;
        }
        if (integer(profile, 173, &value)) {
            record->lockpick_chance = value;
            record->present |= AC_ITEM_USE_LOCKPICK_CHANCE;
        }
        // The mana stone lines only on an appraisal without a spell book.
        if (*reinterpret_cast<const uintptr_t*>(profileAddress + ITEM_USE_PROFILE_SPELLBOOK) == 0) {
            if (integer(profile, 107, &value)) {
                record->stored_mana = value;
                record->present |= AC_ITEM_USE_STORED_MANA;
            }
            if (floating(profile, 87, &number)) {
                record->efficiency_percent = ItemUsePercent(number);
                record->present |= AC_ITEM_USE_EFFICIENCY;
            }
            if (floating(profile, 137, &number)) {
                record->destroy_percent = ItemUsePercent(number);
                record->present |= AC_ITEM_USE_DESTROY_CHANCE;
            }
        }
        if (integer(profile, 193, &value)) {
            record->keys = value;
            record->present |= AC_ITEM_USE_KEYS;
        }
        value = 0;
        boolean(profile, 63, &value);
        if (value) {
            record->present |= AC_ITEM_USE_UNLIMITED;
        } else if (integer(profile, 92, &value)) {
            record->structure = value;
            record->present |= AC_ITEM_USE_STRUCTURE;
        } else if (*reinterpret_cast<const int32_t*>(profileAddress + ITEM_USE_PROFILE_SUCCESS) == 0 &&
                   (bitfield & (ITEM_USE_HEALER_BIT | ITEM_USE_LOCKPICK_BIT)) != 0) {
            record->present |= AC_ITEM_USE_UNKNOWN_USES;
        }
        // v163: the portal lines (0x4B7BC9) print each bit of int 111 whenever the appraisal has it; the
        // bridge also asks for a portal (TYPE_PORTAL), since UE words a zero mask as a closed portal. The
        // lifespan line (0x4B75B0) needs ints 267, 98 and 268, and a negative 268 says it disintegrates.
        if ((itemType & ITEM_USE_TYPE_PORTAL) != 0 && integer(profile, 111, &value)) {
            record->portal_bitmask = static_cast<uint32_t>(value);
            record->present |= AC_ITEM_USE_PORTAL;
        }
        if (integer(profile, 267, &other) && integer(profile, 98, &other) && integer(profile, 268, &value)) {
            record->remaining_lifespan = value;
            record->present |= AC_ITEM_USE_LIFESPAN;
        }
        int32_t hideWielder = 0, hideActivator = 0;
        const bool bHidden = (boolean(profile, 85, &hideWielder) && hideWielder) ||
            (boolean(profile, 94, &hideActivator) && hideActivator);
        if (!bHidden) {
            ReadItemUseString(profile, base, 25, AC_ITEM_USE_CRAFTSMAN, record->craftsman, sizeof(record->craftsman),
                record);
        }
        record->present |= AC_ITEM_USE_READ;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Preserve completed fields; the record stays unread, so a reader shows none of it.
    }
}
