#include "selection_mana_policy.h"

#include <math.h>

// v186 (#5403): the selection publishes an item's mana only for a successful answer about the
// selected object, as retail's toolbar shows its mana meter (RecvNotice_UpdateItemMana).
static bool IsZero(const AcSelectionMana& mana) {
    return mana.flags == 0u && mana.item_iid == 0u && mana.mana_fraction == 0.0f && mana.reserved == 0u;
}

int main() {
    const uint32_t wand = 0x80001234u;
    const uint32_t other = 0x80005678u;

    // A successful answer about the selection is VALID with its fraction.
    AcSelectionMana mana = AcSelectionMana_ForSelection(wand, true, wand, 0.25f, true);
    if (mana.flags != AC_SEL_MANA_VALID || mana.item_iid != wand || mana.mana_fraction != 0.25f) return 1;

    // An answer about another object (the previous selection's), a failed answer (no mana), no
    // answer yet, and nothing selected all publish nothing.
    if (!IsZero(AcSelectionMana_ForSelection(wand, true, other, 0.25f, true))) return 2;
    if (!IsZero(AcSelectionMana_ForSelection(wand, true, wand, 0.25f, false))) return 3;
    if (!IsZero(AcSelectionMana_ForSelection(wand, false, wand, 0.25f, true))) return 4;
    if (!IsZero(AcSelectionMana_ForSelection(0u, true, 0u, 0.25f, true))) return 5;

    // The fraction is clamped to [0,1]; a NaN from the wire reads as empty, never as a NaN fill.
    if (AcSelectionMana_ForSelection(wand, true, wand, 1.5f, true).mana_fraction != 1.0f) return 6;
    if (AcSelectionMana_ForSelection(wand, true, wand, -0.5f, true).mana_fraction != 0.0f) return 7;
    mana = AcSelectionMana_ForSelection(wand, true, wand, nanf(""), true);
    if (mana.flags != AC_SEL_MANA_VALID || mana.mana_fraction != 0.0f) return 8;
    return 0;
}
