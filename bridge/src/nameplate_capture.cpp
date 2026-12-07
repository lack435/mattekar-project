// nameplate_capture.cpp -- the v128 nameplate roster (#2340): creatures near the player with
// name, distance and the client's own relation, published beyond the radar's range.
//
// Proven first in re/tools/frida/nameplate_relation_probe.js (prologues, classes, stability and
// how far the client keeps creatures; re/offsets/radar.md "Nameplate roster"). Every client call here is a
// read-only query made on the render thread. Each is prologue-checked once per session: a
// mismatch turns that call off for the session, it never runs on a stale address.

#include <windows.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "nameplate_capture.h"
#include "nameplate_policy.h"

static const uint32_t SMARTBOX_RVA = 0x43DA58;            // SmartBox* global
static const uint32_t TO_PLAYER_RVA = 0x052DE0;           // SmartBox::convert_to_player_space
static const uint32_t GET_COMBAT_SYSTEM_RVA = 0x16B210;   // cdecl ClientCombatSystem*()
static const uint32_t OBJECT_IS_ATTACKABLE_RVA = 0x16B340; // thiscall bool(this, uint iid), ret 4
static const uint32_t GET_OBJECT_NAME_RVA = 0x18F510;     // thiscall char*(weenie, NameType, int)

static const uint32_t PHYS_POSITION_CELL = 0x4C; // CPhysicsObj position objcell id
static const uint32_t PHYS_CELL = 0x90;          // CPhysicsObj* cell (retail's DrawObjects guard)
static const uint32_t PHYS_WEENIE = 300;         // CPhysicsObj -> ACCWeenieObject*
static const uint32_t WEENIE_IID = 0x08;
static const uint32_t WEENIE_BITFIELD = 0x100;   // PublicWeenieDesc._bitfield
static const uint32_t WEENIE_RADAR_ENUM = 0x108; // PublicWeenieDesc._radar_enum
static const uint32_t BITFIELD_PLAYER = 0x8;     // ACCWeenieObject::IsPlayer: _bitfield >> 3 & 1

// The live 2015 client's first bytes, read by the probe (2026-10-03). GetCombatSystem is
// `mov eax, [0x87166c]; ret`; ObjectIsAttackable reads its iid from [esp+4] and returns `ret 4`.
static const uint8_t GET_COMBAT_SYSTEM_PROLOGUE[] = {0xA1, 0x6C, 0x16, 0x87, 0x00, 0xC3};
// convert_to_player_space: `mov ecx, [ecx+0xf8]` (SmartBox.player) ... `sub esp, 0x18`.
static const uint8_t TO_PLAYER_PROLOGUE[] = {
    0x8B, 0x89, 0xF8, 0x00, 0x00, 0x00, 0x83, 0xEC, 0x18, 0x85, 0xC9, 0x74, 0x12, 0x8B, 0x44, 0x24};
static const uint8_t OBJECT_IS_ATTACKABLE_PROLOGUE[] = {
    0x8B, 0x4C, 0x24, 0x04, 0x85, 0xC9, 0x74, 0x17, 0xA1, 0x58, 0xDA, 0x83, 0x00, 0x85, 0xC0, 0x74};
static const uint8_t GET_OBJECT_NAME_PROLOGUE[] = {
    0x83, 0xEC, 0x0C, 0x8B, 0x44, 0x24, 0x14, 0x85, 0xC0, 0x53, 0x55, 0x56, 0x8B, 0xF1, 0x57, 0x89};

using ToPlayerFn = int(__thiscall*)(void*, void*, AcVec3*);
using GetCombatSystemFn = void*(__cdecl*)();
using ObjectIsAttackableFn = bool(__thiscall*)(void*, uint32_t);
using GetObjectNameFn = const char*(__thiscall*)(void*, int, int);

// 0 unchecked, 1 matched, -1 mismatched (off for the session).
static int g_relationCallsState = 0;
static int g_nameCallState = 0;
static int g_toPlayerCallState = 0;
static AcNameplateCandidate g_candidates[AC_BRIDGE_MAX_OBJECTS];

