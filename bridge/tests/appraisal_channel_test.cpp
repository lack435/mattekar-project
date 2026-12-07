// appraisal_channel_test.cpp -- v98 background-appraisal channel policy (ADR 0046 P3-14b).
#include "appraisal_channel.h"

static uint64_t Pack(uint32_t seq, uint32_t iid) {
    return (static_cast<uint64_t>(seq) << 32) | iid;
}

int main() {
    AppraisalChannel channel;
    uint32_t seq = 0, iid = 0;
    // Attach latches whatever is already published: a request left by an earlier session must
    // never be sent again.
    if (channel.Consume(Pack(7, 0x80001353u), &seq, &iid)) return 1;
    if (channel.Consume(Pack(7, 0x80001353u), &seq, &iid)) return 2;  // no change, no request
    // Each change is one request, with the sequence and iid of the same 64-bit snapshot.
    if (!channel.Consume(Pack(8, 0x80001355u), &seq, &iid)) return 3;
    if (seq != 8u || iid != 0x80001355u) return 4;
    if (channel.Consume(Pack(8, 0x80001355u), &seq, &iid)) return 5;  // exactly once
    // Two publishes between ticks: the newer replaces the older, and the ack names it.
    if (!channel.Consume(Pack(10, 0x80001312u), &seq, &iid)) return 6;
    if (seq != 10u || iid != 0x80001312u) return 7;
    // The sequence wraps (the writer skips 0); a change is a change.
    channel.Reset();
    if (channel.Consume(Pack(0xFFFFFFFFu, 0x80000001u), &seq, &iid)) return 8;  // re-latch
    if (!channel.Consume(Pack(1, 0x80000002u), &seq, &iid)) return 9;
    if (seq != 1u || iid != 0x80000002u) return 10;

    // Every consumed request is answered: nothing is sent for iid 0, with no player, or while an
    // MCP appraise/command handoff holds the server's last-appraised target.
    if (AcBridge_AppraisalPrecheck(0u, true, false) != AC_APPRAISAL_ACK_INVALID) return 11;
    if (AcBridge_AppraisalPrecheck(0x80001353u, false, false) != AC_APPRAISAL_ACK_NOT_IN_WORLD) return 12;
    if (AcBridge_AppraisalPrecheck(0x80001353u, true, true) != AC_APPRAISAL_ACK_DEFERRED) return 13;
    if (AcBridge_AppraisalPrecheck(0x80001353u, true, false) != AC_APPRAISAL_ACK_NONE) return 14;
    if (AcBridge_AppraisalCallResult(true) != AC_APPRAISAL_ACK_SENT) return 15;
    if (AcBridge_AppraisalCallResult(false) != AC_APPRAISAL_ACK_SEND_FAILED) return 16;

    // The MCP hold: none before the first appraise/command, then for the hold window, across the
    // 49.7-day tick wrap too.
    if (AcBridge_AppraisalMcpHoldActive(1000u, 0u, false)) return 17;
    if (!AcBridge_AppraisalMcpHoldActive(1000u, 1000u, true)) return 18;
    if (!AcBridge_AppraisalMcpHoldActive(1000u + AC_APPRAISAL_MCP_HOLD_MS - 1u, 1000u, true)) return 19;
    if (AcBridge_AppraisalMcpHoldActive(1000u + AC_APPRAISAL_MCP_HOLD_MS, 1000u, true)) return 20;
    if (!AcBridge_AppraisalMcpHoldActive(5000u, 0xFFFFF000u, true)) return 21;

    // Only an admin command can act on the last-appraised target; speech holds nothing off.
    if (!AcBridge_AppraisalCommandUsesTarget("@setproperty 19 5")) return 22;
    if (!AcBridge_AppraisalCommandUsesTarget("  @delete")) return 23;
    if (AcBridge_AppraisalCommandUsesTarget("hello there")) return 24;
    if (AcBridge_AppraisalCommandUsesTarget("/tell someone hi")) return 25;
    if (AcBridge_AppraisalCommandUsesTarget(nullptr)) return 26;
    return 0;
}
