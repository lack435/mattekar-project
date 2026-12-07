#include <cassert>
#include <cstdint>

#include "ac_bridge_protocol.h"
#include "trade_policy.h"

int main() {
    // A request counts only for this bridge; all but OPEN only for the open trade, and with no trade
    // open the refusal says so rather than calling the request stale.
    const uint32_t partner = 0x50000016u;
    AcTradeRequest request{};
    request.schema = AC_TRADE_SCHEMA;
    request.bridge_epoch = 2u;
    request.session_generation = 5u;
    request.operation = AC_TRADE_OP_ACCEPT;
    assert(AcTrade_CheckRequest(request, 2u, 5u, partner) == AC_TRADE_REFUSAL_NONE);
    assert(AcTrade_CheckRequest(request, 3u, 5u, partner) == AC_TRADE_REFUSAL_STALE);
    assert(AcTrade_CheckRequest(request, 2u, 6u, partner) == AC_TRADE_REFUSAL_STALE);
    assert(AcTrade_CheckRequest(request, 2u, 5u, 0u) == AC_TRADE_REFUSAL_NOT_TRADING);
    assert(AcTrade_CheckRequest(request, 2u, 0u, 0u) == AC_TRADE_REFUSAL_NOT_TRADING);
    request.operation = 99u;
    assert(AcTrade_CheckRequest(request, 2u, 5u, partner) == AC_TRADE_REFUSAL_UNKNOWN_OP);
    assert(AcTrade_CheckRequest(request, 2u, 0u, 0u) == AC_TRADE_REFUSAL_UNKNOWN_OP);
    request.operation = AC_TRADE_OP_NONE;
    assert(AcTrade_CheckRequest(request, 2u, 5u, partner) == AC_TRADE_REFUSAL_UNKNOWN_OP);
    request.operation = AC_TRADE_OP_OPEN;
    request.session_generation = 0u;
    assert(AcTrade_CheckRequest(request, 2u, 0u, 0u) == AC_TRADE_REFUSAL_NONE);
    assert(AcTrade_CheckRequest(request, 2u, 9u, partner) == AC_TRADE_REFUSAL_NONE);
    assert(AcTrade_CheckRequest(request, 3u, 0u, 0u) == AC_TRADE_REFUSAL_STALE);
    request.schema = 0u;
    assert(AcTrade_CheckRequest(request, 2u, 0u, 0u) == AC_TRADE_REFUSAL_STALE);

    // ADD: a known item you carry, on neither list, with room.
    AcTradeAddFacts facts{};
    facts.bKnown = true;
    facts.bCarried = true;
    assert(AcTrade_CheckAdd(0x8000ABCDu, facts) == AC_TRADE_REFUSAL_NONE);
    assert(AcTrade_CheckAdd(0u, facts) == AC_TRADE_REFUSAL_BAD_TARGET);
    facts.bCarried = false;
    assert(AcTrade_CheckAdd(0x8000ABCDu, facts) == AC_TRADE_REFUSAL_NOT_CARRIED);
    facts.bCarried = true;
    facts.bOnEitherList = true;
    assert(AcTrade_CheckAdd(0x8000ABCDu, facts) == AC_TRADE_REFUSAL_ALREADY_ADDED);
    facts.bOnEitherList = false;
    facts.SelfCount = AC_TRADE_MAX_ITEMS - 1u;
    assert(AcTrade_CheckAdd(0x8000ABCDu, facts) == AC_TRADE_REFUSAL_NONE);
    facts.SelfCount = AC_TRADE_MAX_ITEMS;
    assert(AcTrade_CheckAdd(0x8000ABCDu, facts) == AC_TRADE_REFUSAL_LIST_FULL);
    facts.bKnown = false;
    assert(AcTrade_CheckAdd(0x8000ABCDu, facts) == AC_TRADE_REFUSAL_BAD_TARGET);

    // OPEN: another known player, no trade open.
    const uint32_t me = 0x50000012u;
    const uint32_t other = 0x50000016u;
    assert(AcTrade_CheckOpen(other, me, true, 0u) == AC_TRADE_REFUSAL_NONE);
    assert(AcTrade_CheckOpen(other, me, true, other) == AC_TRADE_REFUSAL_ALREADY_TRADING);
    assert(AcTrade_CheckOpen(me, me, true, 0u) == AC_TRADE_REFUSAL_BAD_TARGET);
    assert(AcTrade_CheckOpen(0u, me, true, 0u) == AC_TRADE_REFUSAL_BAD_TARGET);
    assert(AcTrade_CheckOpen(other, me, false, 0u) == AC_TRADE_REFUSAL_BAD_TARGET);

    // ACCEPT never takes a trade whose lists overflowed what the bridge publishes.
    const uint32_t open = AC_TRADE_SESSION_VALID | AC_TRADE_SESSION_OPEN;
    assert(AcTrade_CheckAccept(open) == AC_TRADE_REFUSAL_NONE);
    assert(AcTrade_CheckAccept(open | AC_TRADE_SESSION_PARTNER_ACCEPTED) == AC_TRADE_REFUSAL_NONE);
    assert(AcTrade_CheckAccept(open | AC_TRADE_SESSION_SELF_OVERFLOW) == AC_TRADE_REFUSAL_OVERFLOW);
    assert(AcTrade_CheckAccept(open | AC_TRADE_SESSION_PARTNER_OVERFLOW) == AC_TRADE_REFUSAL_OVERFLOW);

    assert(AcTrade_NeedsOpenTrade(AC_TRADE_OP_ADD) && AcTrade_NeedsOpenTrade(AC_TRADE_OP_CLOSE));
    assert(!AcTrade_NeedsOpenTrade(AC_TRADE_OP_OPEN) && !AcTrade_NeedsOpenTrade(AC_TRADE_OP_NONE));

    // A new partner is a new session; the same partner, or none, keeps it; it never wraps to 0.
    assert(AcTrade_NextGeneration(0u, 0u, other, 0u, 1u) == 1u);
    assert(AcTrade_NextGeneration(1u, other, other, 1u, 1u) == 1u);
    assert(AcTrade_NextGeneration(1u, other, 0u, 1u, 1u) == 1u);
    assert(AcTrade_NextGeneration(1u, 0u, other, 1u, 2u) == 2u);
    assert(AcTrade_NextGeneration(0xFFFFFFFFu, 0u, other, 1u, 2u) == 1u);
    // Review: the same partner closes and reopens between two polls: a new RegisterTrade, a new session.
    assert(AcTrade_NextGeneration(1u, other, other, 1u, 2u) == 2u);
    // A bridge injected into an open trade has seen no RegisterTrade: the partner alone starts its session.
    assert(AcTrade_NextGeneration(0u, 0u, other, 0u, 0u) == 1u);
    return 0;
}
