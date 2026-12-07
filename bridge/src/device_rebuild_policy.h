// device_rebuild_policy.h -- when the bridge rebuilds a Direct3D 9 device that Reset cannot bring
// back (re/offsets/display-reset.md, "Rebuilding the device").
//
// An RDP connect or disconnect gives the session a new display adapter, and a device made on the
// old one stays D3DERR_DEVICELOST for good. Retail can only Reset, so it waits forever. The bridge
// rebuilds instead, but only once that is the sure answer: the device has stayed lost for a while
// (a loss Reset will cure turns resettable within moments), a fresh IDirect3D9 can read the
// display, the session connected long enough ago for device creation to work, and an earlier
// failed attempt is not being retried in a tight loop.
//
// Pure (no Win32) so bridge/tests can check it.
#pragma once

#include <stdint.h>

const uint32_t AC_DEVICE_REBUILD_LOST_MS = 3000u;     // lost this long before rebuilding
const uint32_t AC_DEVICE_REBUILD_SESSION_MS = 3000u;  // session connected at least this long
const uint32_t AC_DEVICE_REBUILD_RETRY_MS = 5000u;    // between failed attempts

struct AcDeviceRebuildState {
    uint32_t lost_for_ms;           // retail has answered "lost" continuously for this long
    uint8_t display_ready;          // a fresh IDirect3D9 has an adapter whose mode query succeeds
    uint32_t session_connected_ms;  // since this session last connected (RDP or console logon)
    uint8_t attempted;              // an earlier attempt failed
    uint32_t since_attempt_ms;      // since that attempt
};

inline bool AcShouldRebuildDevice(const AcDeviceRebuildState* State) {
    if (!State) {
        return false;
    }
    if (State->lost_for_ms < AC_DEVICE_REBUILD_LOST_MS || !State->display_ready ||
        State->session_connected_ms < AC_DEVICE_REBUILD_SESSION_MS) {
        return false;
    }
    return !State->attempted || State->since_attempt_ms >= AC_DEVICE_REBUILD_RETRY_MS;
}
