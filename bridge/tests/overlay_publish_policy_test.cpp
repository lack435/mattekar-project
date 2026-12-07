#include <cassert>
#include <cstdint>
#include <cstring>
#include <vector>

#include "overlay_publish_policy.h"

static const uint32_t Width = 4u;
static const uint32_t Height = 3u;
static const uint32_t Format = 21u;
static const uint32_t Flags = AC_OVERLAY_PRESENT | AC_OVERLAY_PREMULTIPLIED;
// The driver pads the readback's rows; the published copy is tight.
static const uint32_t SourcePitch = Width * 4u + 8u;

static void Publish(AcOverlay& Published, const std::vector<uint8_t>& Source) {
    for (uint32_t Y = 0; Y < Height; ++Y) {
        memcpy(Published.pixels + Y * Width * 4u, Source.data() + Y * SourcePitch, Width * 4u);
    }
    Published.width = Width;
    Published.height = Height;
    Published.pitch = Width * 4u;
    Published.format = Format;
    Published.flags = Flags;
}

int main() {
    // The channel carries a full-size pixel buffer, too large for the stack.
    std::vector<uint8_t> Storage(sizeof(AcOverlay), 0u);
    AcOverlay& Published = *reinterpret_cast<AcOverlay*>(Storage.data());
    std::vector<uint8_t> Source(SourcePitch * Height, 0u);
    for (uint32_t Y = 0; Y < Height; ++Y) {
        for (uint32_t X = 0; X < Width * 4u; ++X) {
            Source[Y * SourcePitch + X] = static_cast<uint8_t>(Y * 16u + X);
        }
        // Row padding is not part of the frame: garbage there must not count as a change.
        Source[Y * SourcePitch + Width * 4u] = 0xEEu;
    }

    // Nothing published yet (or Original View retired the channel): publish.
    assert(!AcOverlay_PublishedFrameMatches(&Published, Width, Height, Format, Flags,
                                            Source.data(), SourcePitch));
    Publish(Published, Source);
    // The same capture again is not republished, whatever is in the padding.
    Source[SourcePitch + Width * 4u + 1u] = 0x11u;
    assert(AcOverlay_PublishedFrameMatches(&Published, Width, Height, Format, Flags,
                                           Source.data(), SourcePitch));

    // Any changed pixel, including the very last byte, is republished.
    Source[(Height - 1u) * SourcePitch + Width * 4u - 1u] ^= 0x01u;
    assert(!AcOverlay_PublishedFrameMatches(&Published, Width, Height, Format, Flags,
                                            Source.data(), SourcePitch));
    Source[(Height - 1u) * SourcePitch + Width * 4u - 1u] ^= 0x01u;

    // So is a new size (a client resolution change), format or flag set.
    assert(!AcOverlay_PublishedFrameMatches(&Published, Width, Height - 1u, Format, Flags,
                                            Source.data(), SourcePitch));
    assert(!AcOverlay_PublishedFrameMatches(&Published, Width, Height, 22u, Flags,
                                            Source.data(), SourcePitch));
    assert(!AcOverlay_PublishedFrameMatches(&Published, Width, Height, Format,
                                            AC_OVERLAY_PRESENT, Source.data(), SourcePitch));
    // Original View retires the channel by zeroing its size: the next capture republishes.
    Published.width = 0u;
    Published.height = 0u;
    assert(!AcOverlay_PublishedFrameMatches(&Published, Width, Height, Format, Flags,
                                            Source.data(), SourcePitch));
    assert(!AcOverlay_PublishedFrameMatches(nullptr, Width, Height, Format, Flags,
                                            Source.data(), SourcePitch));
    return 0;
}
