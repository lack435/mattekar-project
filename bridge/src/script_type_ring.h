// script_type_ring.h -- the play-script-type ring (v134, #2345 S2): what SmartBox::HandlePlayScriptType
// handled, for estimated effects on nameplates. The detour in spell_hit_target.cpp records each call
// after the original returns; the publish tick drains the record into AcScriptTypeEvents.
//
// The pure part (the record rule, the local capture buffer and the store-then-bump publish), so
// bridge/tests can run it without a client.
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

namespace AcScriptTypeRing {
    // NetBlobProcessedStatus: the handler returns NETBLOB_QUEUED when CObjectMaint::GetObjectA(object_id)
    // is null; it queues the blob and plays it again once the object is created, so the same script
    // comes through the detour a second time (re/offsets/chat.md "Estimated effects"). Record only the
    // other call.
    constexpr uint32_t NETBLOB_QUEUED = 4u;

    // Whether one handled script belongs in the ring.
    inline bool ShouldRecord(uint32_t result, uint32_t objectId) {
        return result != NETBLOB_QUEUED && objectId != 0u;
    }

    // The scripts handled since the last publish (the client's main thread both handles and publishes,
    // but the hook's glue takes a lock anyway). Bounded: a burst past CAPACITY drops the oldest.
    class Capture {
    public:
        static constexpr uint32_t CAPACITY = AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS;

        void Add(const AcScriptTypeEvent& event) {
            events_[(head_ + count_) % CAPACITY] = event;
            if (count_ < CAPACITY) {
                ++count_;
            } else {
                head_ = (head_ + 1u) % CAPACITY;
                ++dropped_;
            }
        }

        uint32_t Count() const { return count_; }
        uint32_t Dropped() const { return dropped_; }

        void Clear() {
            head_ = 0u;
            count_ = 0u;
        }

        // Append every captured event to the shared ring, oldest first: each slot stored FIRST, then
        // published by the seq bump (the AcScriptEvents contract). The capture empties.
        template <typename BarrierType>
        void PublishInto(AcScriptTypeEvents& ring, BarrierType barrier) {
            for (uint32_t index = 0; index < count_; ++index) {
                ring.events[ring.seq % AC_BRIDGE_MAX_SCRIPT_TYPE_EVENTS] = events_[(head_ + index) % CAPACITY];
                barrier();
                ring.seq = ring.seq + 1u;
            }
            Clear();
        }

    private:
        AcScriptTypeEvent events_[CAPACITY] = {};
        uint32_t head_ = 0u;
        uint32_t count_ = 0u;
        uint32_t dropped_ = 0u;
    };
}
