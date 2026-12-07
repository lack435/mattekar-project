#include <cassert>
#include <cstdint>
#include "d3dservice_slot_policy.h"

static void* Key(uintptr_t value) {
    return reinterpret_cast<void*>(value);
}

int main() {
    AcD3DServiceSlotTable<4> table;
    void* first = Key(0x1000);

    const int nested = table.CreateFresh(first);
    assert(nested >= 0);
    table.entries[nested].marker.anchor_guid = 0x50000013;
    table.entries[nested].marker.anchor_frac = 0.8f;
    table.entries[nested].marker.scale = 2.0f;

    const int merged = table.MergeConvenience(first, first);
    assert(merged == nested);
    assert(table.entries[merged].marker.anchor_guid == 0x50000013);
    assert(table.entries[merged].marker.anchor_frac == 0.8f);
    assert(table.entries[merged].marker.scale == 2.0f);

    // The same address without a nested NewD3DObj is an ABA candidate and must reset.
    const int recycled = table.MergeConvenience(first, nullptr);
    assert(recycled == nested);
    assert(table.entries[recycled].marker.anchor_guid == 0);
    assert(table.entries[recycled].marker.anchor_frac == 0.0f);
    assert(table.entries[recycled].marker.scale == 1.0f);

    table.entries[recycled].marker.color = 0xFFFF7F50;
    table.Remove(first);
    assert(table.Find(first) < 0);
    const int reused = table.MergeConvenience(first, nullptr);
    assert(reused >= 0);
    assert(table.entries[reused].marker.color == 0);
    assert(table.entries[reused].marker.scale == 1.0f);

    table.Clear();
    assert(table.Find(first) < 0);
    for (const auto& entry : table.entries) assert(!entry.used);

    // A matching nested token without an existing slot still creates a fresh record.
    void* second = Key(0x2000);
    const int missing = table.MergeConvenience(second, second);
    assert(missing >= 0);
    assert(table.entries[missing].marker.scale == 1.0f);

    assert(table.CreateFresh(Key(0x3000)) >= 0);
    assert(table.CreateFresh(Key(0x4000)) >= 0);
    assert(table.CreateFresh(Key(0x5000)) >= 0);
    assert(table.CreateFresh(Key(0x6000)) == -1);
    return 0;
}
