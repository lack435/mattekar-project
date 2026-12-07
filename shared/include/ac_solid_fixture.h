#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

// The object rules both producers of AcObject flags apply (the retail bridge's object walk and the
// native session's world frame), so the two never classify an object differently.
//
// Whether an object is a static world fixture the follow camera collides with (AC_OBJ_SOLID),
// from its CPhysicsObj.state (re/chorizite/enums.md PhysicsState).
//
// A fixture is what does not move and is not passed through: walls, Lifestones, scenery, a
// closed door. It is told apart by what it lacks:
//   * EDGE_SLIDE_PS (0x400000) marks a mover (a player, a creature, an NPC even when it is
//     placed statically in a landblock): it slides along walls as it moves. Verified live:
//     a Lifestone 0x410 and BSP walls 0x10008 lack it; the player 0x400408 and creatures
//     0x600418 carry it.
//   * ETHEREAL_PS (0x4) is pass-through: a portal, most items on the ground, an open door.
//     A non-ethereal item on the ground is not a fixture either: AcFixtureFlags gates it out
//     by its weenie (AcIsItem, v170).
//   * MISSILE_PS (0x40) is something in flight: a spell's projectile, an arrow, a thrown
//     weapon. It has no EDGE_SLIDE and is not ethereal while it flies, so without this bit
//     it read as a fixture, and the Frost Bolt's star (a Setup with a real mesh) stopped the
//     camera as it flew past the player (#4742). Verified live 2026-11-26: Frost Bolt VI in
//     flight published visible|solid before, visible after.
static inline bool AcIsSolidFixture(uint32_t physicsState)
{
    const uint32_t PS_ETHEREAL = 0x4u, PS_MISSILE = 0x40u, PS_EDGE_SLIDE = 0x400000u;
    return (physicsState & (PS_EDGE_SLIDE | PS_ETHEREAL | PS_MISSILE)) == 0u;
}

// Whether an object is a missile (AC_OBJ_IS_MISSILE, v169): MISSILE_PS, in flight or spent and not yet removed.
// Published so a reader can tell it from what lies loose on the ground: while a missile read as a fixture, SOLID
// kept it out of what a player may pick up, and a thrown weapon in the air is an item by its weenie.
static inline bool AcIsMissile(uint32_t physicsState)
{
    const uint32_t PS_MISSILE = 0x40u;
    return (physicsState & PS_MISSILE) != 0u;
}

// Whether an object is an item (AC_OBJ_IS_ITEM, v170): something a player could pick up, by its weenie. It has an
// ITEM_TYPE (re/chorizite/enums.md ItemType), is not a creature (TYPE_CREATURE 0x10: players, monsters and NPCs) and
// is not stuck (PublicWeenieDesc BF_STUCK 0x4: a portal, a lifestone, a chest, a door, a lever, a sign). It is the
// rule the drag off the ground already applies to the world-name answer (FAcWorldNameEntry: an item type, not
// stuck), from the frame, so a reader knows an item before it asks. A missile is one too (an arrow, a thrown
// weapon, a spell's projectile has the item type of its weenie); AC_OBJ_IS_MISSILE tells it from one on the ground.
// Nor is a corpse (BF_CORPSE 0x2000), a container by its type, whatever its stuck bit says: one seen live (a drudge's,
// wcid 21) was stuck, but nothing else keeps it out of what lies loose to pick up, and a player's is a corpse too.
// The caller adds what the weenie does not say: the player and a house hook are never items.
static inline bool AcIsItem(uint32_t itemType, uint32_t weenieBitfield)
{
    const uint32_t ITEM_TYPE_CREATURE = 0x10u, BF_STUCK = 0x4u, BF_CORPSE = 0x2000u;
    return itemType != 0u && (itemType & ITEM_TYPE_CREATURE) == 0u && (weenieBitfield & (BF_STUCK | BF_CORPSE)) == 0u;
}

// The object flags an object's physics state decides: AC_OBJ_SOLID and AC_OBJ_IS_MISSILE, which never go together.
// An item (AcIsItem) is never SOLID: the camera does not meet a dropped sword as a wall, and a reader keeps what is
// solid out of what lies loose to pick up.
static inline uint32_t AcFixtureFlags(uint32_t physicsState, bool bIsItem)
{
    return (!bIsItem && AcIsSolidFixture(physicsState) ? static_cast<uint32_t>(AC_OBJ_SOLID) : 0u) |
        (AcIsMissile(physicsState) ? static_cast<uint32_t>(AC_OBJ_IS_MISSILE) : 0u);
}

// Stable placement does not require a collider. Doors, edge-slide movers, creatures and players
// keep their dynamic presentation even while their world transform is still. A creature the server
// sends without EDGE_SLIDE still moves: settling it as static flips the flag whenever it pauses,
// and a reader that keys identity on the flag rebuilds it each time (#7292).
static inline bool AcIsStaticPlacementCandidate(uint32_t physicsState, uint32_t objectFlags)
{
    return (physicsState & 0x400000u) == 0u &&
        (objectFlags & (AC_OBJ_IS_DOOR | AC_OBJ_IS_CREATURE | AC_OBJ_IS_PLAYER)) == 0u;
}

struct AcStaticPlacementSample {
    uint32_t cell = 0;
    AcVec3 origin{};
    AcQuat rotation{};
    float scale = 1.0f;
    uint64_t stableSinceMs = 0;
    bool initialized = false;

    bool Observe(const AcObject& object, uint64_t nowMs)
    {
        const bool stable = initialized && cell == object.cell_id &&
            memcmp(&origin, &object.origin, sizeof(origin)) == 0 &&
            memcmp(&rotation, &object.rotation, sizeof(rotation)) == 0 &&
            memcmp(&scale, &object.scale, sizeof(scale)) == 0;
        if (!stable || nowMs < stableSinceMs)
        {
            cell = object.cell_id;
            origin = object.origin;
            rotation = object.rotation;
            scale = object.scale;
            stableSinceMs = nowMs;
            initialized = true;
        }
        return stable && nowMs - stableSinceMs >= 500u;
    }
};
