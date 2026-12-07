// overlay_capture_policy.h -- when the Decal overlay is read back (#2856).
//
// Each capture ends in a synchronous GetRenderTargetData of the whole overlay at the REALTIME
// GPU class (#1438), and that readback is what the UE mirror pays for: measured at a 4K editor
// PIE, reading back every WORLD_SKIP frame (~30 Hz) cost 2-3 ms of UE GPU frame time, while
// the same 30 Hz draws with the readback skipped cost nothing measurable. Decal's UI is still
// most of the time, so the readback runs at the full rate only while the overlay is active:
// a recent readback found it changed, or input reached the client window (UE forwards the
// mouse only over opaque overlay pixels, ADR 0008 B1c). Otherwise it drops to an idle rate,
// so a change nobody is interacting with (a plugin's clock) shows up within the idle period.
//
// Pure (no D3D, no clock) so bridge/tests can run it; bridge/src/overlay_capture.cpp calls it
// on the render thread with GetTickCount deltas.
#pragma once

#include <stdint.h>

// The full rate while active (~30 Hz), as before #2856.
const uint32_t AC_OVERLAY_CAPTURE_ACTIVE_PERIOD_MS = 33u;
// The idle rate (~4 Hz): the most an unprompted change can lag.
const uint32_t AC_OVERLAY_CAPTURE_IDLE_PERIOD_MS = 250u;
// How long a change or an input keeps the full rate. Long enough to bridge the pauses in a
// drag or between keystrokes, which Decal may swallow before the bridge sees them.
const uint32_t AC_OVERLAY_CAPTURE_ACTIVE_HOLD_MS = 1000u;

// Whether this frame's overlay pass is read back. `has_captured` is false until the first
// capture since install (or since something forced a fresh one); `ms_since_activity` is the
// time since the last changed readback or input. In WORLD_SKIP the client draws only at the
// capture cadence (AC_WORLD_SKIP_DRAW_PERIOD_MS), so while active every drawn frame is read
// back: gating it again on the coarse GetTickCount clock would drop about every other one.
inline bool AcOverlayCaptureDue(bool world_skip, bool has_captured,
                                uint32_t ms_since_capture, uint32_t ms_since_activity) {
    if (!has_captured) return true;
    if (ms_since_activity < AC_OVERLAY_CAPTURE_ACTIVE_HOLD_MS) {
        return world_skip || ms_since_capture >= AC_OVERLAY_CAPTURE_ACTIVE_PERIOD_MS;
    }
    return ms_since_capture >= AC_OVERLAY_CAPTURE_IDLE_PERIOD_MS;
}

// Window messages that count as overlay input: the mouse and keyboard messages UE's B1c
// forwarding posts to the client window.
inline bool AcOverlayInputMessage(uint32_t message) {
    return (message >= 0x0200u && message <= 0x020Eu) ||  // WM_MOUSEFIRST..WM_MOUSELAST
           (message >= 0x0100u && message <= 0x0109u);    // WM_KEYFIRST..WM_KEYLAST
}
