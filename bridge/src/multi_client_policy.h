// multi_client_policy.h -- let a second retail client start on the same machine (#4238).
//
// Four things in acclient stop a second client; ThwargLauncher / Decal / Chorizite players get
// past each of them:
//
// 1. Client::IsAlreadyRunning (0x4122A0), called first thing by Client_Init, creates the named
//    semaphore "Empyrean Client" and, when it already exists, shows "There is a client already
//    running on this machine" (string 0xCC) and returns true, which ends the client:
//
//      0x4122AE  FF 15 44 31 79 00     call  [CreateSemaphoreA]    ; (0, 0, 1, "Empyrean Client")
//      0x4122B4  89 86 30 01 00 00     mov   [esi+0x130], eax      ; m_running_check
//      0x4122BA  FF 15 B4 30 79 00     call  [GetLastError]
//      0x4122C0  3D B7 00 00 00        cmp   eax, ERROR_ALREADY_EXISTS
//      0x4122C5  75 3A                 jne   0x412301              ; -> xor al, al; ret (not running)
//
//    Making the JNE a JMP (75 -> EB) always takes the "not running" exit. The semaphore is still
//    created, so the first client looks exactly as it did.
//
// 2. Two clients must not bind the same local UDP port. Retail's [Net] ComputeUniquePort
//    preference (Client::m_bPreferenceComputeUniquePort, Client+0x110) asks the net layer for a
//    unique one; ThwargLauncher tells players to set it in UserPreferences.ini. Mattekar never
//    edits that file (ADR 0006), so Client_Connect's read of the flag is replaced by a constant 1:
//
//      0x4131F1  0F B6 96 10 01 00 00  movzx edx, byte ptr [esi+0x110]
//   -> 0x4131F1  BA 01 00 00 00 90 90  mov   edx, 1 ; nop ; nop
//
//    The preference itself is untouched (it is saved back as the player wrote it); only this
//    client always computes a unique port. Harmless for a single client.
//
// 3. The DAT files. DiskDev::Open_File (0x677D80) opens each one with FILE_SHARE_READ and asks
//    for GENERIC_READ | GENERIC_WRITE unless its open flags carry 4 (read-only), which -rodat on
//    does not set for portal, cell or local: a running client holds those read/write, and the
//    next client's open fails with "Can't open the data files" (seen live, #4238). Chorizite
//    forces flag 4 for the same reason. Setting the JE's displacement to 0 makes both paths take
//    the read-only access, so every client shares the files for reading:
//
//      0x677E0D  F6 C3 04              test  bl, 4
//      0x677E10  B8 00 00 00 C0        mov   eax, GENERIC_READ | GENERIC_WRITE
//      0x677E15  74 05                 je    0x677E1C          ; -> 74 00: fall through always
//      0x677E17  B8 00 00 00 80        mov   eax, GENERIC_READ
//      0x677E1C  33 C9                 xor   ecx, ecx          ; then share = FILE_SHARE_READ
//
//    Only applied with -rodat on (MattekarHost's default): a server that patches DATs needs them
//    writable (allow_writable_dats=1), and such a client cannot share them anyway.
//
// 4. The DAT share mode. A read-only open that shares only reading still fails while another
//    process holds the file for writing: a plain retail client, or a ThwargLauncher client with
//    Decal's Dual Log (which hooks CreateFileW and ORs FILE_SHARE_READ | FILE_SHARE_WRITE into
//    every .dat open but keeps read/write access). So the share mode becomes read | write too,
//    as Dual Log makes it, and this client starts beside any of them:
//
//      0x677E1E  85 C0                 test  eax, eax
//      0x677E20  79 05                 jns   0x677E27
//      0x677E22  B9 01 00 00 00        mov   ecx, FILE_SHARE_READ   ; -> 03: | FILE_SHARE_WRITE
//
//    Applied with the read-only access (same condition). Either byte alone is a valid program, so
//    the two are independent one-byte patches.
//
// Pure functions of their inputs (no Win32) so the scan is unit-testable in bridge/tests; the
// Win32 half is bridge/tools/multi_client_patch.h. Disassembly: re/offsets/multi-client.md.
#pragma once

