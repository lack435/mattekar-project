#pragma once
#include <stdint.h>
#include "ac_bridge_protocol.h"

// Production sequence policy for the v98 background-appraisal channel (ADR 0046 P3-14b), kept
// free of Win32/game calls so a native test exercises the same decisions as the bridge.
//
// The request is one aligned 64-bit value: the iid in the low word, the sequence in the high
// word. The first observation only LATCHES the sequence, so a request left in shared memory by
// an earlier bridge or UE session is never replayed at attach. Each later change is one request,
// answered exactly once: Consume says whether there is one and hands back its sequence and iid
// from the same 64-bit snapshot.
struct AppraisalChannel {
    uint32_t last_seq;
    bool initialized;

    AppraisalChannel() : last_seq(0), initialized(false) {}

    void Reset() { initialized = false; }

    bool Consume(uint64_t request, uint32_t* out_seq, uint32_t* out_iid) {
        const uint32_t seq = static_cast<uint32_t>(request >> 32);
        if (!initialized) {
            last_seq = seq;
            initialized = true;
            return false;
        }
        if (seq == last_seq) return false;
        last_seq = seq;
        *out_seq = seq;
        *out_iid = static_cast<uint32_t>(request);
        return true;
    }
};

// Whether an MCP appraise or command dispatched at last_ms (noted == false: none yet) still holds
// the server's last-appraised target at now_ms. Wrap-safe unsigned tick arithmetic.
static inline bool AcBridge_AppraisalMcpHoldActive(uint32_t now_ms, uint32_t last_ms, bool noted) {
    return noted && static_cast<uint32_t>(now_ms - last_ms) < AC_APPRAISAL_MCP_HOLD_MS;
}

// Whether a mailbox SEND_COMMAND can act on the server's last-appraised target: an ACE admin command
// ('@'-prefixed; the MCP tool prefixes the bare command names it knows). Speech and client slash
// commands cannot, so they do not hold background appraisal off.
static inline bool AcBridge_AppraisalCommandUsesTarget(const char* command) {
    if (!command) return false;
    while (*command == ' ' || *command == '\t') ++command;
    return *command == '@';
}

// What to answer before calling the client: NONE means "call Event_Appraise".
static inline uint32_t AcBridge_AppraisalPrecheck(uint32_t iid, bool in_world, bool mcp_hold) {
    if (iid == 0u) return AC_APPRAISAL_ACK_INVALID;
    if (!in_world) return AC_APPRAISAL_ACK_NOT_IN_WORLD;
    if (mcp_hold) return AC_APPRAISAL_ACK_DEFERRED;
    return AC_APPRAISAL_ACK_NONE;
}

// The answer for a call that returned (sent is Event_Appraise's bool).
static inline uint32_t AcBridge_AppraisalCallResult(bool sent) {
    return sent ? AC_APPRAISAL_ACK_SENT : AC_APPRAISAL_ACK_SEND_FAILED;
}
