// load_gate_policy.h -- ADR 0012: the two timing decisions the load gate gets wrong when it
// gets them wrong.
//
// Pure functions of their inputs (no Win32, no client memory) so they are unit-testable in
// bridge/tests. loadcomplete_hook.cpp assembles the inputs from the live client each EndScene
// tick and applies the answers; both rules below exist because they were live-caught broken on
// the character-select -> enter-world path (2026-09-16), and both failed silently.
#pragma once

#include <stdint.h>

// Does acclient's creature_mode rising edge start a character-session ENTRY?
//
// Login is the one transition with no 0xF751 PlayerTeleport to begin a hold, so its entry portal
// space is the edge that has to stand in for the message. But a logout and a teleport enter portal
// space too, and those keep their own paths -- so the edge counts only when the bridge has actually
// OBSERVED the client out of world since the last entry, which is what character select IS. That is
// a real session boundary rather than a guess from timing, and it is what makes the three attach
// cases safe: injecting into a client that is in world (idle, mid-teleport, or mid-LOGOUT portal
// space, all of which have a player object) never sets the latch, so none of their later rising
// edges -- including one already at creature_mode > 0 on the very first read -- can be claimed as
// an entry. Injecting at the character list, the ordinary launch path, does set it.
inline bool AcLoadGateIsWorldEntryEdge(int creature_mode, bool was_on, bool saw_out_of_world)
{
    return creature_mode > 0 && !was_on && saw_out_of_world;
}

// Fold one freshly published frame into the count of consecutive clean out-of-world observations
// that the entry latch above is set from.
//
// AC_FRAME_IN_WORLD is lossy in the out-of-world direction: it is derived from "the object walk
// reached the local player", and the walk stops at AC_BRIDGE_MAX_OBJECTS, so a TRUNCATED frame can
// omit the player and report out-of-world while the client is in world. Such a frame is not
// evidence either way, so it neither confirms nor resets. Any in-world frame resets.
//
// Two caller obligations, both load-bearing:
//  - fold only frames whose frame_index actually advanced. A failed publish leaves the previous
//    frame active, and recounting it would manufacture consecutive observations out of one.
//  - pass `frame_in_world` as the DISJUNCTION of every in-world source, so that out-of-world
//    requires all of them to agree. The caller pairs the frame flag with creature-mode readability,
//    which fails at character select for a reason independent of the object walk.
inline uint32_t AcLoadGateFoldOutOfWorld(uint32_t consecutive, bool frame_truncated,
                                         bool frame_in_world, uint32_t confirm_frames)
{
    if (frame_truncated) { return consecutive; }
    if (frame_in_world) { return 0u; }
    return consecutive < confirm_frames ? consecutive + 1u : consecutive;
}

// Is that count enough to call it a real session boundary? A character list publishes out-of-world
// continuously for as long as it is on screen, so requiring a few costs nothing and rejects the
// one-frame flap UE's gate already documents.
inline bool AcLoadGateOutOfWorldConfirmed(uint32_t consecutive, uint32_t confirm_frames)
{
    return consecutive >= confirm_frames;
}

// The fail-safe clock a beginning hold starts from.
//
// A hold normally begins with no ack withheld yet, and the clock arms when one arrives (the ack
// hook stamps it). When an ack IS already pending the hold must not touch that stamp at all:
// - zeroing it -- the original -- made the elapsed test below compare against the raw tick count,
//   which is always past any fail-safe, so the tick replayed the ack on the very same frame;
// - restamping it to now is just as wrong in the other direction, because the early-teleport path
//   deliberately re-begins holds while an earlier ack is still pending (death -> lifestone), so
//   each chain would push the deadline out and a long enough chain would never reach it.
// The pending ack owns its own deadline; a new hold neither shortens nor extends it.
inline uint32_t AcLoadGateHoldAckSince(bool ack_pending, uint32_t ack_since_ms)
{
    return ack_pending ? ack_since_ms : 0u;
}

// Fast portal (v167 AcInput.ue_fast_portal): the phase start gmSmartBoxUI::UseTime should see this tick.
//
// The client's portal space is a state machine (state at +0x638, the current phase's start at +0x660 on
// Timer::cur_time). A teleport enters state 3, which waits for the teleport position -- the client's real
// load, a few ms for a warm block -- and every state after it ends on a fixed timer: 4 waits 2-5 s for the
// tunnel animation to line up, 5 is the 1 s collapse, 6 the 1 s reveal that ends in the load ack. Moving a
// timed phase's start this far back ends it on the client's next tick (one state per tick), so the ack
// follows the load by a few frames instead of 6-9 s (live 2026-11-26: 6.70 s -> 0.04 s). State 3 and
// logout's 1-2 keep their own start.
inline double AcFastPortalPhaseStart(int state, double now, double phase_start)
{
    const double past_every_timer = 10.0; // the longest timed phase ends at 5 s
    return (state >= 4 && state <= 6) ? now - past_every_timer : phase_start;
}

// Is this hold past its fail-safe? Two clocks, deliberately: the withheld ack's own (UE's
// streaming budget, which only starts once there is an ack to withhold) and, with nothing
// withheld, the hold's (the aborted-teleport timer).
inline bool AcLoadGateFailsafeElapsed(bool ack_pending, uint32_t now_ms, uint32_t ack_since_ms,
                                      uint32_t held_ms, uint32_t failsafe_ms)
{
    const uint32_t ack_held_ms = ack_pending ? (uint32_t)(now_ms - ack_since_ms) : 0u;
    return ack_pending ? (ack_held_ms >= failsafe_ms) : (held_ms >= failsafe_ms);
}
