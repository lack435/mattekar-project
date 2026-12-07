// link_status_policy.h -- pure ADR 0039 retained-session timing policy.
#pragma once

#include <stdint.h>

static const uint64_t AC_LINK_STATUS_SAMPLE_STALE_MS = 120000u;

struct AcLinkStatusSessionTiming {
    uint64_t next_ping_ms = 0u;
    uint64_t ping_requested_ms = 0u;
    int64_t ping_requested_qpc = 0;
    uint64_t latency_sample_ms = 0u;
    uint32_t latency_ms = 0u;
    bool ping_pending = false;
};

inline void AcLinkStatus_ResetSessionTiming(AcLinkStatusSessionTiming* state) {
    *state = AcLinkStatusSessionTiming{};
}

inline bool AcLinkStatus_HasFreshLatency(
        const AcLinkStatusSessionTiming& state, uint64_t now_ms) {
    return state.latency_sample_ms != 0u &&
        now_ms >= state.latency_sample_ms &&
        now_ms - state.latency_sample_ms <= AC_LINK_STATUS_SAMPLE_STALE_MS;
}
