#pragma once
#include <stdint.h>
#include "ac_bridge_protocol.h"

// Production sequence policy for the v26 one-shot spell-cast channel, kept free of
// Win32/game calls so deterministic native tests exercise the same latch/change/
// rejection decisions as the bridge. Mirrors AnimationEmoteChannel: the first
// observation only LATCHES the attach/login counter (a pre-existing count from an
// earlier UE session, or stale shared memory, never replays a phantom cast); each
// subsequent counter CHANGE dispatches once. Returns the spell id to cast (nonzero)
// or 0 for "nothing this tick".
//
// Validation split: this channel rejects only the trivially-invalid zero spell id
// (a cleared/zeroed channel must never cast). Whether a NONZERO id names a real
// spell is left to the client -- ClientMagicSystem::CastSpell silently no-ops on an
// unknown id and sends nothing (re/offsets/magic-cast.md).
struct MagicCastChannel {
    uint32_t last_seq;
    bool initialized;

    MagicCastChannel() : last_seq(0), initialized(false) {}

    void Reset() { initialized = false; }

    uint32_t Consume(uint32_t seq, uint32_t spell_id, bool enabled) {
        if (!initialized) {
            last_seq = seq;
            initialized = true;
            return 0;
        }
        if (seq == last_seq) return 0;
        last_seq = seq;
        return enabled && spell_id != 0 ? spell_id : 0;
    }
};
