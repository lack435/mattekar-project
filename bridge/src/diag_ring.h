// diag_ring.h -- the lock-free record ring behind the bridge's durable diagnostic log.
//
// #1443: the client sometimes exits with no message at all, and the bridge's existing
// OutputDebugStringA lines go to a debugger nobody is attached to. The log that replaces
// them is written from wherever the interesting things happen -- the FrameSleep tick, the
// EndScene detour, an unhandled-exception filter -- so the WRITE side must never do I/O,
// never allocate, and never block. That is this ring: a fixed-size array of fixed-size
// records, claimed with one InterlockedIncrement. A separate drain thread turns the
// records into file bytes (diag_log.cpp).
//
// Split into its own header so the sequencing rules below -- publish/retry, wrap, overrun
// accounting, truncation -- are exercised by bridge/tests/diag_ring_test.cpp rather than
// only by a live client that is hard to make crash on demand.
#pragma once

#include <windows.h>
#include <stdint.h>

// One record's text budget. Sized against the longest line the bridge actually writes --
// the state/context line, which carries the frame, mode, cell, position, tick age and the
// current phase string, and measured live at ~195 characters. 192 clipped it; 256 leaves
// headroom for a longer phase without making the ring expensive (the whole thing is
// ~137 KB of process-private memory).
#define AC_DIAG_TEXT_MAX 256
// Power of two so the modulo is a mask. ~10 s of heartbeat plus every state change that
// precedes a death; the drain thread empties it 4x a second, so overruns need a burst.
#define AC_DIAG_RING_SLOTS 512

typedef struct AcDiagRecord {
    // Claim sequence, 1-based. 0 is the RESERVED "empty or being written" value: a writer
    // clears it before touching the payload and stores the real sequence last, so a
    // drainer that sees a nonzero seq, copies, and re-reads the SAME seq has a record no
    // writer was inside. Anything else is a torn read and is accounted as a loss.
    volatile LONG seq;
    uint32_t tick;   // GetTickCount() at the write
    uint32_t tid;    // writing thread
    uint32_t hash;   // AcDiag_Hash over seq + the two fields above + text; see below
    char     text[AC_DIAG_TEXT_MAX];
} AcDiagRecord;

typedef struct AcDiagRing {
    volatile LONG claimed;  // total records ever claimed; the next sequence is claimed+1
    volatile LONG lost;     // records that were overwritten or torn before a drain saw them
    AcDiagRecord  slots[AC_DIAG_RING_SLOTS];
} AcDiagRing;

// Copy `text` into `dst` (capacity AC_DIAG_TEXT_MAX), always NUL-terminated, truncating
// what does not fit. No CRT: this runs in an injected DLL, and on the crash path.
static __inline void AcDiag_CopyText(char* dst, const char* text) {
    uint32_t i = 0;
    if (!dst) return;
    if (text) {
        for (; i + 1u < (uint32_t)AC_DIAG_TEXT_MAX && text[i]; ++i) dst[i] = text[i];
    }
    dst[i] = 0;
}

// FNV-1a binding a record's payload to the SEQUENCE it was written for. This is what
// makes a torn record detectable rather than merely improbable: a writer preempted inside
// its copy can be lapped by a later writer using the same slot, resume, and overwrite that
// newer record's text. The sequence field alone cannot see it -- the newer sequence is
// sitting there, stable -- and neither can a hash over the payload alone, because a stale
// writer that completes BOTH its text and its hash leaves a self-consistent record under
// someone else's sequence. Hashing the intended sequence in is what rules that out: the
// drainer re-derives the hash from its own copy using the sequence it asked for, so a
// stale payload can never match. Never returns 0, so a zeroed slot cannot look valid.
static __inline uint32_t AcDiag_Hash(LONG seq, uint32_t tick, uint32_t tid,
                                     const char* text) {
    uint32_t h = 2166136261u;
    uint32_t i;
    h = (h ^ (uint32_t)seq) * 16777619u;
    h = (h ^ tick) * 16777619u;
    h = (h ^ tid) * 16777619u;
    for (i = 0; i < (uint32_t)AC_DIAG_TEXT_MAX && text[i]; ++i)
        h = (h ^ (uint32_t)(unsigned char)text[i]) * 16777619u;
    h = (h ^ i) * 16777619u;  // length, so a truncation cannot collide with the shorter text
    return h ? h : 1u;
}

