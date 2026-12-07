#pragma once
#include <stdint.h>

// Deterministic sequence policy for the v34 favorite-spell selection channel.
// The first observation after attach/login only latches stale shared state. Each
// subsequent sequence change dispatches at most once. Zero and disabled requests
// are consumed without replay; active-tab membership is validated by the client
// capture layer immediately before the retail SetSelected call.
struct SpellSelectionChannel {
    uint32_t last_seq;
    bool initialized;

    SpellSelectionChannel() : last_seq(0), initialized(false) {}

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
