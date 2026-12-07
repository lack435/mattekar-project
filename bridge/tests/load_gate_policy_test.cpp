#include "../src/load_gate_policy.h"
#include <assert.h>

// Both rules here are regressions: on 2026-09-16 every character-select -> enter-world ran UE's
// portal tunnel to its 40 s max-hold backstop, because the bridge published no hold while
// acclient was in its entry portal space and then released the one it did begin within a single
// tick. The live trace, ms from UE's in-world edge: CM_ON +1844 | CM_OFF +6719 (the CUT edge,
// dropped -- no hold to belong to) | ack/BeginHold +7531 (released instantly) | UE gave up +40000.
int main()
{
    // -- The world-entry edge ---------------------------------------------------------------
    // Login: the client was at character select, then its entry portal space came up.
    assert(AcLoadGateIsWorldEntryEdge(/*cm*/ 1, /*was_on*/ false, /*saw_out_of_world*/ true));
    // A login whose very first readable mode is ALREADY portal space is still an entry: the
    // session boundary, not the shape of the edge, is what makes it one.
    assert(AcLoadGateIsWorldEntryEdge(2, false, true));

    // Logout and teleport enter portal space too, from IN world. Those have their own paths (the
    // logout arc is UE-side; a teleport has the 0xF751 hook), so the same edge shape must not be
    // claimed as an entry. This is also every attach case: injecting into a client that is idle
    // in world, mid-teleport, or mid-logout-portal-space never sets the latch, so none of their
    // rising edges -- including one already on at the first read -- can start a bogus hold.
    assert(!AcLoadGateIsWorldEntryEdge(1, false, /*saw_out_of_world*/ false));

    // Not an edge at all: portal space was already on screen for THIS entry, or the mode is
    // world / unreadable.
    assert(!AcLoadGateIsWorldEntryEdge(1, /*was_on*/ true, true));
    assert(!AcLoadGateIsWorldEntryEdge(0, false, true));
    assert(!AcLoadGateIsWorldEntryEdge(-1, false, true)); // refused read; never an edge

    // -- Confirming the session boundary ----------------------------------------------------
    const uint32_t kConfirm = 3u;
    // A character list publishes out-of-world continuously; a few frames confirm it.
    { uint32_t n = 0u;
      assert(!AcLoadGateOutOfWorldConfirmed(n, kConfirm));
      for (uint32_t i = 0; i < kConfirm; ++i) {
          n = AcLoadGateFoldOutOfWorld(n, /*truncated*/ false, /*in_world*/ false, kConfirm);
      }
      assert(AcLoadGateOutOfWorldConfirmed(n, kConfirm));
      // Saturating, so a long character list cannot wrap the counter.
      for (uint32_t i = 0; i < 1000u; ++i) {
          n = AcLoadGateFoldOutOfWorld(n, false, false, kConfirm);
      }
      assert(n == kConfirm); }

    // The regression this exists for: AC_FRAME_IN_WORLD is derived from "the walk reached the local
    // player", so a TRUNCATED frame reports out-of-world while the client is in world. One of those
    // must not arm a login latch that the next logout's or teleport's CM_ON would then claim.
    { uint32_t n = 0u;
      for (uint32_t i = 0; i < 50u; ++i) {
          n = AcLoadGateFoldOutOfWorld(n, /*truncated*/ true, /*in_world*/ false, kConfirm);
      }
      assert(!AcLoadGateOutOfWorldConfirmed(n, kConfirm)); }

    // A truncated frame is not evidence either way: it neither confirms nor resets a run.
    { uint32_t n = AcLoadGateFoldOutOfWorld(0u, false, false, kConfirm);
      n = AcLoadGateFoldOutOfWorld(n, /*truncated*/ true, false, kConfirm);
      assert(n == 1u);
      n = AcLoadGateFoldOutOfWorld(n, /*truncated*/ true, /*in_world*/ true, kConfirm);
      assert(n == 1u); }

    // The caller passes the DISJUNCTION of its in-world sources, so one source still reporting the
    // player present blocks the run however long the other says otherwise. This is what licenses the
    // destructive half of the boundary (dropping a withheld ack), so it must not be one signal.
    { uint32_t n = 0u;
      for (uint32_t i = 0; i < 50u; ++i) {
          const bool frameSaysInWorld = false;   // walk did not reach the player
          const bool modeReadable = true;        // ...but creature mode still resolves, so it is there
          n = AcLoadGateFoldOutOfWorld(n, false, frameSaysInWorld || modeReadable, kConfirm);
      }
      assert(!AcLoadGateOutOfWorldConfirmed(n, kConfirm)); }

    // Any complete in-world frame resets the run, so a flap mid-session cannot accumulate.
    { uint32_t n = 0u;
      for (uint32_t i = 0; i < 10u; ++i) {
          n = AcLoadGateFoldOutOfWorld(n, false, /*in_world*/ false, kConfirm);
          n = AcLoadGateFoldOutOfWorld(n, false, /*in_world*/ true, kConfirm);
      }
      assert(n == 0u);
      assert(!AcLoadGateOutOfWorldConfirmed(n, kConfirm)); }

    // -- The fail-safe clock ----------------------------------------------------------------
    const uint32_t kFailsafeMs = 30000u;
    const uint32_t kNow = 144132421u; // the tick count from the live trace above

    // A hold that begins with nothing withheld (login at CM_ON, an ordinary teleport) clears the
    // clock; the ack hook stamps it when an ack actually arrives.
    assert(AcLoadGateHoldAckSince(/*ack_pending*/ false, 12345u) == 0u);

    // A hold that begins with an ack ALREADY pending leaves that ack's own stamp alone -- it owns
    // its deadline. Zeroing it (the original) put the hold instantly past the fail-safe, so the
    // ack replayed on the same tick and UE never observed AC_TP_ACTIVE at all...
    const uint32_t kAckStamp = kNow - 5000u;
    assert(AcLoadGateHoldAckSince(/*ack_pending*/ true, kAckStamp) == kAckStamp);
    assert(!AcLoadGateFailsafeElapsed(true, kNow, AcLoadGateHoldAckSince(true, kAckStamp),
                                      /*held_ms*/ 0u, kFailsafeMs));
    assert(AcLoadGateFailsafeElapsed(true, kNow, /*the original value*/ 0u, 0u, kFailsafeMs));

    // ...and restamping it to `now` is wrong the other way: the early-teleport path re-begins
    // holds while an earlier ack is still pending (death -> lifestone), so each chain would push
    // the deadline out. Preserving the stamp means a chain of holds cannot outrun the fail-safe.
    { uint32_t ackSince = kNow - 29000u;
      for (int chainedHold = 0; chainedHold < 10; ++chainedHold) {
          ackSince = AcLoadGateHoldAckSince(/*ack_pending*/ true, ackSince);
      }
      assert(AcLoadGateFailsafeElapsed(true, kNow + 1000u, ackSince, 0u, kFailsafeMs)); }

    // With an ack withheld, the budget is UE's streaming time and runs from the ack.
    assert(!AcLoadGateFailsafeElapsed(true, kNow, kNow - 29999u, 0u, kFailsafeMs));
    assert(AcLoadGateFailsafeElapsed(true, kNow, kNow - 30000u, 0u, kFailsafeMs));
    // GetTickCount wraps every ~49.7 days; unsigned subtraction has to carry across it. An ack
    // stamped 756 ms before the wrap is 756 ms old just after it -- not 49.7 days old, which is
    // what a signed or clamped subtraction would make it.
    assert(!AcLoadGateFailsafeElapsed(true, 500u, 0xFFFFFF00u, 0u, kFailsafeMs));
    assert(AcLoadGateFailsafeElapsed(true, 500u, 0xFFFFFF00u, 0u, 700u));

    // With no ack, the hold's own clock is the aborted-teleport timer -- and the ack clock,
    // whatever it holds, must not be consulted.
    assert(!AcLoadGateFailsafeElapsed(false, kNow, 0u, 29999u, kFailsafeMs));
    assert(AcLoadGateFailsafeElapsed(false, kNow, kNow, 30000u, kFailsafeMs));

    // -- Fast portal --------------------------------------------------------------------------
    // Every timed state's phase ends at once: state 4 needs 5 s for its unconditional exit.
    const double kClientNow = 1000.0;
    for (int state = 4; state <= 6; ++state) {
        assert(kClientNow - AcFastPortalPhaseStart(state, kClientNow, kClientNow) >= 5.0);
    }
    // The client's real wait (state 3: the teleport position), idle, and logout's timed entry keep theirs:
    // skipping state 3 would exit portal space over an unloaded client.
    for (int state = 0; state <= 3; ++state) {
        assert(AcFastPortalPhaseStart(state, kClientNow, 998.5) == 998.5);
    }
    assert(AcFastPortalPhaseStart(7, kClientNow, 998.5) == 998.5);
    return 0;
}
