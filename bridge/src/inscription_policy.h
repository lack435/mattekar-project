// inscription_policy.h -- the pure rules of the v161 item inscription (#4010), kept apart from the client so
// bridge/tests/inscription_policy_test.cpp can run them (re/offsets/item-examine-panel.md "Inscription").
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// PublicWeenieDesc._bitfield BF_INSCRIBABLE: ItemExamineUI::SetInscription shows the inscription field only with it.
static const uint32_t AC_INSCRIPTION_WEENIE_INSCRIBABLE = 0x2u;

// _stricmp in the C locale, as retail compares the scribe with the player: ASCII letters fold, other bytes match
// exactly.
inline bool AcInscription_NamesMatch(const char* left, const char* right) {
    for (;; ++left, ++right) {
        uint8_t a = static_cast<uint8_t>(*left);
        uint8_t b = static_cast<uint8_t>(*right);
        if (a >= 'A' && a <= 'Z') {
            a = static_cast<uint8_t>(a + ('a' - 'A'));
        }
        if (b >= 'A' && b <= 'Z') {
            b = static_cast<uint8_t>(b + ('a' - 'A'));
        }
        if (a != b) {
            return false;
        }
        if (a == 0u) {
            return true;
        }
    }
}

// ItemExamineUI::SetInscriptionEditableState without its PSR case: the item takes an inscription, the player carries
// it, and nobody has inscribed it or the player did. ScribeName and PlayerName are the client's own bytes.
inline bool AcInscription_MayEdit(bool bInscribable, bool bOwned, const char* scribeName, const char* playerName) {
    if (!bInscribable || !bOwned) {
        return false;
    }
    return scribeName[0] == '\0' || (playerName[0] != '\0' && AcInscription_NamesMatch(scribeName, playerName));
}

// What the bridge knows of the item a request names, as it takes the request.
struct AcInscriptionItemState {
    bool bKnown = false;        // the client has a weenie for it
    bool bInscribable = false;  // its PublicWeenieDesc says so
    bool bOwned = false;        // ACCWeenieObject::IsOwnedByPlayer
    bool bOtherScribe = false;  // its last appraisal names a scribe who is not the player
};

// Why a request is refused, or AC_INSCRIPTION_REFUSAL_NONE to send it. Checked in this order: the bridge, the text,
// then the item.
inline uint32_t AcInscription_CheckRequest(const AcInscriptionTransport& request, uint32_t bridgeEpoch,
                                           const AcInscriptionItemState& item) {
    if (request.bridge_epoch != bridgeEpoch || bridgeEpoch == 0u) {
        return AC_INSCRIPTION_REFUSAL_STALE;
    }
    if (request.text_length >= AC_INSCRIPTION_TEXT_MAX) {
        return AC_INSCRIPTION_REFUSAL_BAD_TEXT;
    }
    for (uint32_t index = 0u; index < request.text_length; ++index) {
        if (request.text[index] == '\0') {
            return AC_INSCRIPTION_REFUSAL_BAD_TEXT;
        }
    }
    if (request.iid == 0u || !item.bKnown) {
        return AC_INSCRIPTION_REFUSAL_NO_ITEM;
    }
    if (!item.bInscribable) {
        return AC_INSCRIPTION_REFUSAL_NOT_INSCRIBABLE;
    }
    if (!item.bOwned) {
        return AC_INSCRIPTION_REFUSAL_NOT_OWNED;
    }
    if (item.bOtherScribe) {
        return AC_INSCRIPTION_REFUSAL_OTHER_SCRIBE;
    }
    return AC_INSCRIPTION_REFUSAL_NONE;
}
