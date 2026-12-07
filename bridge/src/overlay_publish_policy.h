// overlay_publish_policy.h -- publish the Decal overlay only when it changed (#2836 follow-up).
//
// The overlay is read back about 30 times a second, but Decal's UI is mostly still, and every
// new sequence makes UE copy, convert and upload the whole frame on its game thread (about
// 7.6 ms per update at 1920x1080 in a DebugGame editor). A capture identical to the published
// frame -- same size, format, flags and pixels -- is therefore not republished.
//
// Pure (no D3D) so bridge/tests can run it; bridge/src/overlay_capture.cpp calls it on the
// render thread, the overlay's only writer.
#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

// Whether `published` already holds this capture. `source` is the readback, `source_pitch`
// bytes per row (the driver may pad it); the published copy is tight (width * 4).
static inline int AcOverlay_PublishedFrameMatches(const AcOverlay* published,
                                                  uint32_t width, uint32_t height,
                                                  uint32_t format, uint32_t flags,
                                                  const uint8_t* source,
                                                  uint32_t source_pitch) {
    if (!published || !source) return 0;
    const uint32_t row_bytes = width * 4u;
    if (published->width != width || published->height != height ||
        published->pitch != row_bytes || published->format != format ||
        published->flags != flags) {
        return 0;
    }
    for (uint32_t y = 0; y < height; ++y) {
        if (memcmp(published->pixels + y * row_bytes, source + y * source_pitch, row_bytes) != 0) {
            return 0;
        }
    }
    return 1;
}
