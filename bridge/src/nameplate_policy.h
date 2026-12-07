#pragma once

#include <math.h>
#include <stdint.h>
#include <algorithm>
#include "ac_bridge_protocol.h"

// Pure rules behind the v128 nameplate roster (#2340); nameplate_capture.cpp reads the client
// and these decide what is published. Kept free of client memory so bridge/tests can run them.

// One creature the world walk measured this frame: its physics and weenie pointers stay inside
// the bridge (they are only dereferenced again on the same render-thread pass).
struct AcNameplateCandidate {
    uint32_t object_id = 0;
    float distance = 0.0f;
    uintptr_t physics = 0;
    uintptr_t weenie = 0;
};

// ACCWeenieObject::InqShowableOnRadar: radar behaviors ShowMovement (2), ShowAttacking (3) and
// ShowAlways (4) pass; Undef (0) and ShowNever (1) do not (re/offsets/radar.md). Creature-typed
// props (forges, exploration markers) carry 0 and never get a plate.
static inline bool AcNameplateRadarShowable(int32_t radarBehavior)
{
    return radarBehavior >= 2 && radarBehavior <= 4;
}

// The entry flags for a successful relation read.
static inline uint32_t AcNameplateRelationFlags(bool attackable, bool player)
{
    return AC_NAMEPLATE_RELATION_VALID | (attackable ? AC_NAMEPLATE_ATTACKABLE : 0u) |
        (player ? AC_NAMEPLATE_PLAYER : 0u);
}

enum class AcNameplateRelation : uint8_t { Unknown, Hostile, Player, Npc };

// The reader's classification (#2340 plan): hostile = attackable (a PK player included);
// player = a player that is not attackable; NPC = a creature that is neither.
static inline AcNameplateRelation AcNameplateClassify(uint32_t entryFlags)
{
    if ((entryFlags & AC_NAMEPLATE_RELATION_VALID) == 0u) {
        return AcNameplateRelation::Unknown;
    }
    if (entryFlags & AC_NAMEPLATE_ATTACKABLE) {
        return AcNameplateRelation::Hostile;
    }
    return (entryFlags & AC_NAMEPLATE_PLAYER) ? AcNameplateRelation::Player : AcNameplateRelation::Npc;
}

// Keep the candidates inside [0, maxRange] (a non-finite distance is dropped), then move the
// nearest `cap` of them to the front sorted by distance (ties by object id, so the order is
// stable frame to frame). Returns how many were kept; *outInRange is how many were in range.
static inline uint32_t AcNameplateSelectNearest(AcNameplateCandidate* candidates, uint32_t count,
    float maxRange, uint32_t cap, uint32_t* outInRange)
{
    uint32_t inRange = 0;
    for (uint32_t i = 0; candidates && i < count; ++i) {
        const float d = candidates[i].distance;
        if (isfinite(d) && d >= 0.0f && d <= maxRange) {
            candidates[inRange++] = candidates[i];
        }
    }
    if (outInRange) {
        *outInRange = inRange;
    }
    const uint32_t kept = inRange < cap ? inRange : cap;
    if (kept == 0u) {
        return 0u;
    }
    std::partial_sort(candidates, candidates + kept, candidates + inRange,
        [](const AcNameplateCandidate& a, const AcNameplateCandidate& b) {
            if (a.distance != b.distance) {
                return a.distance < b.distance;
            }
            return a.object_id < b.object_id;
        });
    return kept;
}

// Copy a client name into a fixed field: at most size-1 bytes, always NUL-terminated.
static inline void AcNameplateCopyName(const char* source, char* out, uint32_t size)
{
    if (!out || size == 0u) {
        return;
    }
    uint32_t i = 0;
    for (; source && i + 1u < size && source[i]; ++i) {
        out[i] = source[i];
    }
    out[i] = 0;
}
