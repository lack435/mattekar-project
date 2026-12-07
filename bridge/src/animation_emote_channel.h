#pragma once
#include <stdint.h>
#include "ac_bridge_protocol.h"

// Production sequence policy, kept free of Win32/game calls so deterministic
// native tests exercise the same latch/change/rejection decisions as the bridge.
struct AnimationEmoteChannel {
    uint32_t last_seq;
    bool initialized;

    AnimationEmoteChannel() : last_seq(0), initialized(false) {}

    void Reset() { initialized = false; }

    uint32_t Consume(uint32_t seq, uint32_t motion, bool enabled) {
        if (!initialized) {
            last_seq = seq;
            initialized = true;
            return 0;
        }
        if (seq == last_seq) return 0;
        last_seq = seq;
        return enabled && AcBridge_IsValidAnimationEmote(motion) ? motion : 0;
    }
};
