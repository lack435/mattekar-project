// character_skill_base_policy_test.cpp -- the published skill base's arithmetic (#1999).
#include "character_skill_base_policy.h"

int main() {
    uint32_t base = 0u;

    // No attribute enchantment: the formula is the same both ways, so the base is InqSkill on the
    // registry-less copy (68 is #1999's Melee Defense neutral; the formula value is illustrative).
    if (!AcCharacterSkillBase(68u, 43u, 43u, &base) || base != 68u) return 1;

    // A buffed governing attribute raises the base (the buff split's neutral keeps it too).
    if (!AcCharacterSkillBase(68u, 55u, 43u, &base) || base != 80u) return 2;

    // A debuffed governing attribute lowers it: the formula delta is negative.
    if (!AcCharacterSkillBase(68u, 31u, 43u, &base) || base != 56u) return 3;

    // An untrained skill that needs training: every part is zero.
    if (!AcCharacterSkillBase(0u, 0u, 0u, &base) || base != 0u) return 4;

    // Out of range either way fails the skill (and so the snapshot) instead of wrapping.
    base = 7u;
    if (AcCharacterSkillBase(0u, 0u, 1u, &base) || base != 7u) return 5;
    if (AcCharacterSkillBase(UINT32_MAX, 1u, 0u, &base) || base != 7u) return 6;
    if (!AcCharacterSkillBase(UINT32_MAX, 0u, 0u, &base) || base != UINT32_MAX) return 7;

    return 0;
}
