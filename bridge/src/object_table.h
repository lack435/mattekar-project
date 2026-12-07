// object_table.h -- pure predicates over the client's CObjectMaint.object_table.
//
// The table is a LongHash<CPhysicsObj>: an array of bucket heads, each an intrusive chain of
// nodes whose pointer IS the CPhysicsObj* (re/offsets/bridge-hot-path.md). Kept free of client
// memory access so bridge/tests can drive it over fake chains; the caller supplies the chain
// link reader and owns fault handling.
#pragma once

#include <stdint.h>

// Whether `candidate` is a node currently linked into the table, by pointer identity alone.
// `candidate` itself is never dereferenced -- only the table's own chain links are, through
// `nextOf` -- so a dangling pointer is answered "no" instead of being read.
//
// This is how the object walk decides whether the client's player-object global is still a live
// object (#1679). After a logout the client leaves that global pointing at the freed player, and
// following it faulted the whole walk once the memory was reused, so no frame published from
// character select until the next world entry repointed it. `chainGuard` bounds each chain, as
// the walk itself does, so a corrupt (cyclic) chain cannot spin.
template <typename NextFn>
inline bool AcObjectTableLinks(const uintptr_t* buckets, uint32_t bucketCount,
                               uintptr_t candidate, uint32_t chainGuard, NextFn nextOf)
{
    if (buckets == nullptr || candidate == 0u) return false;
    for (uint32_t i = 0; i < bucketCount; ++i) {
        uint32_t guard = 0;
        for (uintptr_t node = buckets[i]; node != 0u && guard++ < chainGuard; node = nextOf(node))
            if (node == candidate) return true;
    }
    return false;
}
