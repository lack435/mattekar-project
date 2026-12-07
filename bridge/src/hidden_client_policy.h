// hidden_client_policy.h -- the legacy window never shows while Mattekar hides it (#1939).
//
// A hosted client runs hidden (AC_BRIDGE_HIDE=1; bridge/src/window_hide.cpp), but the
// bridge is injected only at the character list, and the client makes its own window
// visible in two places:
//
// 1. Device::Init (RVA 0x3BA60) creates the window. Its fifth argument is a "show" flag,
//    read twice and nowhere else: it adds WS_VISIBLE to the CreateWindowExA style
//    (0x43BC17..0x43BC26), and it gates the block after creation that calls ShowWindow
//    (SW_SHOWNORMAL), UpdateWindow, SetForegroundWindow, SetActiveWindow and SetWindowPos
//    with SWP_SHOWWINDOW (0x43BDA5..0x43BE0B). Its one caller passes a constant 1:
//
//      0x4119D7  68 B4 83 81 00  push 0x8183B4
//      0x4119DC  6A 01           push 1            ; show -- [6] is its immediate
//      0x4119DE  85 C9           test ecx, ecx
//      0x4119E0  0F 95 C1        setne cl
//      0x4119E3  68 58 02 00 00  push 600
//      0x4119E8  68 20 03 00 00  push 800
//      0x4119ED  50              push eax
//      0x4119EE  51              push ecx
//      0x4119EF  E8 6C A0 02 00  call Device::Init (0x43BA60)
//
//    Pushing 0 creates the window without WS_VISIBLE and skips the whole show block, so it
//    is never shown, activated or given the foreground. (Patching only the ShowWindow
//    argument would not do: the window is already visible from its creation style, and
//    the SetWindowPos after it shows it too.)
//
// 2. Device::ChangePresentation (RVA 0x3A510) runs when the character list first comes
//    up, on world entry and on the way back to the character list. It rewrites the window
//    style with WS_VISIBLE set -- SetWindowLongA(hwnd, GWL_STYLE, style) through the
//    pointer at 0x8373B0 -- then calls SetWindowPos with SWP_FRAMECHANGED, which shows a
//    hidden window (the first run can come before the bridge is injected):
//
//      0x43A569  8A 44 24 68        mov  al, byte ptr [esp+0x68]   ; presentation.FullScreen
//      0x43A56D  8B 0D A4 81 83 00  mov  ecx, dword ptr [0x8381A4] ; the game hwnd
//      0x43A573  F6 D8              neg  al
//      0x43A575  1B C0              sbb  eax, eax
//      0x43A577  25 00 00 36 7F     and  eax, 0x7F360000
//      0x43A57C  05 00 00 CA 12     add  eax, 0x12CA0000   ; [23] is the top byte
//      0x43A581  50                 push eax               ; windowed 0x12CA0000,
//      0x43A582  6A F0              push -16 (GWL_STYLE)   ; fullscreen 0x92000000
//      0x43A584  51                 push ecx
//      0x43A585  FF 15 B0 73 83 00  call [0x8373B0]        ; SetWindowLongA
//
//    Top byte 0x12 -> 0x02 drops WS_VISIBLE from both styles and changes nothing else.
//
// Both are code bytes patched while the client is suspended, before it runs
// (bridge/tools/hidden_start_patch.h), and only when the launcher is going to hide the
// client, so a visible developer launch still shows it. Once injected, the bridge also
// makes every later style rewrite keep the window's current visibility (AcClientStyle
// below, from the hooked Device::WndProc's WM_STYLECHANGING): a patched client the host
// re-shows (host death, a policy flip to visible) stays visible, and an unpatched client
// hidden at run time stays hidden. The SetWindowPos that follows still activates the
// hidden window, so the bridge then hands the foreground back to the application that had
// it (AcShouldReturnForeground, WM_ACTIVATEAPP).
//
// Pure functions of their inputs (no Win32) so they are unit-testable in bridge/tests.
// re/offsets/hidden-client.md has the disassembly and the live evidence.
#pragma once

#include <stddef.h>
#include <stdint.h>

// One patchable code byte: a signature whose byte at `patch_index` is a WILDCARD -- the
// byte we classify (and write), so the signature matches a stock client and a patched one.
struct AcCodeByteSpec {
    const unsigned char* signature;
    size_t signature_size;
    size_t patch_index;
    unsigned char stock_byte;
    unsigned char patch_byte;
};

// Device::Init's call site; [6] is the show argument.
const unsigned char AC_HIDDEN_START_SIGNATURE[] = {
    0x68, 0xB4, 0x83, 0x81, 0x00,  // push 0x8183B4
    0x6A, 0x01,                    // push 1 -- [6] is the show argument
    0x85, 0xC9,                    // test ecx, ecx
    0x0F, 0x95, 0xC1,              // setne cl
    0x68, 0x58, 0x02, 0x00, 0x00,  // push 600
    0x68, 0x20, 0x03, 0x00, 0x00,  // push 800
    0x50,                          // push eax
    0x51,                          // push ecx
    0xE8, 0x6C, 0xA0, 0x02, 0x00   // call Device::Init
};
const size_t AC_HIDDEN_START_PATCH_INDEX = 6;
const unsigned char AC_HIDDEN_START_STOCK_BYTE = 0x01;  // show the window
const unsigned char AC_HIDDEN_START_PATCH_BYTE = 0x00;  // create it hidden, never show it

