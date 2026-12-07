// client_display_policy.h -- the hidden client's display size follows UE's viewport (#2836).
//
// The retail client renders at the player's UserPreferences.ini resolution (often 1024x768),
// and both full-frame transports carry that frame to UE: Original View (ADR 0022) aspect-fits
// it with letterbox bars, and the Decal overlay (ADR 0008) scales it to fit, so a Decal
// window cannot reach the viewport's edges. In world the bridge instead forces a resolution of
// UE's aspect through the client's own Device::ForceDisplayResolution -- the override retail
// uses to pin character select to 800x600 -- which never writes the player's preferences.
//
// Pure functions of their inputs (no Win32, no client memory) so bridge/tests can run them;
// bridge/src/client_display.cpp reads the client and calls the function.
// re/offsets/client-display-resolution.md has the disassembly.
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// Retail's own floor: Device::LoadDisplayPreferences rejects a preference below 800x600, and
// the 2D UI is laid out for at least that much.
#define AC_CLIENT_DISPLAY_MIN_W 800u
#define AC_CLIENT_DISPLAY_MIN_H 600u

// The transports' share of the ceiling (the client's screen is the other; see Fit): raising
// both transports' maxima raises it.
#define AC_CLIENT_DISPLAY_MAX_W \
    (AC_LEGACY_FRAME_MAX_W < AC_OVERLAY_MAX_W ? AC_LEGACY_FRAME_MAX_W : AC_OVERLAY_MAX_W)
#define AC_CLIENT_DISPLAY_MAX_H \
    (AC_LEGACY_FRAME_MAX_H < AC_OVERLAY_MAX_H ? AC_LEGACY_FRAME_MAX_H : AC_OVERLAY_MAX_H)

// The force argument's low byte is stored verbatim in the client's force flag (0x8381A0), and
// every reader only tests it for nonzero; retail itself writes 0 or 1. A bridge forces with 2,
// so the flag says who owns the override -- surviving a bridge hot-swap, whatever the size
// (re/offsets/client-display-resolution.md).
#define AC_CLIENT_DISPLAY_FORCE_BRIDGE 2u

// Every change resets the client's D3D device, so a window drag waits for the size to settle.
#define AC_CLIENT_DISPLAY_SETTLE_MS 500u

typedef struct AcClientDisplaySize {
    uint32_t width;
    uint32_t height;
} AcClientDisplaySize;

static inline uint32_t AcClientDisplay_Scale(uint32_t value, uint32_t numerator,
                                             uint32_t denominator) {
    return static_cast<uint32_t>(
        (static_cast<uint64_t>(value) * numerator + denominator / 2u) / denominator);
}

// The client resolution for a UE viewport: the viewport's aspect, scaled down to fit the
// ceiling, scaled up to retail's floor, then clamped to the ceiling (only an aspect too
// extreme for both bounds loses its shape). {0, 0} means no request.
//
// The ceiling is the transports' maximum AND the screen as the client measures it
// (GetSystemMetrics SM_CXSCREEN/SM_CYSCREEN inside the DPI-unaware client, so 1536x864 on a
// 1080p display at 125%): RenderDeviceD3D::SetupPresentation (0x5A3560) rejects a windowed
// backbuffer larger than that with a modal "Game Error", and Device::ChangePresentation then
// exits the process. An unknown screen (0) is no request.
static inline AcClientDisplaySize AcClientDisplay_Fit(uint32_t view_width, uint32_t view_height,
                                                      uint32_t screen_width,
                                                      uint32_t screen_height) {
    AcClientDisplaySize size = {0u, 0u};
    if (view_width == 0u || view_height == 0u || screen_width == 0u || screen_height == 0u) {
        return size;
    }
    const uint32_t max_width =
        screen_width < AC_CLIENT_DISPLAY_MAX_W ? screen_width : AC_CLIENT_DISPLAY_MAX_W;
    const uint32_t max_height =
        screen_height < AC_CLIENT_DISPLAY_MAX_H ? screen_height : AC_CLIENT_DISPLAY_MAX_H;
    size.width = view_width;
    size.height = view_height;
    if (size.width > max_width || size.height > max_height) {
        // Wider than the ceiling's aspect: width binds; otherwise height does.
        if (static_cast<uint64_t>(view_width) * max_height >=
            static_cast<uint64_t>(view_height) * max_width) {
            size.width = max_width;
            size.height = AcClientDisplay_Scale(view_height, max_width, view_width);
        } else {
            size.height = max_height;
            size.width = AcClientDisplay_Scale(view_width, max_height, view_height);
        }
    }
    if (size.width < AC_CLIENT_DISPLAY_MIN_W || size.height < AC_CLIENT_DISPLAY_MIN_H) {
        // Grow by whichever factor lifts both sides to the floor.
        if (static_cast<uint64_t>(size.height) * AC_CLIENT_DISPLAY_MIN_W >=
            static_cast<uint64_t>(size.width) * AC_CLIENT_DISPLAY_MIN_H) {
            size.height = AcClientDisplay_Scale(size.height, AC_CLIENT_DISPLAY_MIN_W, size.width);
            size.width = AC_CLIENT_DISPLAY_MIN_W;
        } else {
            size.width = AcClientDisplay_Scale(size.width, AC_CLIENT_DISPLAY_MIN_H, size.height);
            size.height = AC_CLIENT_DISPLAY_MIN_H;
        }
    }
    if (size.width > max_width) size.width = max_width;
    if (size.height > max_height) size.height = max_height;
    if (size.width < 1u) size.width = 1u;
    if (size.height < 1u) size.height = 1u;
    return size;
}

typedef struct AcClientDisplayState {
    AcClientDisplaySize target;     // AcClientDisplay_Fit of UE's request
    uint32_t target_stable_ms;      // how long the target has been unchanged
    int in_world;
    int original_view_requested;    // ADR 0022 raw request: a reset would cut the live frame
    int engine_started;             // Render* set and the graphics engine started
    uint32_t forced;                // the client's force flag byte (0x8381A0): 0, retail's 1, or a bridge's 2
    AcClientDisplaySize forced_size;     // the forced size (0x818B04 / 0x818B08)
    AcClientDisplaySize current;         // the frame buffer's size now
} AcClientDisplayState;

// Whether to call ForceDisplayResolution(AC_CLIENT_DISPLAY_FORCE_BRIDGE, target) this tick.
static inline int AcClientDisplay_ShouldApply(const AcClientDisplayState* s) {
    if (!s || s->target.width == 0u || s->target.height == 0u) return 0;
    if (!s->in_world || s->original_view_requested || !s->engine_started) return 0;
    if (s->target_stable_ms < AC_CLIENT_DISPLAY_SETTLE_MS) return 0;
    if (s->current.width == s->target.width && s->current.height == s->target.height) return 0;
    if (s->forced == AC_CLIENT_DISPLAY_FORCE_BRIDGE) {
        // Already asked for this size and the device did not take it: one reset per target,
        // never a reset every tick. Any other bridge-forced size (this bridge's, or one
        // ejected before it) is replaced.
        if (s->forced_size.width == s->target.width &&
            s->forced_size.height == s->target.height) return 0;
    } else if (s->forced != 0u) {
        // The client's own force (character select's 800x600 as the session ends, possibly a
        // frame before the published in-world flag drops): leave it. World entry clears the
        // flag, and the next tick applies.
        return 0;
    }
    return 1;
}