struct AcSuspendedLaunchPatches {
    bool bAllowMultipleClients;
    bool bShareDats;
};

constexpr AcSuspendedLaunchPatches AcPlanSuspendedLaunchPatches(bool bDecalLaunch,
                                                               bool bAllowWritableDats) {
    return {bDecalLaunch, !bAllowWritableDats};
}

#include <stddef.h>
#include <string.h>

struct AcCodePatchSpec {
    const unsigned char* signature;  // bytes around the site; the patch range is a wildcard
    size_t signature_size;
    size_t patch_index;              // first patched byte, within the signature
    const unsigned char* stock;      // the patch range in a stock client
    const unsigned char* patched;    // the patch range once patched
    size_t patch_size;
};

enum AcCodePatchState {
    AC_CODE_PATCH_NOT_FOUND = 0,  // no such site -- not a client build we recognize
    AC_CODE_PATCH_AMBIGUOUS,      // more than one match -- refuse to guess which
    AC_CODE_PATCH_UNPATCHED,      // stock bytes: write the patch
    AC_CODE_PATCH_ALREADY,        // already patched (an earlier call, or another tool)
    AC_CODE_PATCH_UNKNOWN         // something else in the patch range -- unrecognized build
};

struct AcCodePatchSite {
    AcCodePatchState state;
    size_t patch_offset;  // image offset of the first patched byte; meaningless unless found
};

// IsAlreadyRunning: the CreateSemaphoreA call through the JNE. [23] is the JNE opcode.
const unsigned char AC_RUNNING_CHECK_SIGNATURE[] = {
    0xFF, 0x15, 0x44, 0x31, 0x79, 0x00,  // call [CreateSemaphoreA]
    0x89, 0x86, 0x30, 0x01, 0x00, 0x00,  // mov  [esi+0x130], eax
    0xFF, 0x15, 0xB4, 0x30, 0x79, 0x00,  // call [GetLastError]
    0x3D, 0xB7, 0x00, 0x00, 0x00,        // cmp  eax, 0xB7
    0x75, 0x3A                           // jne  +0x3A -- [23] is the opcode
};
const unsigned char AC_RUNNING_CHECK_STOCK[] = {0x75};    // jne: show the dialog on a second client
const unsigned char AC_RUNNING_CHECK_PATCHED[] = {0xEB};  // jmp: never "already running"
const AcCodePatchSpec AC_RUNNING_CHECK_PATCH = {
    AC_RUNNING_CHECK_SIGNATURE, sizeof(AC_RUNNING_CHECK_SIGNATURE), 23,
    AC_RUNNING_CHECK_STOCK, AC_RUNNING_CHECK_PATCHED, sizeof(AC_RUNNING_CHECK_STOCK)};

// Client_Connect: the call before the flag read, the read, and the next two instructions.
// [6..12] is the read.
const unsigned char AC_UNIQUE_PORT_SIGNATURE[] = {
    0xFF, 0x15, 0xFC, 0x31, 0x79, 0x00,        // call [InterlockedIncrement]
    0x0F, 0xB6, 0x96, 0x10, 0x01, 0x00, 0x00,  // movzx edx, byte ptr [esi+0x110] -- patched
    0x8B, 0x86, 0x0C, 0x01, 0x00, 0x00,        // mov   eax, [esi+0x10C]
    0x50                                       // push  eax
};
const unsigned char AC_UNIQUE_PORT_STOCK[] = {0x0F, 0xB6, 0x96, 0x10, 0x01, 0x00, 0x00};
const unsigned char AC_UNIQUE_PORT_PATCHED[] = {0xBA, 0x01, 0x00, 0x00, 0x00, 0x90, 0x90};
const AcCodePatchSpec AC_UNIQUE_PORT_PATCH = {
    AC_UNIQUE_PORT_SIGNATURE, sizeof(AC_UNIQUE_PORT_SIGNATURE), 6,
    AC_UNIQUE_PORT_STOCK, AC_UNIQUE_PORT_PATCHED, sizeof(AC_UNIQUE_PORT_STOCK)};

