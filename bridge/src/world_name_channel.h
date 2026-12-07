#pragma once
#include <stddef.h>
#include <stdint.h>
#include "ac_bridge_protocol.h"
#include "appraisal_channel.h"

// Production policy for the v115 world-name query (world tooltip WT-2, #2199), kept free of
// Win32/game calls so a native test exercises the same decisions as the bridge.
//
// The request is the same one aligned 64-bit {iid, seq} word as the v98 appraisal request, with
// the same sequence rule: the first observation only LATCHES (a request left by an earlier bridge
// or UE session is never answered at attach), and each later change is one request, answered
// exactly once with the sequence and iid of that snapshot.
using WorldNameChannel = AppraisalChannel;

// The NameType the bridge asks for: NAME_APPROPRIATE, what retail's world tooltip shows (the
// singular, or the plural for a stack of more than one; re/offsets/ui-semantic-events.md).
static const uint32_t AC_WORLD_NAME_TYPE_APPROPRIATE = 2u;

// ACCWeenieObject::GetObjectName (RVA 0x18F510): the first 16 bytes, live-read by
// re/tools/frida/world_name_probe.js. The bridge compares them once before its first call.
static const uint8_t AC_WORLD_NAME_PROLOGUE[16] = {
    0x83, 0xEC, 0x0C, 0x8B, 0x44, 0x24, 0x14, 0x85, 0xC0, 0x53, 0x55, 0x56, 0x8B, 0xF1, 0x57, 0x89,
};

static inline bool AcBridge_WorldNamePrologueMatches(const uint8_t* bytes, size_t count) {
    if (!bytes || count < sizeof(AC_WORLD_NAME_PROLOGUE)) return false;
    for (size_t i = 0; i < sizeof(AC_WORLD_NAME_PROLOGUE); ++i) {
        if (bytes[i] != AC_WORLD_NAME_PROLOGUE[i]) return false;
    }
    return true;
}

// What to answer before calling the client: NONE means "look the weenie up and call the getter".
static inline uint32_t AcBridge_WorldNamePrecheck(uint32_t iid, bool in_world, bool available) {
    if (iid == 0u) return AC_WORLD_NAME_INVALID;
    if (!in_world) return AC_WORLD_NAME_NOT_IN_WORLD;
    if (!available) return AC_WORLD_NAME_UNAVAILABLE;
    return AC_WORLD_NAME_NONE;
}

// Copy a client name into the ack's buffer: NUL-terminated, truncated to cap - 1 bytes. A null
// source yields an empty name. Returns the copied length.
static inline uint32_t AcBridge_WorldNameCopy(const char* source, char* out, uint32_t cap) {
    if (!out || cap == 0u) return 0u;
    uint32_t length = 0u;
    if (source) {
        for (; length < cap - 1u && source[length]; ++length) out[length] = source[length];
    }
    out[length] = 0;
    return length;
}

// The answer for a lookup that did not fault: NAMED only with a weenie and a non-empty name.
static inline uint32_t AcBridge_WorldNameLookupResult(bool has_weenie, const char* name) {
    return (has_weenie && name && name[0]) ? AC_WORLD_NAME_NAMED : AC_WORLD_NAME_UNKNOWN;
}
