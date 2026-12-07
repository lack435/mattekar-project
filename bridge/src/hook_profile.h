#pragma once

#include <windows.h>
#include <stdint.h>
#include "object_walk.h"

// #4641: an item on a house hook is appraised through its hook, and the appraisal carries a hook profile for it
// (AppraisalProfile +0xC). Where the examine panel reads the item's own weenie, retail asks first whether the
// weenie is a hook (ACCWeenieObject::IsHook) and then reads the hook profile in its place: the inscribable,
// healer and lockpick flags (IsHookedItemInscribable / Healer / Lockpick, 0x5B4040-0x5B4060), the valid locations
// (0x5B4070, SetAppraiseInfo) and the ammunition type (0x5B4080, ShowWeaponAndArmorData). Each getter answers 0
// when the appraisal has no hook profile; a hook that has one prints no capacity line (0x4B2D3F). re/offsets/item-examine-panel.md "Hooked items".
static const uint32_t HOOK_PROFILE_OFFSET = 0x0C;
static const uint32_t HOOK_PROFILE_FLAGS = 0x04;
static const uint32_t HOOK_PROFILE_VALID_LOCATIONS = 0x08;
static const uint32_t HOOK_PROFILE_AMMO_TYPE = 0x0C;
static const uint32_t HOOK_PROFILE_INSCRIBABLE = 0x1;
static const uint32_t HOOK_PROFILE_HEALER = 0x2;
static const uint32_t HOOK_PROFILE_LOCKPICK = 0x8;

struct AcHookProfile {
    bool bPresent = false;  // the appraisal carries a hook profile (0x526870 on the profile)
    bool bFaulted = false;  // reading it faulted: what retail would show is unknown, so publish none of it
    uint32_t flags = 0;
    uint32_t validLocations = 0;
    int32_t ammoType = 0;
};

// True when iid is a hook, so retail reads out in place of the item's own facts; out is zero when the appraisal
// carries no hook profile, as retail's getters answer. A fault sets bFaulted, and the caller leaves its record
// unread.
static bool ReadHookProfile(uint32_t iid, void* profile, AcHookProfile* out)
{
    *out = AcHookProfile{};
    if (!profile) {
        return false;
    }
    bool bHookFaulted = false;
    const bool bHook = AcBridge_ReadWeenieIsHook(iid, &bHookFaulted);
    if (bHookFaulted) {
        out->bFaulted = true;  // hook or not is unknown
        return false;
    }
    if (!bHook) {
        return false;
    }
    __try {
        const uintptr_t hook =
            *reinterpret_cast<const uintptr_t*>(reinterpret_cast<uintptr_t>(profile) + HOOK_PROFILE_OFFSET);
        if (hook) {
            out->bPresent = true;
            out->flags = *reinterpret_cast<const uint32_t*>(hook + HOOK_PROFILE_FLAGS);
            out->validLocations = *reinterpret_cast<const uint32_t*>(hook + HOOK_PROFILE_VALID_LOCATIONS);
            out->ammoType = *reinterpret_cast<const int32_t*>(hook + HOOK_PROFILE_AMMO_TYPE);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = AcHookProfile{};
        out->bFaulted = true;
    }
    return true;
}
