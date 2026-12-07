#pragma once
#include <stddef.h>
#include <stdint.h>
#include "ac_bridge_protocol.h"

// Production policy for the v154 retail input actions (#3698), kept free of Win32/game calls so a native
// test exercises the same decisions as the bridge (retail_action.cpp).

// The requests to run this tick: every entry from the bridge's own read position up to UE's write_seq.
// The first observation only LATCHES (a request left by an earlier bridge or UE session never runs);
// more than a ring of unread requests (a writer that ignored read_seq) skips the overwritten oldest,
// which count as refused.
struct RetailActionCursor {
    bool latched = false;
    uint32_t read = 0;

    // How many requests to run, oldest first from Next(); OutSkipped are lost ones to count as refused.
    uint32_t Begin(uint32_t write_seq, uint32_t* OutSkipped) {
        *OutSkipped = 0u;
        if (!latched) {
            latched = true;
            read = write_seq;
            return 0u;
        }
        uint32_t pending = write_seq - read;
        if (pending > AC_RETAIL_ACTION_RING) {
            *OutSkipped = pending - AC_RETAIL_ACTION_RING;
            read = write_seq - AC_RETAIL_ACTION_RING;
            pending = AC_RETAIL_ACTION_RING;
        }
        return pending;
    }

    // The slot of the next request; advances past it.
    uint32_t Next() {
        return read++ % AC_RETAIL_ACTION_RING;
    }
};

// CInputManager::SendActionToListeners (RVA 0x31440): the first 16 bytes, live-read by the #3698 probe
// (re/offsets/retail-input-actions.md). The bridge compares them once before its first call.
static const uint8_t AC_RETAIL_ACTION_DISPATCH_PROLOGUE[16] = {
    0x56, 0x57, 0x8B, 0x7C, 0x24, 0x0C, 0x8B, 0xF1, 0x8B, 0x4F, 0x40, 0x85, 0xC9, 0x74, 0x0A, 0x8B,
};

static inline bool AcBridge_RetailActionPrologueMatches(const uint8_t* bytes, size_t count) {
    if (!bytes || count < sizeof(AC_RETAIL_ACTION_DISPATCH_PROLOGUE)) return false;
    for (size_t i = 0; i < sizeof(AC_RETAIL_ACTION_DISPATCH_PROLOGUE); ++i) {
        if (bytes[i] != AC_RETAIL_ACTION_DISPATCH_PROLOGUE[i]) return false;
    }
    return true;
}

// What to answer before looking the map up: NONE means "find the map's callback and dispatch".
static inline uint32_t AcBridge_RetailActionPrecheck(uint32_t action, bool in_world, bool available) {
    if (action == 0u) return AC_RETAIL_ACTION_RESULT_INVALID;
    if (!in_world) return AC_RETAIL_ACTION_RESULT_NOT_IN_WORLD;
    if (!available) return AC_RETAIL_ACTION_RESULT_UNAVAILABLE;
    return AC_RETAIL_ACTION_RESULT_NONE;
}

// The client's InputEvent (72 bytes; re/offsets/retail-input-actions.md), as CInputManager_WIN32::FireInputEvent
// fills it for a key: the action, the map that bound it, an unknown key, full extent on the press, the
// start flag and the map's callback.
#pragma pack(push, 1)
struct AcRetailInputEvent {
    uint32_t input_action;     // +0x00
    uint32_t input_map;        // +0x04
    uint32_t key;              // +0x08 ControlSpecification
    uint32_t metamode;         // +0x0C
    uint32_t activation;       // +0x10
    float extent;              // +0x14
    uint32_t timestamp;        // +0x18
    uint32_t toggle_type;      // +0x1C
    uint8_t start;             // +0x20 m_fStart
    uint8_t _pad0[7];
    double time_action_began;  // +0x28
    uint32_t repeat_delta;     // +0x30
    uint32_t repeat_total;     // +0x34
    int32_t mouse_x;           // +0x38
    int32_t mouse_y;           // +0x3C
    uint32_t callback;         // +0x40 IInputActionCallback* (x86)
    uint32_t _pad1;
};
#pragma pack(pop)
static_assert(sizeof(AcRetailInputEvent) == 72, "the client's InputEvent is 72 bytes");
static_assert(offsetof(AcRetailInputEvent, start) == 0x20, "InputEvent.m_fStart at +0x20");
static_assert(offsetof(AcRetailInputEvent, callback) == 0x40, "InputEvent.m_pcCallback at +0x40");

static inline AcRetailInputEvent AcBridge_MakeRetailInputEvent(const AcRetailActionRequest& request,
                                                               uint32_t callback) {
    AcRetailInputEvent event = {};
    const bool start = (request.flags & AC_RETAIL_ACTION_START) != 0u;
    event.input_action = request.action;
    event.input_map = request.input_map;
    event.key = 0xFFFFFFFFu;
    event.extent = start ? 1.0f : 0.0f;
    event.start = start ? 1u : 0u;
    event.callback = callback;
    return event;
}
