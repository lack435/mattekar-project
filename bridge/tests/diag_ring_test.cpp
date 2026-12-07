// diag_ring_test.cpp -- sequencing rules of the durable log's record ring (#1443).
//
// The ring is the one part of the exit-forensics path that has real rules of its own:
// wrap, overrun accounting, in-flight records, truncation. A live client cannot be made
// to crash on demand, so these are asserted here rather than discovered during the next
// silent exit.
#include <assert.h>
#include <string.h>

#include "diag_ring.h"

static AcDiagRing g_ring;

static void Reset() { memset(&g_ring, 0, sizeof(g_ring)); }

int main() {
    AcDiagRecord rec;
    LONG cursor, lost;

    // --- a fresh ring has nothing to drain ---
    Reset();
    cursor = 0;
    assert(!AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(lost == 0);

    // --- records come back in order, once each ---
    AcDiag_RingWrite(&g_ring, 100, 7, "first");
    AcDiag_RingWrite(&g_ring, 101, 7, "second");
    cursor = 0;
    assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(rec.seq == 1 && rec.tick == 100 && rec.tid == 7 && strcmp(rec.text, "first") == 0);
    assert(lost == 0);
    assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(rec.seq == 2 && strcmp(rec.text, "second") == 0);
    assert(!AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));

    // --- a drain that resumes mid-stream picks up exactly where it left off ---
    AcDiag_RingWrite(&g_ring, 102, 7, "third");
    assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(rec.seq == 3 && strcmp(rec.text, "third") == 0);

    // --- text longer than a record is truncated, never overrun ---
    {
        char big[AC_DIAG_TEXT_MAX * 2];
        memset(big, 'x', sizeof(big));
        big[sizeof(big) - 1] = 0;
        AcDiag_RingWrite(&g_ring, 103, 7, big);
        assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
        assert(strlen(rec.text) == AC_DIAG_TEXT_MAX - 1);
    }

    // --- NULL text is a legal no-content record, not a crash ---
    AcDiag_RingWrite(&g_ring, 104, 7, NULL);
    assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(rec.text[0] == 0);

    // --- exactly one lap fits: nothing is lost at the boundary ---
    Reset();
    for (int i = 0; i < AC_DIAG_RING_SLOTS; ++i) AcDiag_RingWrite(&g_ring, (uint32_t)i, 1, "x");
    cursor = 0;
    for (int i = 0; i < AC_DIAG_RING_SLOTS; ++i) {
        assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
        assert(rec.seq == i + 1);
        assert(lost == 0);
    }
    assert(!AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(g_ring.lost == 0);

    // --- outrunning the drainer loses the OLDEST records, and says how many ---
    Reset();
    for (int i = 0; i < AC_DIAG_RING_SLOTS + 10; ++i) AcDiag_RingWrite(&g_ring, (uint32_t)i, 1, "y");
    cursor = 0;
    assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    // The first 10 are gone; the drain resumes at the oldest sequence still resident and
    // reports the gap rather than pretending the stream was continuous.
    assert(lost == 10);
    assert(rec.seq == 11);
    assert(g_ring.lost == 10);
    // The remainder is intact and loss-free.
    for (int i = 12; i <= AC_DIAG_RING_SLOTS + 10; ++i) {
        assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
        assert(rec.seq == i && lost == 0);
    }
    assert(!AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));

    // --- a record still being written is held back, not counted as lost ---
    // The writer has claimed sequence 2 and cleared the slot but not published it yet.
    Reset();
    AcDiag_RingWrite(&g_ring, 200, 1, "published");
    InterlockedIncrement(&g_ring.claimed);
    g_ring.slots[1].seq = 0;
    cursor = 0;
    assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(rec.seq == 1);
    assert(!AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));  // in flight: wait for it
    assert(lost == 0);
    assert(g_ring.lost == 0);
    assert(cursor == 1);                                        // and do NOT consume it
    // Once the writer publishes, the same cursor picks it up.
    g_ring.slots[1].tick = 201;
    g_ring.slots[1].tid = 1;
    AcDiag_CopyText(g_ring.slots[1].text, "late");
    g_ring.slots[1].hash = AcDiag_Hash(2, 201, 1, g_ring.slots[1].text);
    InterlockedExchange(&g_ring.slots[1].seq, 2);
    assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(rec.seq == 2 && strcmp(rec.text, "late") == 0 && lost == 0);

    // --- a payload corrupted after publication is a loss, not a plausible line ---
    // The race this closes: a writer preempted inside its copy is lapped, the slot is
    // reused and published by a newer writer, then the stale writer resumes and finishes
    // copying over the newer record's text. The sequence is untouched, so only the hash
    // can tell. Staged by hand, because it needs a thread suspended mid-memcpy.
    Reset();
    AcDiag_RingWrite(&g_ring, 300, 1, "the record as published");
    AcDiag_CopyText(g_ring.slots[0].text, "text from a lapped writer");
    cursor = 0;
    assert(!AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(lost == 1);
    assert(g_ring.lost == 1);

    // --- and a COMPLETE stale record, hash included, is rejected too ---
    // The payload-only hash would have accepted this: the stale writer finished its text
    // AND its hash, so the record is self-consistent -- just written for a different
    // sequence. Binding the sequence into the hash is what rules it out.
    Reset();
    AcDiag_RingWrite(&g_ring, 301, 1, "published as sequence 1");
    g_ring.slots[0].tick = 302;
    AcDiag_CopyText(g_ring.slots[0].text, "a complete record for sequence 513");
    g_ring.slots[0].hash = AcDiag_Hash(AC_DIAG_RING_SLOTS + 1, 302, 1, g_ring.slots[0].text);
    cursor = 0;
    assert(!AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(lost == 1);
    // A record whose hash still matches its payload is unaffected by that guard.
    Reset();
    AcDiag_RingWrite(&g_ring, 301, 1, "intact");
    cursor = 0;
    assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(strcmp(rec.text, "intact") == 0 && lost == 0);

    // --- a slot a writer lapped into mid-drain is a loss, and does not stall the drain ---
    // Only reachable under real concurrency (a writer overtaking the drainer between its
    // oldest-sequence check and its read), so it is staged by hand: the slot that should
    // hold sequence 6 already carries a later one.
    Reset();
    for (int i = 0; i < AC_DIAG_RING_SLOTS + 5; ++i) AcDiag_RingWrite(&g_ring, (uint32_t)i, 1, "z");
    InterlockedExchange(&g_ring.slots[5].seq, AC_DIAG_RING_SLOTS + 6);
    cursor = 5;
    assert(AcDiag_RingDrain(&g_ring, &cursor, &rec, &lost));
    assert(lost == 1);        // sequence 6 is gone
    assert(rec.seq == 7);     // and the drain continued rather than wedging on it
    return 0;
}
