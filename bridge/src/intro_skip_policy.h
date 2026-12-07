// intro_skip_policy.h -- locate acclient's intro-movie branch (ADR 0006 launch path).
//
// The retail client opens with Turbine's intro movies before it will show the login /
// character list. Decal has shipped an option to skip them for years; its
// clientpatches.xml "SplashDisable" entry is a byte signature plus a single-byte
// replacement. Mattekar always hides the client and drives it through the bridge, so
// there is never a reason to sit through them: every acclient spawn boundary in this
// repo applies the same patch at process creation.
//
// The site, in gmIntroUI::gmIntroUI (2015 build, +0xEE810 -- the one match in the
// image):
//
//     push 0x10000047               ; the intro playlist's DID
//     mov  ecx, eax
//     call dword ptr [edx+0xD0]     ; media lookup -> bool in al
//     test al, al
//     je   0x4EE8F0                 ; lookup FAILED -> queue nothing
//     ...                           ; the enqueue loop, only reached on success
//   0x4EE8F0:                       ; carry on with an EMPTY playlist
//
// An empty playlist is a supported state: further down the constructor the empty-list
// case posts the mode's own advance message, so the intro finishes immediately. Turning
// that JE (0F 84) into a JNE (0F 85) sends the SUCCESS case -- the only case that
// happens with intact dats -- down the no-movies path. Nothing else is touched.
//
// Pure functions of their inputs (no Win32, no process handles) so the scan is
// unit-testable in bridge/tests; the Win32 half lives in bridge/tools/intro_skip.h.
#pragma once

#include <stddef.h>

// Byte signature of the site. Index AC_INTRO_SKIP_BRANCH_INDEX is a WILDCARD -- it is
// the condition byte we classify (and write), so the signature matches both a stock
// client and one Decal has already patched.
const unsigned char AC_INTRO_SKIP_SIGNATURE[] = {
    0x68, 0x47, 0x00, 0x00, 0x10,        // push 0x10000047
    0x8B, 0xC8,                          // mov  ecx, eax
    0xFF, 0x92, 0xD0, 0x00, 0x00, 0x00,  // call dword ptr [edx+0xD0]
    0x84, 0xC0,                          // test al, al
    0x0F, 0x00,                          // j<cc> rel32 -- [16] is the condition
    0xCB, 0x00, 0x00, 0x00               // ... past the enqueue loop
};
const size_t AC_INTRO_SKIP_SIGNATURE_SIZE = sizeof(AC_INTRO_SKIP_SIGNATURE);
const size_t AC_INTRO_SKIP_BRANCH_INDEX = 16;

const unsigned char AC_INTRO_SKIP_STOCK_BYTE = 0x84;  // JE  -- movies play
const unsigned char AC_INTRO_SKIP_PATCH_BYTE = 0x85;  // JNE -- movies skipped

// How far into the image to scan. Decal's own SplashDisableMaxOffset; the single match
// sits at +0xEE810, comfortably inside it, and a bounded scan keeps a stray match in
// unrelated data out of reach.
const size_t AC_INTRO_SKIP_SCAN_BYTES = 0xF0000;

enum AcIntroSkipState {
    AC_INTRO_SKIP_NOT_FOUND = 0,   // no such site -- not a client build we recognize
    AC_INTRO_SKIP_AMBIGUOUS,       // more than one match -- refuse to guess which
    AC_INTRO_SKIP_UNPATCHED,       // stock JE: write the patch byte
    AC_INTRO_SKIP_ALREADY,         // already JNE (Decal's SplashDisable got there first)
    AC_INTRO_SKIP_UNKNOWN_BRANCH   // some other condition byte -- unrecognized build
};

struct AcIntroSkipSite {
    AcIntroSkipState state;
    size_t branch_offset;  // offset of the condition byte; meaningless unless found
};

// Scan `image` (the first AC_INTRO_SKIP_SCAN_BYTES of the mapped client, or less) for
// the site and classify its condition byte. Matching is exhaustive rather than
// first-hit: a second match means the signature no longer identifies one place, and
// patching the first one would be a guess.
inline AcIntroSkipSite AcFindIntroSkipSite(const unsigned char* image, size_t size) {
    AcIntroSkipSite site;
    site.state = AC_INTRO_SKIP_NOT_FOUND;
    site.branch_offset = 0;
    if (!image || size < AC_INTRO_SKIP_SIGNATURE_SIZE) return site;

    size_t matches = 0;
    size_t first = 0;
    const size_t last = size - AC_INTRO_SKIP_SIGNATURE_SIZE;
    for (size_t i = 0; i <= last; ++i) {
        size_t j = 0;
        for (; j < AC_INTRO_SKIP_SIGNATURE_SIZE; ++j) {
            if (j == AC_INTRO_SKIP_BRANCH_INDEX) continue;   // wildcard
            if (image[i + j] != AC_INTRO_SKIP_SIGNATURE[j]) break;
        }
        if (j != AC_INTRO_SKIP_SIGNATURE_SIZE) continue;
        if (matches++ == 0) first = i;
        else { site.state = AC_INTRO_SKIP_AMBIGUOUS; return site; }
    }
    if (matches == 0) return site;

    site.branch_offset = first + AC_INTRO_SKIP_BRANCH_INDEX;
    const unsigned char branch = image[site.branch_offset];
    if (branch == AC_INTRO_SKIP_STOCK_BYTE)      site.state = AC_INTRO_SKIP_UNPATCHED;
    else if (branch == AC_INTRO_SKIP_PATCH_BYTE) site.state = AC_INTRO_SKIP_ALREADY;
    else                                         site.state = AC_INTRO_SKIP_UNKNOWN_BRANCH;
    return site;
}