// Claim a slot and publish one record. Callable from any thread at any time, including
// before the drain thread exists (the records simply wait in the ring) and from an
// unhandled-exception filter.
static __inline void AcDiag_RingWrite(AcDiagRing* ring, uint32_t tick, uint32_t tid,
                                      const char* text) {
    LONG seq;
    AcDiagRecord* slot;
    if (!ring) return;
    seq = InterlockedIncrement(&ring->claimed);
    slot = &ring->slots[(uint32_t)(seq - 1) & (AC_DIAG_RING_SLOTS - 1u)];
    InterlockedExchange(&slot->seq, 0);  // mark in-progress BEFORE the payload moves
    slot->tick = tick;
    slot->tid = tid;
    AcDiag_CopyText(slot->text, text);
    slot->hash = AcDiag_Hash(seq, tick, tid, slot->text);
    InterlockedExchange(&slot->seq, seq); // publish last (and a full fence on x86)
}

// Drain the next record after *cursor into *out.
//
// *cursor is the last sequence this drainer consumed (start at 0). Returns true when a
// record was produced, false when the ring is caught up. `lost_out` (optional) receives
// the number of records skipped for this call: a burst that outran the drainer overwrites
// the oldest slots, and a record whose sequence moved while being copied was overwritten
// mid-read. Both are real losses and are reported rather than silently papered over --
// a log that quietly drops the lines before a death is worse than one that says it did.
static __inline int AcDiag_RingDrain(AcDiagRing* ring, LONG* cursor, AcDiagRecord* out,
                                     LONG* lost_out) {
    LONG claimed, want, oldest, before, after;
    AcDiagRecord* slot;
    if (lost_out) *lost_out = 0;
    if (!ring || !cursor || !out) return 0;
    for (;;) {
        claimed = InterlockedCompareExchange(&ring->claimed, 0, 0);
        if (*cursor >= claimed) return 0;           // caught up
        // The oldest sequence the ring can still hold. Anything below it is gone.
        oldest = claimed - (LONG)AC_DIAG_RING_SLOTS + 1;
        if (oldest < 1) oldest = 1;
        want = *cursor + 1;
        if (want < oldest) {
            if (lost_out) *lost_out += oldest - want;
            InterlockedExchangeAdd(&ring->lost, oldest - want);
            want = oldest;
        }
        slot = &ring->slots[(uint32_t)(want - 1) & (AC_DIAG_RING_SLOTS - 1u)];
        before = InterlockedCompareExchange(&slot->seq, 0, 0);
        if (before == want) {
            uint32_t i;
            out->seq = want;
            out->tick = slot->tick;
            out->tid = slot->tid;
            out->hash = slot->hash;
            for (i = 0; i < (uint32_t)AC_DIAG_TEXT_MAX; ++i) out->text[i] = slot->text[i];
            out->text[AC_DIAG_TEXT_MAX - 1] = 0;
            after = InterlockedCompareExchange(&slot->seq, 0, 0);
            // Both guards are needed. The sequence catches a slot reused under us; the
            // hash catches a payload that was corrupted by a lapped writer finishing its
            // copy into a slot it no longer owns, which leaves the sequence untouched.
            if (after == want &&
                AcDiag_Hash(want, out->tick, out->tid, out->text) == out->hash) {
                *cursor = want;
                return 1;
            }
        }
        // seq == 0 means a writer is inside this slot. If the ring has NOT lapped past
        // `want`, that writer is filling `want` itself: it is a record in flight, not a
        // lost one, so stop here and let the next drain pass pick it up in order.
        if (before == 0 && claimed < want + (LONG)AC_DIAG_RING_SLOTS) return 0;
        // Otherwise the slot has been reused for a later sequence (or was reused while we
        // copied it). `want` is genuinely gone; count it and move on.
        if (lost_out) *lost_out += 1;
        InterlockedExchangeAdd(&ring->lost, 1);
        *cursor = want;
    }
}
