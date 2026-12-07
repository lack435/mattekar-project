// character_buff_split_policy.h -- the pure rules of the v107 helpful/harmful buff split (#1926).
//
// character_buff_split.cpp runs the client's own stat getters on a scratch copy of the player's
// CACQualities three times per stat kind, each time with an enchantment registry that keeps only
// the nodes these rules accept. Header-only so bridge/tests can prove the rules without a client.
#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

enum AcBuffSplitPass : uint32_t {
    AC_BUFF_SPLIT_PASS_NEUTRAL = 0, // neither side
    AC_BUFF_SPLIT_PASS_HELPFUL = 1, // helpful enchantments only
    AC_BUFF_SPLIT_PASS_HARMFUL = 2, // harmful enchantments and vitae only
    AC_BUFF_SPLIT_PASS_COUNT = 3,
};

enum AcBuffSplitStatKind : uint32_t {
    AC_BUFF_SPLIT_KIND_STAT = 0,  // primaries and vitals: every enchantment splits
    AC_BUFF_SPLIT_KIND_SKILL = 1, // skills: attribute enchantments stay in every pass
    AC_BUFF_SPLIT_KIND_COUNT = 2,
};

// StatMod::type bit 0x1: the enchantment modifies an attribute (a skill's governing attributes).
static const uint32_t AC_BUFF_SPLIT_ATTRIBUTE_MOD = 0x1u;

// The most mult + add nodes the bridge's scratch registry holds. More than this is OVERFLOW.
static const uint32_t AC_BUFF_SPLIT_MAX_NODES = 256u;

// Keep an enchantment-registry node in a pass? `helpful` is the spell's CSpellBase bitfield 0x04.
static inline bool AcBuffSplit_KeepNode(uint32_t kind, uint32_t pass, bool helpful,
                                        uint32_t stat_mod_type) {
    if (kind == AC_BUFF_SPLIT_KIND_SKILL && (stat_mod_type & AC_BUFF_SPLIT_ATTRIBUTE_MOD) != 0u) {
        return true;
    }
    if (pass == AC_BUFF_SPLIT_PASS_HELPFUL) return helpful;
    if (pass == AC_BUFF_SPLIT_PASS_HARMFUL) return !helpful;
    return false;
}

// Vitae is always harmful.
static inline bool AcBuffSplit_KeepVitae(uint32_t pass) {
    return pass == AC_BUFF_SPLIT_PASS_HARMFUL;
}

static inline int32_t AcBuffSplit_Delta(uint32_t side_value, uint32_t neutral_value) {
    const int64_t delta = static_cast<int64_t>(side_value) - static_cast<int64_t>(neutral_value);
    if (delta > INT32_MAX) return INT32_MAX;
    if (delta < INT32_MIN) return INT32_MIN;
    return static_cast<int32_t>(delta);
}

// One stat's record from the three pass values and the published effective value.
static inline void AcBuffSplit_FillRecord(uint32_t id, uint32_t effective_value,
                                          uint32_t neutral_value, uint32_t helpful_value,
                                          uint32_t harmful_value,
                                          AcCharacterBuffSplitRecord* out) {
    out->id = id;
    out->flags = AC_CHARACTER_BUFF_SPLIT_RECORD_VALID;
    out->neutral_value = neutral_value > static_cast<uint32_t>(INT32_MAX)
        ? INT32_MAX : static_cast<int32_t>(neutral_value);
    out->helpful_delta = AcBuffSplit_Delta(helpful_value, neutral_value);
    out->harmful_delta = AcBuffSplit_Delta(harmful_value, neutral_value);
    const int64_t sum = static_cast<int64_t>(neutral_value) + out->helpful_delta +
        out->harmful_delta;
    if (sum == static_cast<int64_t>(effective_value)) {
        out->flags |= AC_CHARACTER_BUFF_SPLIT_RECORD_EXACT;
    }
}

// A stat with no enchantment and no vitae: nothing to split, and no client call is needed.
static inline void AcBuffSplit_FillUnenchanted(uint32_t id, uint32_t effective_value,
                                               AcCharacterBuffSplitRecord* out) {
    AcBuffSplit_FillRecord(id, effective_value, effective_value, effective_value,
                           effective_value, out);
}