// In the awaiting-cookie state, accept the packet through the normal parser and
// require a nonzero header sequence as well as the stock ConnectRequest exclusion.
// The established-state branch uses the existing common epilogue, making room
// for the sequence check while preserving its conditional cookie clear.
// ACE can ACK on the login port while the world listener still needs the response.
// Wire evidence and disassembly anchors are in re/wire/transport.md (issue 5196).
const unsigned char AC_COOKIE_CONFIRMATION_SIGNATURE[] = {
    0x56, 0x8B, 0xB5, 0x24, 0x01, 0x01, 0x00, 0x33, 0xC9, 0x3B, 0xF1, 0x74, 0x5F,
    0x8B, 0x46, 0x48, 0x83, 0xE8, 0x04,
    0x74, 0x1A, 0x48, 0x75, 0x54, 0x8B, 0x46, 0x70, 0x0B, 0x46, 0x74,
    0x8A, 0xC3, 0x74, 0x06, 0x89, 0x4E, 0x70, 0x89, 0x4E, 0x74,
    0x5E, 0x5F, 0x5D, 0x5B, 0xC2, 0x04, 0x00,
    0xF7, 0x85, 0x28, 0x01, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x75, 0x31,
    0x8B, 0x17, 0x33, 0xC0, 0x66, 0x8B, 0x85, 0x30, 0x01, 0x00, 0x00,
};
const unsigned char AC_COOKIE_CONFIRMATION_STOCK[] = {
    0x74, 0x1A, 0x48, 0x75, 0x54, 0x8B, 0x46, 0x70, 0x0B, 0x46, 0x74,
    0x8A, 0xC3, 0x74, 0x06, 0x89, 0x4E, 0x70, 0x89, 0x4E, 0x74,
    0x5E, 0x5F, 0x5D, 0x5B, 0xC2, 0x04, 0x00,
    0xF7, 0x85, 0x28, 0x01, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x75, 0x31,
};
const unsigned char AC_COOKIE_CONFIRMATION_PATCHED[] = {
    0x74, 0x13,  // awaiting-cookie state jumps to the two checks below
    0x48, 0x75, 0x54, 0x8B, 0x46, 0x70, 0x0B, 0x46, 0x74,  // retain the stock state and cookie tests
    0x74, 0x4C, 0x89, 0x4E, 0x70, 0x89, 0x4E, 0x74, 0xEB, 0x44,  // clear a nonzero established cookie and use the common return
    0xF6, 0x85, 0x2A, 0x01, 0x00, 0x00, 0x04, 0x75, 0x3B,  // ConnectRequest bit in the third byte of flags
    0x83, 0xBD, 0x24, 0x01, 0x00, 0x00, 0x00, 0x74, 0x32,  // zero packet sequence takes the common return
    0x90,  // fall through to the stock confirmation
};
const AcCodePatchSpec AC_COOKIE_CONFIRMATION_PATCH = {
    AC_COOKIE_CONFIRMATION_SIGNATURE, sizeof(AC_COOKIE_CONFIRMATION_SIGNATURE), 19,
    AC_COOKIE_CONFIRMATION_STOCK, AC_COOKIE_CONFIRMATION_PATCHED, sizeof(AC_COOKIE_CONFIRMATION_STOCK)};

