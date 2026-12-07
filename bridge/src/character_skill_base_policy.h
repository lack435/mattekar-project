// character_skill_base_policy.h -- how the published skill base is put together (ADR 0018, #1999).
//
// A skill's base is everything the client's InqSkill (0x593380) adds before the skill's own
// enchantments: the attribute formula, init_level, the level from XP and the augmentation terms.
// The governing attributes stay enchanted, as in the buff split's neutral pass. The client computes
// every part; character_capture.cpp asks for three values:
//   unenchanted        InqSkill(raw = 0) on a copy of the qualities with no enchantment registry
//                      (every term, from the unenchanted attributes)
//   formula_enchanted  InqSkillBaseLevel(raw = 0): the attribute formula, attributes enchanted
//   formula_raw        InqSkillBaseLevel(raw = 1): the attribute formula, attributes unenchanted
// Header-only so bridge/tests can prove the arithmetic without a client.
#pragma once

#include <stdint.h>

// base = unenchanted + (formula_enchanted - formula_raw). An attribute debuff makes the second term
// negative. False when the result is out of range (the caller fails the snapshot).
static inline bool AcCharacterSkillBase(uint32_t unenchanted, uint32_t formula_enchanted,
                                        uint32_t formula_raw, uint32_t* out) {
    const int64_t base = static_cast<int64_t>(unenchanted) +
        static_cast<int64_t>(formula_enchanted) - static_cast<int64_t>(formula_raw);
    if (base < 0 || base > static_cast<int64_t>(UINT32_MAX)) {
        return false;
    }
    *out = static_cast<uint32_t>(base);
    return true;
}
