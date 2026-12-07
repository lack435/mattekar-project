#pragma once
#include <stdint.h>
#include "ac_bridge_protocol.h"

// Production sequence policy for the v54 one-shot session-logoff channel, kept free of
// Win32/game calls so deterministic native tests exercise the same latch/change/rejection
// decisions as the bridge. Mirrors AnimationEmoteChannel/MagicCastChannel: the first
// observation only LATCHES the attach/login counter, so a pre-existing count from an
// earlier UE session -- or stale shared memory left by a crashed one -- can never drop a
// freshly logged-in character straight back to character select. Each subsequent counter
// CHANGE requests exactly one logoff.
//
// There is no payload to validate: the request IS the edge. `enabled` carries the caller's
// heartbeat/enabled gate, and the counter is consumed (not replayed later) even when the
// gate is closed, so a chord pressed while UE input was disabled does not fire late.
struct SessionLogoffChannel {
    uint32_t last_seq;
    bool initialized;

    SessionLogoffChannel() : last_seq(0), initialized(false) {}

    void Reset() { initialized = false; }

    bool Consume(uint32_t seq, bool enabled) {
        if (!initialized) {
            last_seq = seq;
            initialized = true;
            return false;
        }
        if (seq == last_seq) return false;
        last_seq = seq;
        return enabled;
    }
};
