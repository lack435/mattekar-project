// d3dservice_slot_policy.h -- deterministic ID3DObj slot lifetime policy.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include "ac_bridge_protocol.h"

template <size_t Capacity>
struct AcD3DServiceSlotTable {
    struct Entry {
        void* key;
        AcMarker marker;
        bool used;
    };

    Entry entries[Capacity]{};

    int Find(void* key) const {
        for (size_t index = 0; index < Capacity; ++index) {
            if (entries[index].used && entries[index].key == key) return static_cast<int>(index);
        }
        return -1;
    }

    int CreateFresh(void* key) {
        int index = Find(key);
        if (index < 0) {
            for (size_t candidate = 0; candidate < Capacity; ++candidate) {
                if (!entries[candidate].used) {
                    index = static_cast<int>(candidate);
                    break;
                }
            }
        }
        if (index < 0) return -1;
        Entry& entry = entries[index];
        std::memset(&entry.marker, 0, sizeof(entry.marker));
        entry.used = true;
        entry.key = key;
        entry.marker.id = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(key));
        entry.marker.scale = 1.0f;
        return index;
    }

    int MergeConvenience(void* key, void* nestedNewObj) {
        const int index = Find(key);
        if (key != nullptr && key == nestedNewObj && index >= 0) return index;
        return CreateFresh(key);
    }

    void Remove(void* key) {
        const int index = Find(key);
        if (index >= 0) {
            entries[index].used = false;
            entries[index].key = nullptr;
        }
    }

    void Clear() {
        std::memset(entries, 0, sizeof(entries));
    }
};
