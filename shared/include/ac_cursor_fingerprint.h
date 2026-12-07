// ac_cursor_fingerprint.h
//
// ADR 0024 C1b-2: a stable, OS-free hash of an installed Win32 cursor's artwork,
// shared by the UE producer (which extracts the bitmap bytes via GetIconInfo/
// GetDIBits) and any Python mirror (tools/harness/cursor_cert.py) that must agree
// on the same value byte-for-byte.
//
// Deliberately OS-FREE: it never includes <windows.h> and takes only the already-
// extracted dimensions and raw bitmap bytes, so it compiles identically for x86
// (bridge) and x64 (UE) and is covered by shared/tests/contract_assert.cpp on both.
// The GDI extraction that produces these bytes is platform code and lives with the
// producer.
//
// The serialization below is the CONTRACT. It is fixed and unambiguous so a C
// producer and a Python mirror hash the same cursor to the same 64-bit value:
//
//   colorWidth : u32le    // color plane dimensions; 0/0/0 when there is no color
//   colorHeight: u32le    //   plane (a monochrome cursor, hbmColor == NULL)
//   colorBpp   : u32le
//   maskWidth  : u32le    // mask (AND/XOR) plane dimensions
//   maskHeight : u32le
//   maskLen    : u32le    // length-prefixed mask bytes
//   maskBytes  : [maskLen]
//   colorLen   : u32le    // length-prefixed color bytes (0 and no bytes if none)
//   colorBytes : [colorLen]
//
// All integers little-endian; byte arrays verbatim. Hash is 64-bit FNV-1a.

#pragma once

#include <stdint.h>

#define AC_CURSOR_FINGERPRINT_FNV64_OFFSET 0xcbf29ce484222325ull
#define AC_CURSOR_FINGERPRINT_FNV64_PRIME  0x100000001b3ull

static inline uint64_t AcCursorFingerprint_FeedByte(uint64_t hash, uint8_t byte)
{
    hash ^= (uint64_t)byte;
    hash *= AC_CURSOR_FINGERPRINT_FNV64_PRIME;
    return hash;
}

static inline uint64_t AcCursorFingerprint_FeedU32LE(uint64_t hash, uint32_t value)
{
    hash = AcCursorFingerprint_FeedByte(hash, (uint8_t)(value & 0xFFu));
    hash = AcCursorFingerprint_FeedByte(hash, (uint8_t)((value >> 8) & 0xFFu));
    hash = AcCursorFingerprint_FeedByte(hash, (uint8_t)((value >> 16) & 0xFFu));
    hash = AcCursorFingerprint_FeedByte(hash, (uint8_t)((value >> 24) & 0xFFu));
    return hash;
}

static inline uint64_t AcCursorFingerprint_FeedBytes(uint64_t hash,
    const void* bytes, uint32_t len)
{
    const uint8_t* p = (const uint8_t*)bytes;
    uint32_t i;
    // A null buffer is treated as empty; callers pass len 0 for an absent plane.
    if (p == 0) return hash;
    for (i = 0; i < len; ++i) hash = AcCursorFingerprint_FeedByte(hash, p[i]);
    return hash;
}

// Hash an extracted cursor per the serialization contract above. Deterministic and
// byte-exact; two calls with identical dimensions and bytes always return the same
// value, and the Python mirror produces the same value from the same inputs.
static inline uint64_t AcCursorFingerprint_Hash(
    uint32_t colorWidth, uint32_t colorHeight, uint32_t colorBpp,
    uint32_t maskWidth, uint32_t maskHeight,
    const void* maskBits, uint32_t maskLen,
    const void* colorBits, uint32_t colorLen)
{
    uint64_t hash = AC_CURSOR_FINGERPRINT_FNV64_OFFSET;
    hash = AcCursorFingerprint_FeedU32LE(hash, colorWidth);
    hash = AcCursorFingerprint_FeedU32LE(hash, colorHeight);
    hash = AcCursorFingerprint_FeedU32LE(hash, colorBpp);
    hash = AcCursorFingerprint_FeedU32LE(hash, maskWidth);
    hash = AcCursorFingerprint_FeedU32LE(hash, maskHeight);
    hash = AcCursorFingerprint_FeedU32LE(hash, maskLen);
    hash = AcCursorFingerprint_FeedBytes(hash, maskBits, maskLen);
    hash = AcCursorFingerprint_FeedU32LE(hash, colorLen);
    hash = AcCursorFingerprint_FeedBytes(hash, colorBits, colorLen);
    return hash;
}

// ---- 32-bit widget-path digest (ADR 0024 C1b-3) --------------------------------------------
//
// A DIAGNOSTIC 32-bit digest of a Slate widget hit path (or a single captor), for the OWNERSHIP
// boundary's uint32 slate_hit_path / capture_owner fields. FNV-1a-32 (the same 32-bit FNV as
// AcCursorCert_TokenHash) over a length-delimited stream of ASCII widget type names, root->leaf:
// each name is fed as u32le(len) then len ASCII bytes. Diagnostic only -- it can collide and cannot
// distinguish same-type instances; authoritative layer-ancestry classification is C1c. The Python
// mirror cc.widget_path_digest reproduces this byte-for-byte.
#define AC_CURSOR_PATHDIGEST_FNV32_OFFSET 2166136261u
#define AC_CURSOR_PATHDIGEST_FNV32_PRIME  16777619u

static inline uint32_t AcCursorPathDigest_FeedByte32(uint32_t hash, uint8_t byte)
{
    hash ^= (uint32_t)byte;
    hash *= AC_CURSOR_PATHDIGEST_FNV32_PRIME;
    return hash;
}

static inline uint32_t AcCursorPathDigest_FeedU32LE32(uint32_t hash, uint32_t value)
{
    hash = AcCursorPathDigest_FeedByte32(hash, (uint8_t)(value & 0xFFu));
    hash = AcCursorPathDigest_FeedByte32(hash, (uint8_t)((value >> 8) & 0xFFu));
    hash = AcCursorPathDigest_FeedByte32(hash, (uint8_t)((value >> 16) & 0xFFu));
    hash = AcCursorPathDigest_FeedByte32(hash, (uint8_t)((value >> 24) & 0xFFu));
    return hash;
}

// `names[i]` are the widget type names root->leaf; `lens[i]` their byte lengths. Returns 0 for an
// empty path (count 0 or null inputs) and 0 if any byte is non-ASCII (>0x7F) -- widget type names
// are ASCII identifiers, so a non-ASCII byte means "do not trust this digest".
static inline uint32_t AcCursorPathDigest_Hash(
    const char* const* names, const uint32_t* lens, uint32_t count)
{
    uint32_t hash = AC_CURSOR_PATHDIGEST_FNV32_OFFSET;
    uint32_t i, j;
    if (count == 0u || names == 0 || lens == 0) return 0u;
    for (i = 0; i < count; ++i)
    {
        const char* name = names[i];
        const uint32_t len = lens[i];
        hash = AcCursorPathDigest_FeedU32LE32(hash, len);
        if (len != 0u && name == 0) return 0u;
        for (j = 0; j < len; ++j)
        {
            const unsigned char c = (unsigned char)name[j];
            if (c > 0x7Fu) return 0u;  // non-ASCII -> untrusted digest
            hash = AcCursorPathDigest_FeedByte32(hash, (uint8_t)c);
        }
    }
    return hash;
}
