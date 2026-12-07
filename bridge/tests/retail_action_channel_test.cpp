// retail_action_channel_test.cpp -- v154 retail input actions policy (#3698).
#include "retail_action_channel.h"

int main() {
    // Attach latches what is already queued: a request from an earlier session never runs.
    RetailActionCursor cursor;
    uint32_t skipped = 0;
    if (cursor.Begin(5u, &skipped) != 0u || skipped != 0u) return 1;
    if (cursor.Begin(5u, &skipped) != 0u) return 2;
    // Three queued: run in order, from the slot after the latched one.
    if (cursor.Begin(8u, &skipped) != 3u || skipped != 0u) return 3;
    if (cursor.Next() != 5u || cursor.Next() != 6u || cursor.Next() != 7u) return 4;
    if (cursor.Begin(8u, &skipped) != 0u) return 5;
    // More than a ring unread: the overwritten oldest are skipped and counted.
    if (cursor.Begin(8u + AC_RETAIL_ACTION_RING + 3u, &skipped) != AC_RETAIL_ACTION_RING || skipped != 3u) return 6;
    if (cursor.Next() != (8u + 3u) % AC_RETAIL_ACTION_RING) return 7;
    // The sequence wraps: the slot is still write % RING.
    RetailActionCursor wrap;
    wrap.Begin(0xFFFFFFFEu, &skipped);
    if (wrap.Begin(1u, &skipped) != 3u) return 8;
    if (wrap.Next() != 14u || wrap.Next() != 15u || wrap.Next() != 0u) return 9;

    // Nothing is dispatched for action 0, with no player, or once the channel is off.
    if (AcBridge_RetailActionPrecheck(0u, true, true) != AC_RETAIL_ACTION_RESULT_INVALID) return 10;
    if (AcBridge_RetailActionPrecheck(0x10000037u, false, true) != AC_RETAIL_ACTION_RESULT_NOT_IN_WORLD) return 11;
    if (AcBridge_RetailActionPrecheck(0x10000037u, true, false) != AC_RETAIL_ACTION_RESULT_UNAVAILABLE) return 12;
    if (AcBridge_RetailActionPrecheck(0x10000037u, true, true) != AC_RETAIL_ACTION_RESULT_NONE) return 13;

    // The event: the action, its map and callback, an unknown key, and the press's start flag and extent.
    AcRetailActionRequest request = {0x10000037u, 0x10000007u, AC_RETAIL_ACTION_START, 0u};
    AcRetailInputEvent event = AcBridge_MakeRetailInputEvent(request, 0x02C50188u);
    if (event.input_action != 0x10000037u || event.input_map != 0x10000007u) return 20;
    if (event.key != 0xFFFFFFFFu || event.callback != 0x02C50188u) return 21;
    if (event.start != 1u || event.extent != 1.0f) return 22;
    request.flags = 0u;
    event = AcBridge_MakeRetailInputEvent(request, 0x02C50188u);
    if (event.start != 0u || event.extent != 0.0f) return 23;

    // The writer: queues in its slot, and refuses a full ring and action 0.
    static AcRetailActionTransport transport = {};
    transport.write_seq = 0xFFFFFFFFu;
    transport.read_seq = 0xFFFFFFFFu;
    if (AcBridge_QueueRetailAction(&transport, 0u, 4u, 0u) != 0) return 30;
    if (AcBridge_QueueRetailAction(&transport, 0x30u, 4u, AC_RETAIL_ACTION_START) != 1) return 31;
    if (transport.entries[15].action != 0x30u || transport.entries[15].input_map != 4u) return 32;
    if (transport.write_seq != 0u) return 35;
    for (uint32_t i = 1; i < AC_RETAIL_ACTION_RING; ++i) {
        if (AcBridge_QueueRetailAction(&transport, 0x30u, 4u, 0u) != 1) return 33;
    }
    if (AcBridge_QueueRetailAction(&transport, 0x30u, 4u, 0u) != 0) return 34;

    // The prologue check: the live bytes match; one changed byte or a short read does not.
    uint8_t bytes[16];
    for (int i = 0; i < 16; ++i) bytes[i] = AC_RETAIL_ACTION_DISPATCH_PROLOGUE[i];
    if (!AcBridge_RetailActionPrologueMatches(bytes, sizeof(bytes))) return 40;
    if (AcBridge_RetailActionPrologueMatches(bytes, 15)) return 41;
    bytes[3] = 0x90;
    if (AcBridge_RetailActionPrologueMatches(bytes, sizeof(bytes))) return 42;
    if (AcBridge_RetailActionPrologueMatches(nullptr, 16)) return 43;
    return 0;
}
