#pragma once

#include "ac_bridge_protocol.h"

// CreatureAppraisalProfile::InqAttribute (RVA 0x1B6E30), verified live.
// The native order puts Quickness before Coordination. Zero means unavailable,
// as in the client's query; consumers show that row as "???", as retail does. Read under the
// caller's SEH while the profile is alive, and publish the flag only after all
// six reads complete. See re/offsets/ui-semantic-events.md.
static inline void AcBridge_CopyCreatureAttributes(const void* Profile, AcUiAppraisal& Out)
{
    if (!Profile || !(Out.flags & AC_APPRAISAL_SUCCESS)) {
        return;
    }
    const uint32_t* Words = static_cast<const uint32_t*>(Profile);
    const uint32_t Strength = Words[1];
    const uint32_t Endurance = Words[2];
    const uint32_t Quickness = Words[3];
    const uint32_t Coordination = Words[4];
    const uint32_t Focus = Words[5];
    const uint32_t Self = Words[6];
    Out.creature_strength = Strength;
    Out.creature_endurance = Endurance;
    Out.creature_coordination = Coordination;
    Out.creature_quickness = Quickness;
    Out.creature_focus = Focus;
    Out.creature_self = Self;
    Out.flags |= AC_APPRAISAL_HAS_CREATURE_ATTRIBUTES;
}
