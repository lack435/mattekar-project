#include "link_status_policy.h"

int main() {
    AcLinkStatusSessionTiming state{};
    state.next_ping_ms = 40000u;
    state.ping_requested_ms = 9000u;
    state.ping_requested_qpc = 1234;
    state.latency_sample_ms = 1000u;
    state.latency_ms = 27u;
    state.ping_pending = true;

    // The configured boundary is inclusive; the next millisecond is stale.
    if (!AcLinkStatus_HasFreshLatency(
            state, 1000u + AC_LINK_STATUS_SAMPLE_STALE_MS)) return 1;
    if (AcLinkStatus_HasFreshLatency(
            state, 1001u + AC_LINK_STATUS_SAMPLE_STALE_MS)) return 2;
    if (AcLinkStatus_HasFreshLatency(state, 999u)) return 3;

    // Logoff/disconnect clears every retained timing value. A later login
    // therefore requests a fresh ping immediately and cannot publish 27 ms.
    AcLinkStatus_ResetSessionTiming(&state);
    if (state.next_ping_ms != 0u || state.ping_requested_ms != 0u ||
        state.ping_requested_qpc != 0 || state.latency_sample_ms != 0u ||
        state.latency_ms != 0u || state.ping_pending) return 4;
    if (AcLinkStatus_HasFreshLatency(state, 5000u)) return 5;
    if (5000u < state.next_ping_ms) return 6;

    // Only a new-session response can make latency publishable again.
    state.latency_sample_ms = 6000u;
    state.latency_ms = 8u;
    if (!AcLinkStatus_HasFreshLatency(state, 6000u)) return 7;
    if (state.latency_ms != 8u) return 8;
    return 0;
}
