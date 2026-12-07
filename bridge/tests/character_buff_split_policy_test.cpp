// character_buff_split_policy_test.cpp -- the v107 buff-split rules (#1926) and the v107
// item-detail packers (#1915).
#include "character_buff_split_policy.h"
#include "item_detail_extras.h"

int main() {
    const uint32_t attribute_mod = 0x9001u;  // Strength raising / lowering (type & 0x1)
    const uint32_t skill_mod = 0x9010u;      // a skill enchantment

    // Primaries and vitals: each side keeps only its own enchantments; neutral keeps none.
    if (AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_STAT, AC_BUFF_SPLIT_PASS_NEUTRAL, true, attribute_mod)) return 1;
    if (!AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_STAT, AC_BUFF_SPLIT_PASS_HELPFUL, true, attribute_mod)) return 2;
    if (AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_STAT, AC_BUFF_SPLIT_PASS_HELPFUL, false, attribute_mod)) return 3;
    if (!AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_STAT, AC_BUFF_SPLIT_PASS_HARMFUL, false, attribute_mod)) return 4;
    if (AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_STAT, AC_BUFF_SPLIT_PASS_HARMFUL, true, skill_mod)) return 5;

    // Skills: attribute enchantments stay in every pass (the skill base is computed from the
    // enchanted attributes); skill enchantments split like any other.
    for (uint32_t pass = 0; pass < AC_BUFF_SPLIT_PASS_COUNT; ++pass) {
        if (!AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_SKILL, pass, false, attribute_mod)) return 6;
        if (!AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_SKILL, pass, true, attribute_mod)) return 7;
    }
    if (AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_SKILL, AC_BUFF_SPLIT_PASS_NEUTRAL, true, skill_mod)) return 8;
    if (!AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_SKILL, AC_BUFF_SPLIT_PASS_HELPFUL, true, skill_mod)) return 9;
    if (!AcBuffSplit_KeepNode(AC_BUFF_SPLIT_KIND_SKILL, AC_BUFF_SPLIT_PASS_HARMFUL, false, skill_mod)) return 10;

    // Vitae is harmful only.
    if (AcBuffSplit_KeepVitae(AC_BUFF_SPLIT_PASS_NEUTRAL) || AcBuffSplit_KeepVitae(AC_BUFF_SPLIT_PASS_HELPFUL) ||
        !AcBuffSplit_KeepVitae(AC_BUFF_SPLIT_PASS_HARMFUL)) return 11;

    // The live sample: Strength 100 with Strength Other VI (+35) and Weakness Self VI (-35).
    AcCharacterBuffSplitRecord record{};
    AcBuffSplit_FillRecord(1u, 100u, 100u, 135u, 65u, &record);
    if (record.id != 1u || record.neutral_value != 100 || record.helpful_delta != 35 ||
        record.harmful_delta != -35) return 12;
    if (record.flags != (AC_CHARACTER_BUFF_SPLIT_RECORD_VALID | AC_CHARACTER_BUFF_SPLIT_RECORD_EXACT)) return 13;

    // The sides interact (a floor or a multiplier): the deltas stand, EXACT does not.
    AcBuffSplit_FillRecord(44u, 12u, 20u, 30u, 10u, &record);
    if (record.helpful_delta != 10 || record.harmful_delta != -10) return 14;
    if (record.flags & AC_CHARACTER_BUFF_SPLIT_RECORD_EXACT) return 15;

    // No enchantment and no vitae: nothing to split, and the record is exact.
    AcBuffSplit_FillUnenchanted(6u, 42u, &record);
    if (record.neutral_value != 42 || record.helpful_delta != 0 || record.harmful_delta != 0 ||
        !(record.flags & AC_CHARACTER_BUFF_SPLIT_RECORD_EXACT)) return 16;

    // A delta saturates rather than wrapping.
    if (AcBuffSplit_Delta(0xFFFFFFFFu, 0u) != INT32_MAX) return 17;

    // Item detail: requirement words, retail's mana rounding, clamps.
    if (AcItemDetail_PackRequirement(7, 44) != (7u | (44u << 8))) return 30;
    int32_t seconds = 0;
    if (!AcItemDetail_ManaRateSeconds(-1.0 / 12.0, &seconds) || seconds != 12) return 31;
    // |1 / rate| = 2.5 -> 2.5 + 0.5 = 3.0 -> 3 (half rounds up, as retail's +0.5 then _ftol).
    if (!AcItemDetail_ManaRateSeconds(-0.4, &seconds) || seconds != 3) return 32;
    // 2.4 + 0.5 = 2.9 -> 2 (truncation).
    if (!AcItemDetail_ManaRateSeconds(-1.0 / 2.4, &seconds) || seconds != 2) return 33;
    if (AcItemDetail_ManaRateSeconds(0.0, &seconds)) return 34;
    if (AcItemDetail_ClampRating(40000) != INT16_MAX || AcItemDetail_ClampRating(-3) != -3) return 35;
    if (AcItemDetail_ClampLevel(-1) != 0 || AcItemDetail_ClampLevel(70000) != UINT16_MAX) return 36;
    if (AcItemDetail_PackSignedByte(-2, AC_ITEM_DETAIL_ITEM_BONDED_SHIFT) != (0xFEu << 16)) return 37;
    if (!AcItemDetail_IsUnenchantable(9999) || AcItemDetail_IsUnenchantable(9998)) return 38;
    return 0;
}
