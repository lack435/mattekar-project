// spell_endowment_policy.h -- the pure rules of the v146 spell-bar endowment (#3209), kept apart from the
// client calls so a policy test runs them without a client (re/offsets/action-bar.md "Endowment").
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// What the client's spell bar says this frame, as a request is judged against it.
struct AcSpellEndowmentFacts {
    bool bSpellBar = false;      // the spell bar is shown (magic stance) and its calls passed their checks
    uint32_t BridgeEpoch = 0u;
    uint32_t ItemIid = 0u;       // gmSpellcastingUI.m_endowmentItemID (0: no endowment)
    uint32_t OpenTab = 0u;       // retail's open spell tab
};

// Whether a request may be applied: it is for this bridge, it names a known operation, the spell bar is
// shown, it names the endowment the bar holds now, and a SELECT names the open tab (retail's click makes
// the OPEN tab's selection). The order is what the refusal says.
inline uint32_t AcSpellEndowment_CheckRequest(const AcSpellEndowmentRequest& Request, const AcSpellEndowmentFacts& Facts) {
    if (Request.schema != AC_SPELL_ENDOWMENT_SCHEMA || Request.bridge_epoch != Facts.BridgeEpoch) {
        return AC_SPELL_ENDOWMENT_REFUSAL_STALE;
    }
    if (Request.operation != AC_SPELL_ENDOWMENT_OP_SELECT && Request.operation != AC_SPELL_ENDOWMENT_OP_CAST) {
        return AC_SPELL_ENDOWMENT_REFUSAL_UNKNOWN_OP;
    }
    if (!Facts.bSpellBar) {
        return AC_SPELL_ENDOWMENT_REFUSAL_UNAVAILABLE;
    }
    if (Facts.ItemIid == 0u || Request.item_iid != Facts.ItemIid) {
        return AC_SPELL_ENDOWMENT_REFUSAL_STALE;
    }
    if (Request.operation == AC_SPELL_ENDOWMENT_OP_SELECT && Request.tab != Facts.OpenTab) {
        return AC_SPELL_ENDOWMENT_REFUSAL_NOT_OPEN_TAB;
    }
    return AC_SPELL_ENDOWMENT_REFUSAL_NONE;
}

// The published selected_tabs: bit n for each tab whose selection is the endowment. Without an endowment
// none is, whatever a submenu's flag still holds.
inline uint32_t AcSpellEndowment_SelectedTabs(const bool (&Selected)[AC_ACTION_BAR_TAB_COUNT], uint32_t ItemIid) {
    uint32_t bits = 0u;
    if (ItemIid == 0u) {
        return bits;
    }
    for (uint32_t tab = 0u; tab < AC_ACTION_BAR_TAB_COUNT; ++tab) {
        if (Selected[tab]) {
            bits |= 1u << tab;
        }
    }
    return bits;
}
