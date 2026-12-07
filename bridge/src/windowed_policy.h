// windowed_policy.h -- keep acclient's D3D9 device windowed (ADR 0006 launch path, #1937).
//
// The retail client reads its display mode from [Display] FullScreen= in the player's
// %USERPROFILE%\Documents\Asheron's Call\UserPreferences.ini, and a fresh AC install
// defaults to FullScreen=True. A fullscreen-exclusive device cannot live in a hidden
// client: it grabs the screen, fails to start ("fatal DirectX issue") or loses its
// device once the bridge hides the window, so EndScene never runs and the bridge never
// publishes. Mattekar always hides the client and draws through UE, so the client has
// no reason to go fullscreen -- and the player's preference file must stay untouched
// (they may still play the retail client fullscreen outside Mattekar).
//
// The client already has a gate for this. Device::LoadDisplayPreferences (RVA 0x39370)
// copies the preferences into the RenderDevicePresentation that every device creation
// and reset uses (Device::Init, StartupGraphicsEngine, ChangePresentation,
// ForceDisplayResolution all call it), and ends with:
//
//   0x4393E4  8A 0D 02 8B 81 00  mov  cl, byte ptr [0x818B02]  ; g_bAllowFullScreenMode
//   0x4393EA  84 C9              test cl, cl
//   0x4393EC  75 04              jne  0x4393F2                 ; allowed -> keep FullScreen
//   0x4393EE  C6 40 0C 00        mov  byte ptr [eax+0x0C], 0   ; presentation.FullScreen = 0
//   0x4393F2  B0 01              mov  al, 1
//   0x4393F4  C3                 ret
//
// Setting the JNE's displacement to 0 makes both outcomes fall through to the store, so
// the presentation is always windowed. The preference global (0x818B68) is never
// written, so the client saves the player's FullScreen= back unchanged on exit.
//
// Pure functions of their inputs (no Win32, no process handles) so the scan is
// unit-testable in bridge/tests; the Win32 half lives in bridge/tools/windowed_patch.h.
// re/offsets/windowed-mode.md has the disassembly and the other readers of the flag.
#pragma once

#include <stddef.h>

// Byte signature of the site. Index AC_WINDOWED_PATCH_INDEX is a WILDCARD -- it is the
// displacement byte we classify (and write), so the signature matches both a stock
// client and one already patched.
const unsigned char AC_WINDOWED_SIGNATURE[] = {
    0x8A, 0x0D, 0x02, 0x8B, 0x81, 0x00,  // mov  cl, byte ptr [0x818B02]
    0x84, 0xC9,                          // test cl, cl
    0x75, 0x00,                          // jne  rel8 -- [9] is the displacement
    0xC6, 0x40, 0x0C, 0x00,              // mov  byte ptr [eax+0x0C], 0
    0xB0, 0x01,                          // mov  al, 1
    0xC3                                 // ret
};
const size_t AC_WINDOWED_SIGNATURE_SIZE = sizeof(AC_WINDOWED_SIGNATURE);
const size_t AC_WINDOWED_PATCH_INDEX = 9;

const unsigned char AC_WINDOWED_STOCK_BYTE = 0x04;  // jne over the store -- fullscreen allowed
const unsigned char AC_WINDOWED_PATCH_BYTE = 0x00;  // jne +0 -- the store always runs

// How far into the image to scan. The single match sits at +0x393E4 in .text.
const size_t AC_WINDOWED_SCAN_BYTES = 0x40000;

enum AcWindowedState {
    AC_WINDOWED_NOT_FOUND = 0,   // no such site -- not a client build we recognize
    AC_WINDOWED_AMBIGUOUS,       // more than one match -- refuse to guess which
    AC_WINDOWED_UNPATCHED,       // stock displacement: write the patch byte
    AC_WINDOWED_ALREADY,         // already patched (an earlier call, or another tool)
    AC_WINDOWED_UNKNOWN_BRANCH   // some other displacement -- unrecognized build
};

struct AcWindowedSite {
    AcWindowedState state;
    size_t patch_offset;  // offset of the displacement byte; meaningless unless found
};

// Scan `image` (the first AC_WINDOWED_SCAN_BYTES of the mapped client, or less) for the
// site and classify its displacement byte. Matching is exhaustive rather than first-hit:
// a second match means the signature no longer identifies one place.
inline AcWindowedSite AcFindWindowedSite(const unsigned char* image, size_t size) {
    AcWindowedSite site;
    site.state = AC_WINDOWED_NOT_FOUND;
    site.patch_offset = 0;
    if (!image || size < AC_WINDOWED_SIGNATURE_SIZE) return site;

    size_t matches = 0;
    size_t first = 0;
    const size_t last = size - AC_WINDOWED_SIGNATURE_SIZE;
    for (size_t i = 0; i <= last; ++i) {
        size_t j = 0;
        for (; j < AC_WINDOWED_SIGNATURE_SIZE; ++j) {
            if (j == AC_WINDOWED_PATCH_INDEX) continue;   // wildcard
            if (image[i + j] != AC_WINDOWED_SIGNATURE[j]) break;
        }
        if (j != AC_WINDOWED_SIGNATURE_SIZE) continue;
        if (matches++ == 0) first = i;
        else { site.state = AC_WINDOWED_AMBIGUOUS; return site; }
    }
    if (matches == 0) return site;

    site.patch_offset = first + AC_WINDOWED_PATCH_INDEX;
    const unsigned char displacement = image[site.patch_offset];
    if (displacement == AC_WINDOWED_STOCK_BYTE)      site.state = AC_WINDOWED_UNPATCHED;
    else if (displacement == AC_WINDOWED_PATCH_BYTE) site.state = AC_WINDOWED_ALREADY;
    else                                             site.state = AC_WINDOWED_UNKNOWN_BRANCH;
    return site;
}
