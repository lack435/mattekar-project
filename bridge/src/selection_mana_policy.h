// selection_mana_policy.h -- the selected item's mana the selection channel publishes (v186, #5403).
//
// The client's own toolbar asks for the mana of a selected item the player owns, and the server's
// answer reaches ClientUISystem::Handle_Item_QueryItemManaResponse, which the UI-event hooks capture
// (the last iid, fraction and success). Retail's toolbar shows its mana meter only for an answer about
// the selected object that succeeded (gmToolbarUI::RecvNotice_UpdateItemMana); this decides the same
// for the published record. Header-only and OS-free so bridge/tests can run it.
#pragma once
#include "ac_bridge_protocol.h"

// The record for the selection selectedIid, given the last captured answer (bHaveAnswer false when
// none has been captured this session). VALID only for a successful answer about the selected iid; the
// fraction is clamped to [0,1] and a NaN reads as 0. Anything else is the zero record.
inline AcSelectionMana AcSelectionMana_ForSelection(uint32_t selectedIid, bool bHaveAnswer, uint32_t answerIid,
                                                    float fraction, bool bSucceeded) {
    AcSelectionMana mana{};
    if (selectedIid == 0 || !bHaveAnswer || !bSucceeded || answerIid != selectedIid) {
        return mana;
    }
    if (!(fraction >= 0.0f)) {
        fraction = 0.0f; // negative or NaN
    } else if (fraction > 1.0f) {
        fraction = 1.0f;
    }
    mana.flags = AC_SEL_MANA_VALID;
    mana.item_iid = selectedIid;
    mana.mana_fraction = fraction;
    return mana;
}