// DiskDev::Open_File: the read-only test through the read-only access. [9] is the JE's
// displacement. Spelled as single bytes too, for re/tools/frida/ac_intro_skip.py's mirror.
const unsigned char AC_DAT_READONLY_SIGNATURE[] = {
    0xF6, 0xC3, 0x04,                    // test bl, 4
    0xB8, 0x00, 0x00, 0x00, 0xC0,        // mov  eax, GENERIC_READ | GENERIC_WRITE
    0x74, 0x05,                          // je   +5 -- [9] is the displacement
    0xB8, 0x00, 0x00, 0x00, 0x80,        // mov  eax, GENERIC_READ
    0x33, 0xC9                           // xor  ecx, ecx
};
const size_t AC_DAT_READONLY_PATCH_INDEX = 9;
const unsigned char AC_DAT_READONLY_STOCK_BYTE = 0x05;  // je over the read-only access
const unsigned char AC_DAT_READONLY_PATCH_BYTE = 0x00;  // je +0: always read-only
const size_t AC_DAT_READONLY_SCAN_BYTES = 0x280000;     // the site sits at +0x277E16
const AcCodePatchSpec AC_DAT_READONLY_PATCH = {
    AC_DAT_READONLY_SIGNATURE, sizeof(AC_DAT_READONLY_SIGNATURE), AC_DAT_READONLY_PATCH_INDEX,
    &AC_DAT_READONLY_STOCK_BYTE, &AC_DAT_READONLY_PATCH_BYTE, 1};

// DiskDev::Open_File: the share mode the read-only access takes. Starts after the JE's
// displacement so it matches whether or not the read-only patch is in. [12] is the share mode.
const unsigned char AC_DAT_SHARE_SIGNATURE[] = {
    0xB8, 0x00, 0x00, 0x00, 0x80,        // mov  eax, GENERIC_READ
    0x33, 0xC9,                          // xor  ecx, ecx
    0x85, 0xC0,                          // test eax, eax
    0x79, 0x05,                          // jns  +5
    0xB9, 0x01, 0x00, 0x00, 0x00         // mov  ecx, FILE_SHARE_READ -- [12] is the low byte
};
const size_t AC_DAT_SHARE_PATCH_INDEX = 12;
const unsigned char AC_DAT_SHARE_STOCK_BYTE = 0x01;  // FILE_SHARE_READ
const unsigned char AC_DAT_SHARE_PATCH_BYTE = 0x03;  // FILE_SHARE_READ | FILE_SHARE_WRITE
const size_t AC_DAT_SHARE_SCAN_BYTES = 0x280000;     // the site sits at +0x277E23
const AcCodePatchSpec AC_DAT_SHARE_PATCH = {
    AC_DAT_SHARE_SIGNATURE, sizeof(AC_DAT_SHARE_SIGNATURE), AC_DAT_SHARE_PATCH_INDEX,
    &AC_DAT_SHARE_STOCK_BYTE, &AC_DAT_SHARE_PATCH_BYTE, 1};

// How far into the image to scan: covers every site (the DAT open is the deepest).
const size_t AC_MULTI_CLIENT_SCAN_BYTES = AC_DAT_READONLY_SCAN_BYTES;

// Scan `image` for `spec`'s site and classify its patch range. Matching is exhaustive rather
// than first-hit: a second match means the signature no longer identifies one place.
inline AcCodePatchSite AcFindCodePatchSite(const unsigned char* image, size_t size,
                                           const AcCodePatchSpec& spec) {
    AcCodePatchSite site;
    site.state = AC_CODE_PATCH_NOT_FOUND;
    site.patch_offset = 0;
    if (!image || size < spec.signature_size) return site;

    size_t matches = 0;
    size_t first = 0;
    const size_t last = size - spec.signature_size;
    for (size_t i = 0; i <= last; ++i) {
        size_t j = 0;
        for (; j < spec.signature_size; ++j) {
            if (j >= spec.patch_index && j < spec.patch_index + spec.patch_size) continue;
            if (image[i + j] != spec.signature[j]) break;
        }
        if (j != spec.signature_size) continue;
        if (matches++ == 0) first = i;
        else { site.state = AC_CODE_PATCH_AMBIGUOUS; return site; }
    }
    if (matches == 0) return site;

    site.patch_offset = first + spec.patch_index;
    const unsigned char* range = image + site.patch_offset;
    if (memcmp(range, spec.stock, spec.patch_size) == 0)        site.state = AC_CODE_PATCH_UNPATCHED;
    else if (memcmp(range, spec.patched, spec.patch_size) == 0) site.state = AC_CODE_PATCH_ALREADY;
    else                                                        site.state = AC_CODE_PATCH_UNKNOWN;
    return site;
}
