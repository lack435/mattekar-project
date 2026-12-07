// trade_policy.h -- the pure rules of the v144 trade request (#3019), kept apart from the client calls so
// a policy test runs them without a client (re/offsets/trade.md).
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// Every operation but OPEN needs an open trade.
inline bool AcTrade_NeedsOpenTrade(uint32_t Operation) {
    return Operation == AC_TRADE_OP_ADD || Operation == AC_TRADE_OP_ACCEPT ||
        Operation == AC_TRADE_OP_DECLINE || Operation == AC_TRADE_OP_RESET ||
        Operation == AC_TRADE_OP_CLOSE;
}

// Whether a request may be applied at all, before its own operation's rules: it is for this bridge, it
// names a known operation, and (except OPEN, which starts a trade) a trade is open and it is that trade.
// The order is what the refusal says: no trade open is NOT_TRADING, not STALE.
inline uint32_t AcTrade_CheckRequest(const AcTradeRequest& Request, uint32_t BridgeEpoch,
                                     uint32_t SessionGeneration, uint32_t PartnerIid) {
    if (Request.schema != AC_TRADE_SCHEMA || Request.bridge_epoch != BridgeEpoch) {
        return AC_TRADE_REFUSAL_STALE;
    }
    if (Request.operation == AC_TRADE_OP_OPEN) {
        return AC_TRADE_REFUSAL_NONE;
    }
    if (!AcTrade_NeedsOpenTrade(Request.operation)) {
        return AC_TRADE_REFUSAL_UNKNOWN_OP;
    }
    if (PartnerIid == 0u) {
        return AC_TRADE_REFUSAL_NOT_TRADING;
    }
    if (SessionGeneration == 0u || Request.session_generation != SessionGeneration) {
        return AC_TRADE_REFUSAL_STALE;
    }
    return AC_TRADE_REFUSAL_NONE;
}

// What the client knows about an item UE asks to add.
struct AcTradeAddFacts {
    bool bKnown = false;          // the client has the weenie
    bool bCarried = false;        // ACCWeenieObject::IsOwnedByPlayer, retail's own test
    bool bOnEitherList = false;   // already on your list or the partner's
    uint32_t SelfCount = 0u;      // entries on your list now
};

// Retail's AttemptToTradeItem rule (the item is yours) and Trade::AddItem's (not on either list), plus
// the published list's room. The server judges the rest (attuned, a container with contents, ...).
inline uint32_t AcTrade_CheckAdd(uint32_t ItemIid, const AcTradeAddFacts& Facts) {
    if (ItemIid == 0u || !Facts.bKnown) {
        return AC_TRADE_REFUSAL_BAD_TARGET;
    }
    if (!Facts.bCarried) {
        return AC_TRADE_REFUSAL_NOT_CARRIED;
    }
    if (Facts.bOnEitherList) {
        return AC_TRADE_REFUSAL_ALREADY_ADDED;
    }
    if (Facts.SelfCount >= AC_TRADE_MAX_ITEMS) {
        return AC_TRADE_REFUSAL_LIST_FULL;
    }
    return AC_TRADE_REFUSAL_NONE;
}

// OPEN names a known player who is not you, while no trade is open. Peace mode is retail's own check
// inside AttemptToOpenTradeNegotiations (it says so in the client's words and returns false).
inline uint32_t AcTrade_CheckOpen(uint32_t TargetIid, uint32_t PlayerIid, bool bTargetKnown,
                                  uint32_t PartnerIid) {
    if (PartnerIid != 0u) {
        return AC_TRADE_REFUSAL_ALREADY_TRADING;
    }
    if (TargetIid == 0u || TargetIid == PlayerIid || !bTargetKnown) {
        return AC_TRADE_REFUSAL_BAD_TARGET;
    }
    return AC_TRADE_REFUSAL_NONE;
}

// ACCEPT accepts the trade as the bridge reads it this tick: never while a list holds more than it publishes, which
// no reader can show (a partner's item can arrive after the reader's last look and before the request is taken).
inline uint32_t AcTrade_CheckAccept(uint32_t SessionFlags) {
    const uint32_t Overflow = AC_TRADE_SESSION_SELF_OVERFLOW | AC_TRADE_SESSION_PARTNER_OVERFLOW;
    return (SessionFlags & Overflow) != 0u ? static_cast<uint32_t>(AC_TRADE_REFUSAL_OVERFLOW)
                                           : static_cast<uint32_t>(AC_TRADE_REFUSAL_NONE);
}

// A trade is open while ClientTradeSystem names a partner; a new partner (or the first), or a new
// RegisterTrade with the same one (a close and reopen between two polls), is a new session, so a request
// written for the last trade is never applied to the next.
inline uint32_t AcTrade_NextGeneration(uint32_t Generation, uint32_t PreviousPartner, uint32_t Partner,
                                       uint32_t PreviousRegistrations, uint32_t Registrations) {
    if (Partner == 0u || (Partner == PreviousPartner && Registrations == PreviousRegistrations)) {
        return Generation;
    }
    const uint32_t Next = Generation + 1u;
    return Next == 0u ? 1u : Next;
}