// Device::ChangePresentation's style; [23] is the top byte of the windowed style.
const unsigned char AC_HIDDEN_STYLE_SIGNATURE[] = {
    0x8A, 0x44, 0x24, 0x68,              // mov  al, byte ptr [esp+0x68]
    0x8B, 0x0D, 0xA4, 0x81, 0x83, 0x00,  // mov  ecx, dword ptr [0x8381A4]
    0xF6, 0xD8,                          // neg  al
    0x1B, 0xC0,                          // sbb  eax, eax
    0x25, 0x00, 0x00, 0x36, 0x7F,        // and  eax, 0x7F360000
    0x05, 0x00, 0x00, 0xCA, 0x12,        // add  eax, 0x12CA0000 -- [23] is the top byte
    0x50,                                // push eax
    0x6A, 0xF0,                          // push -16 (GWL_STYLE)
    0x51,                                // push ecx
    0xFF, 0x15, 0xB0, 0x73, 0x83, 0x00   // call [0x8373B0] (SetWindowLongA)
};
const size_t AC_HIDDEN_STYLE_PATCH_INDEX = 23;
const unsigned char AC_HIDDEN_STYLE_STOCK_BYTE = 0x12;  // WS_VISIBLE | WS_CLIPCHILDREN
const unsigned char AC_HIDDEN_STYLE_PATCH_BYTE = 0x02;  // WS_CLIPCHILDREN only

// How far into the image to scan. The matches sit at +0x119D7 and +0x3A569 in .text.
const size_t AC_HIDDEN_CLIENT_SCAN_BYTES = 0x40000;

const AcCodeByteSpec AC_HIDDEN_START_SITE = {
    AC_HIDDEN_START_SIGNATURE, sizeof(AC_HIDDEN_START_SIGNATURE), AC_HIDDEN_START_PATCH_INDEX,
    AC_HIDDEN_START_STOCK_BYTE, AC_HIDDEN_START_PATCH_BYTE
};
const AcCodeByteSpec AC_HIDDEN_STYLE_SITE = {
    AC_HIDDEN_STYLE_SIGNATURE, sizeof(AC_HIDDEN_STYLE_SIGNATURE), AC_HIDDEN_STYLE_PATCH_INDEX,
    AC_HIDDEN_STYLE_STOCK_BYTE, AC_HIDDEN_STYLE_PATCH_BYTE
};

enum AcCodeByteState {
    AC_CODE_BYTE_NOT_FOUND = 0,   // no such site -- not a client build we recognize
    AC_CODE_BYTE_AMBIGUOUS,       // more than one match -- refuse to guess which
    AC_CODE_BYTE_UNPATCHED,       // stock byte: write the patch byte
    AC_CODE_BYTE_ALREADY,         // already patched (an earlier call)
    AC_CODE_BYTE_UNKNOWN          // some other value -- unrecognized build
};

struct AcCodeByteSite {
    AcCodeByteState state;
    size_t patch_offset;  // offset of the wildcard byte; meaningless unless found
};

// Scan `image` (the first AC_HIDDEN_CLIENT_SCAN_BYTES of the mapped client, or less) for
// `spec` and classify its wildcard byte. Matching is exhaustive rather than first-hit: a
// second match means the signature no longer identifies one place.
inline AcCodeByteSite AcFindCodeByteSite(const AcCodeByteSpec& spec,
                                         const unsigned char* image, size_t size) {
    AcCodeByteSite site;
    site.state = AC_CODE_BYTE_NOT_FOUND;
    site.patch_offset = 0;
    if (!image || size < spec.signature_size) {
        return site;
    }

    size_t matches = 0;
    size_t first = 0;
    const size_t last = size - spec.signature_size;
    for (size_t i = 0; i <= last; ++i) {
        size_t j = 0;
        for (; j < spec.signature_size; ++j) {
            if (j == spec.patch_index) {
                continue;   // wildcard
            }
            if (image[i + j] != spec.signature[j]) {
                break;
            }
        }
        if (j != spec.signature_size) {
            continue;
        }
        if (matches++ == 0) {
            first = i;
        } else {
            site.state = AC_CODE_BYTE_AMBIGUOUS;
            return site;
        }
    }
    if (matches == 0) {
        return site;
    }

    site.patch_offset = first + spec.patch_index;
    const unsigned char value = image[site.patch_offset];
    if (value == spec.stock_byte) {
        site.state = AC_CODE_BYTE_UNPATCHED;
    } else if (value == spec.patch_byte) {
        site.state = AC_CODE_BYTE_ALREADY;
    } else {
        site.state = AC_CODE_BYTE_UNKNOWN;
    }
    return site;
}

const uint32_t AC_WINDOW_STYLE_VISIBLE = 0x10000000u;  // WS_VISIBLE

// The style a client style rewrite (WM_STYLECHANGING, GWL_STYLE) should carry on: the new
// style with the window's CURRENT visibility. The client's rewrites only mean to change the
// frame, so they never show a hidden window or hide a shown one.
inline uint32_t AcClientStyle(bool bVisibleNow, uint32_t NewStyle) {
    if (bVisibleNow) {
        return NewStyle | AC_WINDOW_STYLE_VISIBLE;
    }
    return NewStyle & ~AC_WINDOW_STYLE_VISIBLE;
}

// Whether the hidden client should hand the foreground back to the application it just took
// it from. ChangePresentation's SetWindowPos activates the window on world entry and on the
// way back to the character list (WM_ACTIVATEAPP inside that call, even with SWP_NOACTIVATE
// forced), and a HIDDEN active window holds the keyboard Mattekar needs. Only a window the
// hide policy holds hidden gives it back, and only to another thread (0 = unknown).
inline bool AcShouldReturnForeground(bool bKeepHidden, bool bVisibleNow, bool bActivated,
                                     uint32_t OtherThread, uint32_t OwnThread) {
    return bKeepHidden && !bVisibleNow && bActivated && OtherThread != 0 &&
           OtherThread != OwnThread;
}
