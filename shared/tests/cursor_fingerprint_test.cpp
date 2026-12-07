// Runnable check (CI compiles AND executes this, for both arches) that the OS-free
// cursor-artwork fingerprint hashes the checked-in known vectors to fixed values.
// This is what actually pins the C hash to the Python mirror in
// tools/harness/cursor_cert.py: both compute these exact vectors to these exact
// constants. contract_assert.cpp is compile-only and cannot enforce a runtime value.
//
// No shared-memory struct is stack-allocated here, so unlike contract_assert this
// exe runs without overflowing the default stack.
#include <cstdint>
#include <cstdio>

#include "ac_cursor_fingerprint.h"

int main()
{
    const unsigned char mask[4] = { 0x00u, 0x11u, 0x22u, 0x33u };
    const unsigned char color[2] = { 0xAAu, 0xBBu };

    // Color cursor: 32x32x32 color plane + 32x64 mask.
    const uint64_t colorHash =
        AcCursorFingerprint_Hash(32u, 32u, 32u, 32u, 64u, mask, 4u, color, 2u);
    if (colorHash != 0x53F6347B5D1E751Cull) {
        std::printf("color fingerprint 0x%016llX != 0x53F6347B5D1E751C\n",
            (unsigned long long)colorHash);
        return 1;
    }

    // Monochrome cursor: no color plane (hbmColor == NULL), 32x64 mask only.
    const uint64_t monoHash =
        AcCursorFingerprint_Hash(0u, 0u, 0u, 32u, 64u, mask, 4u, 0, 0u);
    if (monoHash != 0x5CF4AEC49C2C1ADDull) {
        std::printf("mono fingerprint 0x%016llX != 0x5CF4AEC49C2C1ADD\n",
            (unsigned long long)monoHash);
        return 1;
    }

    // A distinct handle/artwork must hash differently (a one-byte mask change).
    const unsigned char mask2[4] = { 0x00u, 0x11u, 0x22u, 0x34u };
    if (AcCursorFingerprint_Hash(0u, 0u, 0u, 32u, 64u, mask2, 4u, 0, 0u) == monoHash) {
        std::printf("distinct artwork collided with the mono vector\n");
        return 1;
    }

    // Widget-path digest known vectors (C1b-3), pinned to the Python mirror cc.widget_path_digest.
    {
        const char* path[2] = { "SViewport", "SOverlay" };
        const uint32_t pathLens[2] = { 9u, 8u };
        const uint32_t pathDigest = AcCursorPathDigest_Hash(path, pathLens, 2u);
        if (pathDigest != 0xB58C54F0u) {
            std::printf("path digest 0x%08X != 0xB58C54F0\n", (unsigned)pathDigest);
            return 1;
        }
        const char* cap[1] = { "SButton" };
        const uint32_t capLens[1] = { 7u };
        if (AcCursorPathDigest_Hash(cap, capLens, 1u) != 0x78CB832Bu) {
            std::printf("capture digest mismatch\n");
            return 1;
        }
        // Empty path -> 0; a non-ASCII byte -> 0 (untrusted).
        if (AcCursorPathDigest_Hash(0, 0, 0u) != 0u) { std::printf("empty digest != 0\n"); return 1; }
        const char* bad[1] = { "\x80" };
        const uint32_t badLens[1] = { 1u };
        if (AcCursorPathDigest_Hash(bad, badLens, 1u) != 0u) {
            std::printf("non-ascii digest != 0\n"); return 1;
        }
    }

    return 0;
}
