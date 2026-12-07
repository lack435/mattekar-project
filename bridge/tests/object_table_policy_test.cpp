#include "../src/object_table.h"

#include <assert.h>

// A fake LongHash chain: nodes are indices into `next`, offset by one so 0 stays "end".
static uintptr_t g_next[8];
static uintptr_t NextOf(uintptr_t node) { return g_next[node]; }

int main()
{
    // Two buckets: 1 -> 2 -> 3, and 5 alone. Bucket 2 is empty.
    for (uintptr_t& n : g_next) n = 0u;
    g_next[1] = 2u;
    g_next[2] = 3u;
    const uintptr_t buckets[] = {1u, 5u, 0u};

    // A linked node is found wherever it sits in its chain.
    assert(AcObjectTableLinks(buckets, 3, 1u, 2000, NextOf));
    assert(AcObjectTableLinks(buckets, 3, 3u, 2000, NextOf));
    assert(AcObjectTableLinks(buckets, 3, 5u, 2000, NextOf));

    // #1679: the player global left pointing at a freed player is not in the table, so it is
    // answered "no" -- without the predicate ever touching the candidate.
    assert(!AcObjectTableLinks(buckets, 3, 4u, 2000, NextOf));
    assert(!AcObjectTableLinks(buckets, 3, 0u, 2000, NextOf));   // no player at all
    assert(!AcObjectTableLinks(nullptr, 3, 1u, 2000, NextOf));   // no table

    // Only the reported bucket count is searched.
    assert(!AcObjectTableLinks(buckets, 1, 5u, 2000, NextOf));

    // A cyclic chain is bounded by the guard rather than spinning: 1 -> 2 -> 1 -> ...
    g_next[2] = 1u;
    assert(!AcObjectTableLinks(buckets, 1, 3u, 2000, NextOf));
    // The guard limits how far down a chain is searched.
    g_next[2] = 3u;
    assert(!AcObjectTableLinks(buckets, 1, 3u, 2, NextOf));
    assert(AcObjectTableLinks(buckets, 1, 3u, 3, NextOf));
    return 0;
}
