#include <cassert>
#include <cstdint>

#include "device_rebuild_policy.h"

static AcDeviceRebuildState Ready() {
    AcDeviceRebuildState State = {};
    State.lost_for_ms = AC_DEVICE_REBUILD_LOST_MS;
    State.display_ready = 1;
    State.session_connected_ms = AC_DEVICE_REBUILD_SESSION_MS;
    return State;
}

int main() {
    // A device lost for good, with a usable display: rebuild.
    AcDeviceRebuildState State = Ready();
    assert(AcShouldRebuildDevice(&State));

    // A fresh loss may still turn resettable: Reset gets its chance first.
    State = Ready();
    State.lost_for_ms = AC_DEVICE_REBUILD_LOST_MS - 1u;
    assert(!AcShouldRebuildDevice(&State));
    // No display (a disconnected session): nothing to create a device on.
    State = Ready();
    State.display_ready = 0;
    assert(!AcShouldRebuildDevice(&State));
    // An RDP connect's adapter appears about a second before devices can be created on it.
    State = Ready();
    State.session_connected_ms = AC_DEVICE_REBUILD_SESSION_MS - 1u;
    assert(!AcShouldRebuildDevice(&State));

    // A failed attempt is retried, but not every frame.
    State = Ready();
    State.attempted = 1;
    State.since_attempt_ms = AC_DEVICE_REBUILD_RETRY_MS - 1u;
    assert(!AcShouldRebuildDevice(&State));
    State.since_attempt_ms = AC_DEVICE_REBUILD_RETRY_MS;
    assert(AcShouldRebuildDevice(&State));

    assert(!AcShouldRebuildDevice(nullptr));
    return 0;
}