static bool PrologueMatches(uintptr_t address, const uint8_t* expected, size_t size)
{
    __try {
        return memcmp(reinterpret_cast<const void*>(address), expected, size) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void CheckPrologues(uintptr_t base)
{
    if (g_relationCallsState == 0) {
        const bool matched =
            PrologueMatches(base + GET_COMBAT_SYSTEM_RVA, GET_COMBAT_SYSTEM_PROLOGUE,
                sizeof(GET_COMBAT_SYSTEM_PROLOGUE)) &&
            PrologueMatches(base + OBJECT_IS_ATTACKABLE_RVA, OBJECT_IS_ATTACKABLE_PROLOGUE,
                sizeof(OBJECT_IS_ATTACKABLE_PROLOGUE));
        g_relationCallsState = matched ? 1 : -1;
    }
    if (g_toPlayerCallState == 0) {
        g_toPlayerCallState = PrologueMatches(base + TO_PLAYER_RVA, TO_PLAYER_PROLOGUE,
            sizeof(TO_PLAYER_PROLOGUE)) ? 1 : -1;
    }
    if (g_nameCallState == 0) {
        g_nameCallState = PrologueMatches(base + GET_OBJECT_NAME_RVA, GET_OBJECT_NAME_PROLOGUE,
            sizeof(GET_OBJECT_NAME_PROLOGUE)) ? 1 : -1;
    }
}

static uint32_t U32(uintptr_t address)
{
    return *reinterpret_cast<const uint32_t*>(address);
}

// One object's eligibility and distance. A fault drops only this object.
static bool MeasureCandidate(void* smartBox, ToPlayerFn toPlayer, const AcObject& object,
    uintptr_t physics, AcNameplateCandidate* out)
{
    __try {
        if (!physics || !U32(physics + PHYS_POSITION_CELL) || !U32(physics + PHYS_CELL)) {
            return false;
        }
        const uintptr_t weenie = U32(physics + PHYS_WEENIE);
        if (!weenie || U32(weenie + WEENIE_IID) != object.object_id ||
            !AcNameplateRadarShowable(static_cast<int32_t>(U32(weenie + WEENIE_RADAR_ENUM)))) {
            return false;
        }
        AcVec3 relative{};
        if (!toPlayer(smartBox, reinterpret_cast<void*>(physics), &relative) ||
            !_finite(relative.x) || !_finite(relative.y) || !_finite(relative.z)) {
            return false;
        }
        out->object_id = object.object_id;
        out->distance = sqrtf(relative.x * relative.x + relative.y * relative.y +
            relative.z * relative.z);
        out->physics = physics;
        out->weenie = weenie;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

static void* ReadSmartBox(uintptr_t base)
{
    __try {
        return *reinterpret_cast<void**>(base + SMARTBOX_RVA);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

static void* ReadCombatSystem(uintptr_t base)
{
    __try {
        return reinterpret_cast<GetCombatSystemFn>(base + GET_COMBAT_SYSTEM_RVA)();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

// The relation of one entry. A fault leaves the entry without RELATION_VALID.
static uint32_t ReadRelation(uintptr_t base, void* combatSystem, const AcNameplateCandidate& candidate)
{
    __try {
        const ObjectIsAttackableFn objectIsAttackable =
            reinterpret_cast<ObjectIsAttackableFn>(base + OBJECT_IS_ATTACKABLE_RVA);
        const bool attackable = objectIsAttackable(combatSystem, candidate.object_id);
        const bool player = (U32(candidate.weenie + WEENIE_BITFIELD) & BITFIELD_PLAYER) != 0u;
        return AcNameplateRelationFlags(attackable, player);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0u;
    }
}

// The display name of one entry. GetObjectName returns one shared static buffer, so copy now.
static bool ReadName(uintptr_t base, const AcNameplateCandidate& candidate, char* out)
{
    __try {
        const GetObjectNameFn getObjectName = reinterpret_cast<GetObjectNameFn>(base + GET_OBJECT_NAME_RVA);
        const char* name = getObjectName(reinterpret_cast<void*>(candidate.weenie), 0, 0);
        if (!name) {
            out[0] = 0;
            return false;
        }
        AcNameplateCopyName(name, out, AC_NAMEPLATE_NAME_MAX);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out[0] = 0;
        return false;
    }
}

void AcBridge_CaptureNameplates(uintptr_t moduleBase, const uintptr_t* physicsNodes,
    const AcObject* objects, uint32_t count, bool inWorld, AcNameplateFrame* out)
{
    if (!out) {
        return;
    }
    out->count = 0;
    out->flags = 0;
    out->candidate_count = 0;
    out->max_range = AC_NAMEPLATE_MAX_RANGE_METERS;
    out->_reserved[0] = 0;
    out->_reserved[1] = 0;
    if (!inWorld || !moduleBase || !physicsNodes || !objects) {
        return;
    }
    void* smartBox = ReadSmartBox(moduleBase);
    if (!smartBox) {
        return;
    }
    CheckPrologues(moduleBase);
    if (g_toPlayerCallState != 1) {
        return; // no trusted distance: publish no roster rather than an unmeasured one
    }
    const ToPlayerFn toPlayer = reinterpret_cast<ToPlayerFn>(moduleBase + TO_PLAYER_RVA);

    uint32_t measured = 0;
    const uint32_t limit = count < AC_BRIDGE_MAX_OBJECTS ? count : AC_BRIDGE_MAX_OBJECTS;
    for (uint32_t i = 0; i < limit; ++i) {
        const AcObject& object = objects[i];
        // The world walk's own classification: a creature, never the local player, placed in a cell.
        if ((object.flags & AC_OBJ_IS_CREATURE) == 0u || (object.flags & AC_OBJ_IS_PLAYER) != 0u ||
            object.cell_id == 0u) {
            continue;
        }
        if (MeasureCandidate(smartBox, toPlayer, object, physicsNodes[i], &g_candidates[measured])) {
            ++measured;
        }
    }

    uint32_t inRange = 0;
    const uint32_t kept = AcNameplateSelectNearest(g_candidates, measured,
        AC_NAMEPLATE_MAX_RANGE_METERS, AC_NAMEPLATE_MAX_ENTRIES, &inRange);
    void* combatSystem = g_relationCallsState == 1 ? ReadCombatSystem(moduleBase) : nullptr;
    for (uint32_t i = 0; i < kept; ++i) {
        const AcNameplateCandidate& candidate = g_candidates[i];
        AcNameplateEntry& entry = out->entries[i];
        entry.object_id = candidate.object_id;
        entry.distance = candidate.distance;
        entry._reserved = 0;
        entry.flags = combatSystem ? ReadRelation(moduleBase, combatSystem, candidate) : 0u;
        entry.name[0] = 0;
        if (g_nameCallState == 1 && ReadName(moduleBase, candidate, entry.name)) {
            entry.flags |= AC_NAMEPLATE_NAME_VALID;
        }
    }
    out->count = kept;
    out->candidate_count = inRange;
    out->flags = AC_NAMEPLATE_FRAME_VALID | (inRange > kept ? AC_NAMEPLATE_FRAME_TRUNCATED : 0u);
}
