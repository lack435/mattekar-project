// ac_cursor_cert_producer.h
//
// ADR 0024 cursor-conformance journal PRODUCER CORE, shared by every writer.
//
// The x86 bridge and the x64 UE process write into the same journal, under the
// same rules, and those rules are the part that is easy to get subtly wrong: the
// seqlock control read, the "controller must be proven live" gate, the
// per-generation ring rollover, and the coalescing that keeps a per-frame
// platform decision from overflowing a 512-slot ring in nine seconds. Duplicating
// them per producer would mean two places to get them wrong, so they live here and
// each producer supplies only its platform shim (environment, mapping, clock).
//
// Deliberately OS-FREE. It never includes <windows.h>: UE requires that header to
// be wrapped in its own Allow/Hide platform-types guards, and a shared header that
// dragged it in would either break that hygiene or force every includer into a
// particular order. Everything time-related is passed in as a nanosecond stamp the
// caller produces, so this compiles identically for both architectures and is
// covered by shared/tests/contract_assert.cpp on each.
//
// A producer ring is single-writer. Nothing here makes a ring safe against two
// writers; the caller must guarantee one thread (the bridge's Present thread, UE's
// game thread).

#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

// A compiler-level reordering fence. Both producers are MSVC on x86/x64, where the
// hardware does not reorder stores with other stores, so keeping the compiler from
// reordering them is the whole requirement for the publish protocols below.
// <intrin.h> is a compiler header, not a platform one, so it is safe inside UE.
#if defined(_MSC_VER)
#include <intrin.h>
#define AC_CURSOR_CERT_COMPILER_FENCE() _ReadWriteBarrier()
#else
#define AC_CURSOR_CERT_COMPILER_FENCE() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#endif

// The controller must keep proving it is alive. Its phase transitions and its
// per-interval beat are far more frequent than this, so the only thing that trips
// it is a controller that died or walked away -- after which a producer must stop
// writing into a mapping nobody is reading.
#define AC_CURSOR_CERT_HEARTBEAT_STALE_NS (5ull * 1000000000ull)

// How long an open (filled but unpublished) coalescing run may stay invisible.
// Coalescing publishes on BREAK rather than mutating an already-published event,
// so without this bound the final run of an assertion interval -- usually the
// terminal observation the evaluator cares most about -- would never appear.
#define AC_CURSOR_CERT_FLUSH_STALE_NS (50ull * 1000000ull)

// Stable snapshot of the runner-owned control record. Producer shims that need
// control metadata before Attach (the bridge chooses its primary/reload-spare
// slot here) use the same seqlock implementation as the attached writer.
static inline bool AcCursorCert_ReadControl(
    const volatile AcCursorCertControl* control, AcCursorCertControl* out)
{
    if (control == NULL || out == NULL) return false;
    for (int attempt = 0; attempt < 16; ++attempt)
    {
        const uint32_t opened = control->seq;
        if ((opened & 1u) != 0u) continue;
        AC_CURSOR_CERT_COMPILER_FENCE();
        AcCursorCertControl snapshot;
        memcpy(&snapshot, const_cast<const AcCursorCertControl*>(control),
            sizeof(snapshot));
        AC_CURSOR_CERT_COMPILER_FENCE();
        if (control->seq == opened) { *out = snapshot; return true; }
    }
    return false;
}

// A ring may be claimed only once for a mapping lifetime. Attach resets its
// evidence window, so reusing a retired/stale slot would erase the history the
// reload evaluator relies on. The controller may pre-stamp an unjoined ring's
// current generation; every other writer-owned field must remain initial.
static inline bool AcCursorCert_RingIsPristineForClaim(
    const AcCursorCertRing* ring, uint32_t producer, uint32_t generation)
{
    return ring != NULL && ring->producer == producer &&
        ring->bridge_epoch == 0u && ring->write_seq == 0u &&
        ring->overflow == 0u && ring->status == AC_CURSOR_CERT_RING_STATUS_NONE &&
        ring->generation == generation &&
        ring->processed_phase == AC_CURSOR_CERT_PHASE_IDLE;
}

// True when the runner-written control record is one this producer may join: the
// right protocol, the right fixed layout, and the run token this process holds.
static inline bool AcCursorCert_ControlIsJoinable(
    const AcCursorCertControl* control, uint32_t tokenHash)
{
    return control != NULL &&
        control->magic == AC_CURSOR_CERT_MAGIC &&
        control->version == AC_CURSOR_CERT_PROTOCOL_VERSION &&
        control->event_size == (uint32_t)sizeof(AcCursorCertEvent) &&
        control->producer_count == AC_CURSOR_CERT_PRODUCER_COUNT &&
        control->ring_capacity == AC_CURSOR_CERT_RING_CAPACITY &&
        control->token_hash == tokenHash;
}

// The outcome of a Commit(). A caller that gates on whether an observation was
// actually recorded needs to tell a coalesced success from an overflow drop --
// both of which the old bool return reported as false.
enum AcCursorCertCommit {
    AC_CURSOR_CERT_COMMIT_DROPPED   = 0, // not recorded: not attached, or the ring overflowed
    AC_CURSOR_CERT_COMMIT_OPENED    = 1, // recorded in a new slot
    AC_CURSOR_CERT_COMMIT_COALESCED = 2, // absorbed into the open run (repeat_count advanced)
};

// One producer's writer state over a joined journal.
class AcCursorCertWriter
{
public:
    // Claim `producer`'s ring over an already-validated mapping. bridgeEpoch is the
    // epoch the ring is bound to; the ABI defines 0 as the controller/UE lifetime
    // value, so a UE producer passes 0 and a bridge producer passes its epoch.
    void Attach(AcCursorCertJournal* journal, uint32_t producer,
        uint32_t bridgeEpoch, uint64_t nowNs)
    {
        Reset();
        if (journal == NULL || producer >= AC_CURSOR_CERT_PRODUCER_COUNT) return;
        AcCursorCertRing& ring = journal->rings[producer];
        if (!AcCursorCert_RingIsPristineForClaim(
                &ring, producer, journal->control.scenario_generation)) return;
        m_journal = journal;
        m_producer = producer;
        m_bridgeEpoch = bridgeEpoch;

        ring.producer = producer;
        ring.bridge_epoch = bridgeEpoch;
        ring.generation = journal->control.scenario_generation;
        ring.overflow = 0u;
        ring.processed_phase = AC_CURSOR_CERT_PHASE_IDLE;  // no phase processed for this claim yet
        // Announce the claim. Nothing else in the header can say it: a fresh claim
        // leaves write_seq 0 exactly like an untouched ring, and epoch zero is the
        // ABI's own value for the controller/UE lifetime rings.
        ring.status = AC_CURSOR_CERT_RING_STATUS_JOINED |
            AC_CURSOR_CERT_RING_STATUS_WAS_JOINED;
        AC_CURSOR_CERT_COMPILER_FENCE();
        ring.write_seq = 0u;

        // Start cost telemetry clean for the generation this ring is claimed on. A later
        // generation roll re-resets it; this covers the case where the ring is claimed directly
        // on the graded generation with no intervening roll. (C1d-A.)
        ResetCostStats(ring.generation);

        // Seed the liveness baseline AFTER the claim's final store, and mark it
        // unproven: the beat that frees this producer to emit must be one that
        // moved after the ring was claimed. Seeding before the claim would accept
        // a beat that landed during it, which proves nothing about a controller
        // that then stopped. A plain read is enough -- this is only the value to
        // compare against, and a newer one merely makes the rule stricter.
        m_lastHeartbeat = journal->control.controller_heartbeat;
        m_lastHeartbeatNs = nowNs;
        m_heartbeatProven = false;
    }

    // Release the ring. The open run is published first -- it is real evidence --
    // and the claim is withdrawn, so a reader can tell "a producer owns this ring"
    // from "a producer owned it and left" (a stopped PIE session, a bridge reload).
    void Detach()
    {
        if (m_journal != NULL && m_producer < AC_CURSOR_CERT_PRODUCER_COUNT)
        {
            PublishOpen();
            m_journal->rings[m_producer].status =
                AC_CURSOR_CERT_RING_STATUS_WAS_JOINED;
        }
        Reset();
    }

    bool Attached() const { return m_journal != NULL; }

    // Begin one event. Returns a zeroed, header-stamped event for the caller to
    // fill, or NULL when nothing may be written (not attached, a control record
    // caught mid-write, or a controller that is not proven live). A non-NULL
    // return MUST be followed by exactly one Commit().
    AcCursorCertEvent* Begin(uint32_t boundary, uint64_t nowNs)
    {
        if (m_journal == NULL) return NULL;
        AcCursorCertControl control;
        if (!ReadControl(control)) return NULL;
        if (!ControllerIsLive(control, nowNs)) return NULL;

        AcCursorCertEvent& event = m_scratch;
        memset(&event, 0, sizeof(event));
        event.boundary = boundary;
        event.producer = m_producer;
        event.scenario_id = control.scenario_id;
        event.scenario_generation = control.scenario_generation;
        event.phase = control.phase;
        event.repeat_count = 1u;
        event.timestamp_ns = nowNs;
        event.first_ts_ns = nowNs;
        event.last_ts_ns = nowNs;
        event.bridge_epoch = m_bridgeEpoch;
        return &event;
    }

    // Finish the event Begin() returned. An observation identical to the open run
    // is absorbed into it (repeat_count and last_ts_ns advance, EVENT_COALESCED is
    // set); anything else publishes the open run and opens a new one. Returns
    // COALESCED when absorbed, OPENED when a new slot was published, DROPPED when
    // nothing was recorded (not attached, or the ring overflowed this generation).
    AcCursorCertCommit Commit(uint64_t nowNs)
    {
        if (m_journal == NULL) return AC_CURSOR_CERT_COMMIT_DROPPED;
        AcCursorCertEvent identity;
        Normalize(m_scratch, identity);
        if (m_open && memcmp(&identity, &m_openIdentity, sizeof(identity)) == 0)
        {
            AcCursorCertEvent* open = OpenSlot();
            if (open != NULL)
            {
                // Coalescing never crosses a change in any observed field -- the
                // identity comparison above covers every one of them -- so the run
                // only ever grows in count and time.
                if (open->repeat_count < 0xFFFFFFFFu) ++open->repeat_count;
                open->last_ts_ns = nowNs;
                open->event_flags |= AC_CURSOR_CERT_EVENT_COALESCED;
                return AC_CURSOR_CERT_COMMIT_COALESCED;
            }
        }
        PublishOpen();
        OpenNew(nowNs);
        return m_open ? AC_CURSOR_CERT_COMMIT_OPENED : AC_CURSOR_CERT_COMMIT_DROPPED;
    }

    // The scenario generation the control record currently carries, via the same
    // seqlock snapshot Begin() uses. Read-only. Returns false (leaving outGen
    // untouched) when not attached or the control record could not be read stably;
    // a caller that resets per-generation state must skip rather than reset on a
    // failed read. Used by the WIN32 observer to reset its change-gate on a new
    // generation without duplicating the seqlock rule.
    bool CurrentGeneration(uint32_t& outGen)
    {
        if (m_journal == NULL) return false;
        AcCursorCertControl control;
        if (!ReadControl(control)) return false;
        outGen = control.scenario_generation;
        return true;
    }

    // Scenario id from one stable control snapshot. Used by cert-only observers
    // whose diagnostic work must be confined to their declared scenario.
    bool CurrentScenario(uint32_t& outScenario)
    {
        if (m_journal == NULL) return false;
        AcCursorCertControl control;
        if (!ReadControl(control)) return false;
        outScenario = control.scenario_id;
        return true;
    }

    // Generation AND phase from ONE seqlock snapshot, so a caller whose change-gate keys on both
    // never mixes a generation and a phase read from two different control records (which two
    // separate CurrentGeneration/phase reads could, across a controller phase transition). Returns
    // false (leaving the outs untouched) when not attached or the control could not be read stably.
    bool CurrentGenerationAndPhase(uint32_t& outGen, uint32_t& outPhase)
    {
        if (m_journal == NULL) return false;
        AcCursorCertControl control;
        if (!ReadControl(control)) return false;
        outGen = control.scenario_generation;
        outPhase = control.phase;
        return true;
    }

    // Per-tick upkeep. Two jobs:
    //
    // Publish an open run whose observation window has closed -- the controller
    // moved to another phase, or the run has been invisible past the staleness
    // bound -- since coalescing publishes on break and the last run of an interval
    // would otherwise never appear.
    //
    // And keep an IDLE ring's generation current. Without that, a producer that is
    // alive and ticking but simply had nothing to report would lag the armed
    // generation, and a lagging ring makes the whole journal untrustworthy -- so
    // "the resolver had no decision to make in this interval" would read as "a
    // writer stalled". Those are different facts and the trace has to tell them
    // apart: a producer that has genuinely stopped ticking still lags, because it
    // is not running this. Safe and cheap to call every tick.
    void Flush(uint64_t nowNs)
    {
        // Invalidate the per-tick control snapshot CommitFrameCost seals from until this Flush
        // reads a live control (round-2 finding 3: seal from the SAME read that processes the
        // phase, never an independent one that could straddle a phase change).
        m_flushHaveControl = false;
        if (m_journal == NULL) return;
        AcCursorCertControl control;
        if (!ReadControl(control)) return;
        if (!ControllerIsLive(control, nowNs)) return;
        m_flushGen = control.scenario_generation;
        m_flushPhase = control.phase;
        m_flushHaveControl = true;
        if (m_open)
        {
            const bool phaseMoved = control.phase != m_openPhase;
            const bool stale = nowNs >= m_openFirstNs &&
                (nowNs - m_openFirstNs) >= AC_CURSOR_CERT_FLUSH_STALE_NS;
            if (phaseMoved || stale) PublishOpen();
        }
        // Only with nothing open: an open run's slot index belongs to the
        // generation it was opened under.
        if (!m_open) RollTo(control.scenario_generation);
        // Acknowledge the phase this producer has now PROCESSED for the current generation:
        // its terminal coalescing run for any earlier phase is published (PublishOpen above
        // fires on the phase break), so a reader seeing processed_phase == COMPLETE on this
        // generation knows the terminal DWELL run is visible. Only claim it while the ring is
        // ACTUALLY on the current generation -- an open run still holding the ring on an older
        // generation means this generation's terminal is not settled yet, so leave the ack
        // behind until the roll happens. Published last (after the generation store) and read
        // under the reader's header-stability rule, so the pairing can never tear. (R2.)
        AcCursorCertRing& ring = m_journal->rings[m_producer];
        if (ring.generation == control.scenario_generation)
        {
            AC_CURSOR_CERT_COMPILER_FENCE();
            ring.processed_phase = control.phase;
        }
    }

    // Cost telemetry (ADR 0024 C1d-A). The caller brackets each region of its per-frame
    // journal work with two clock reads and hands the delta here; the writer sums it into a
    // pending-frame accumulator. Cheap and safe to call when not attached (a no-op).
    void AddFrameCost(uint64_t deltaNs)
    {
        if (m_journal == NULL) return;
        // deltaNs is (end - start) from the caller's monotonic QPC clock; the caller is
        // responsible for not passing a backwards interval (it reads the same clock this core is
        // handed everywhere else). Summed across the frame's several journal regions.
        m_pendingFrameCostNs += deltaNs;
    }

    // Fold the pending per-frame cost into the current generation's stats and start a new
    // frame. Called once per frame after the frame's journal work (its own Flush cost included).
    // A frame with no journal work folds a zero sample, which is correct: it is a real frame
    // whose per-frame journal cost was ~nil, and the ADR budget is stated per frame.
    void CommitFrameCost()
    {
        if (m_journal == NULL || m_producer >= AC_CURSOR_CERT_PRODUCER_COUNT)
        {
            m_pendingFrameCostNs = 0u;
            return;
        }
        AcCursorCertCostStats& cost = m_journal->costs[m_producer];
        // Once SEALED, the bounded measurement window is closed: drop the pending sample and fold
        // nothing, so cheap post-COMPLETE idle frames cannot dilute the graded p95. Cleared per
        // generation by ResetCostStats. (Round-2 finding 3.)
        if (cost.sealed_phase != 0u) { m_pendingFrameCostNs = 0u; return; }

        const uint64_t frameCost = m_pendingFrameCostNs;
        m_pendingFrameCostNs = 0u;

        // Decide whether this fold SEALS the window. Two rules (round-2 finding 3):
        //  * Use the SAME control snapshot THIS frame's Flush processed (m_flush*), not an
        //    independent re-read -- a phase change between Flush and here must not seal a frame
        //    whose Flush did not process COMPLETE. A failed Flush read (m_flushHaveControl false)
        //    just defers the seal.
        //  * Seal only on the SECOND consecutive COMPLETE flush. A frame's observer cost is added
        //    to pending by FCostScope and folded on the NEXT commit, so the terminal frame's
        //    observer work lands one tick after COMPLETE is first seen -- whatever the order of
        //    the Tick vs the observers. Waiting one extra COMPLETE tick guarantees that terminal
        //    observer cost is folded before the window freezes (else a sealed early frame would
        //    discard it). The controller holds COMPLETE across the wait, so this always converges.
        if (m_flushHaveControl && m_flushGen == cost.generation &&
            m_flushPhase == AC_CURSOR_CERT_PHASE_COMPLETE)
        {
            if (m_completeCommits < 0xFFFFFFFFu) ++m_completeCommits;
        }
        else
        {
            m_completeCommits = 0u;
        }
        const uint32_t seal = (m_completeCommits >= 2u) ? AC_CURSOR_CERT_PHASE_COMPLETE : 0u;

        // Seqlock publish so the x64 controller never reads a torn 64-bit accumulator written by
        // the x86 bridge. Single writer, so this never races itself; the barrier only orders the
        // odd marker, the field stores, and the even marker for the cross-process reader. The fold
        // and the seal are published together, so a reader that sees sealed also sees the final
        // frame counted.
        const uint32_t opened = cost.seq;
        cost.seq = opened + 1u;                 // -> odd: a reader must retry
        AC_CURSOR_CERT_COMPILER_FENCE();
        if (cost.frames < 0xFFFFFFFFFFFFFFFFull) cost.frames += 1u;
        cost.sum_ns += frameCost;
        if (frameCost > cost.max_ns) cost.max_ns = frameCost;
        const uint32_t bucket = AcCursorCert_CostBucket(frameCost);
        if (bucket < AC_CURSOR_CERT_COST_BUCKET_COUNT &&
            cost.buckets[bucket] < 0xFFFFFFFFu)
        {
            ++cost.buckets[bucket];
        }
        cost.sealed_phase = seal;
        AC_CURSOR_CERT_COMPILER_FENCE();
        cost.seq = opened + 2u;                 // -> even: the snapshot is stable again
    }

private:
    void Reset()
    {
        m_journal = NULL;
        m_producer = AC_CURSOR_CERT_PRODUCER_COUNT;
        m_bridgeEpoch = 0u;
        m_sequence = 0u;
        m_lastHeartbeat = 0u;
        m_lastHeartbeatNs = 0u;
        m_heartbeatProven = false;
        m_open = false;
        m_openPhase = 0u;
        m_openFirstNs = 0u;
        m_pendingFrameCostNs = 0u;
        m_flushGen = 0u;
        m_flushPhase = 0u;
        m_flushHaveControl = false;
        m_completeCommits = 0u;
        memset(&m_scratch, 0, sizeof(m_scratch));
        memset(&m_openIdentity, 0, sizeof(m_openIdentity));
    }

    // Seqlock read of the runner-written control record. False when it cannot get a
    // stable even-sequence snapshot; the event is then dropped rather than torn.
    bool ReadControl(AcCursorCertControl& out) const
    {
        return AcCursorCert_ReadControl(&m_journal->control, &out);
    }

    // Liveness is a beat this producer WATCHED MOVE, never a value it merely found.
    // A controller that died before the producer joined leaves an unchanging
    // heartbeat that a time-since-join rule would call fresh for the whole
    // staleness window, so nothing is emitted until one beat has been observed to
    // change since the ring was claimed. A zero heartbeat means "stale controller"
    // by ABI, and no usable clock means the staleness rule cannot be enforced at
    // all -- both are unsafe, not live.
    bool ControllerIsLive(const AcCursorCertControl& control, uint64_t nowNs)
    {
        if (control.controller_heartbeat == 0u) return false;
        if (nowNs == 0u) return false;
        if (control.controller_heartbeat != m_lastHeartbeat)
        {
            m_lastHeartbeat = control.controller_heartbeat;
            m_lastHeartbeatNs = nowNs;
            m_heartbeatProven = true;
            return true;
        }
        if (!m_heartbeatProven || m_lastHeartbeatNs == 0u) return false;
        return nowNs - m_lastHeartbeatNs <= AC_CURSOR_CERT_HEARTBEAT_STALE_NS;
    }

    // Everything an observation IS, with everything about WHEN it happened removed.
    // Two events with equal identity are the same decision observed twice, so they
    // may coalesce. Defined by exclusion rather than by listing the fields that
    // matter: an additive ABI field then joins the identity automatically instead of
    // silently becoming invisible to coalescing.
    static void Normalize(const AcCursorCertEvent& in, AcCursorCertEvent& out)
    {
        memcpy(&out, &in, sizeof(out));
        out.sequence = 0u;
        out.repeat_count = 0u;
        out.timestamp_ns = 0u;
        out.first_ts_ns = 0u;
        out.last_ts_ns = 0u;
        out.event_flags &= ~(uint32_t)AC_CURSOR_CERT_EVENT_COALESCED;
    }

    // The open run's slot. An open event lives AT write_seq and is therefore not
    // yet visible to a reader (a reader only trusts slots below write_seq), which
    // is what makes coalescing safe without a per-event seqlock: a published event
    // is never mutated.
    AcCursorCertEvent* OpenSlot()
    {
        AcCursorCertRing& ring = m_journal->rings[m_producer];
        if (ring.write_seq >= AC_CURSOR_CERT_RING_CAPACITY) return NULL;
        return &ring.events[ring.write_seq];
    }

    void PublishOpen()
    {
        if (!m_open) return;
        m_open = false;
        AcCursorCertRing& ring = m_journal->rings[m_producer];
        if (ring.write_seq >= AC_CURSOR_CERT_RING_CAPACITY) return;
        AC_CURSOR_CERT_COMPILER_FENCE();
        ring.write_seq = ring.write_seq + 1u;  // slot filled; publish it
    }

    // Move this ring onto `generation`, restarting it. Capacity and the overflow
    // flag are PER GENERATION (the ABI's rule is "overflow within a single scenario
    // generation"); without the restart, capacity would be a whole-process budget
    // and a long-lived process would condemn every later scenario as overflowed.
    //
    // A rollover REWRITES slots a reader may be copying, so it is not covered by
    // the append-only argument. What makes it safe is the reader's header-stability
    // rule (it copies each ring header, then its body, then re-reads the header and
    // retries if it moved), resting on two things: x86/x64 store ordering publishes
    // the reset before the new generation, and the controller's generations strictly
    // increase, so a rollover always changes the header and can never reproduce an
    // earlier one. Filtering on each event's own generation is NOT sufficient on its
    // own -- a half-written new event already carries the new generation.
    // Reset this producer's cost accumulators to cover `generation` only, under the cost
    // seqlock. A new generation has spent no journal time yet, so the warmup generation's
    // samples must not linger into the graded one -- the controller reads these at COMPLETE and
    // trusts them only when `generation` matches the graded generation. (C1d-A.)
    void ResetCostStats(uint32_t generation)
    {
        AcCursorCertCostStats& cost = m_journal->costs[m_producer];
        const uint32_t opened = cost.seq;
        cost.seq = opened + 1u;                 // -> odd
        AC_CURSOR_CERT_COMPILER_FENCE();
        cost.generation = generation;
        cost.frames = 0u;
        cost.sum_ns = 0u;
        cost.max_ns = 0u;
        cost.sealed_phase = 0u;  // a new generation reopens the measurement window
        m_completeCommits = 0u;  // and restarts the two-COMPLETE-tick seal latch
        memset(cost.buckets, 0, sizeof(cost.buckets));
        AC_CURSOR_CERT_COMPILER_FENCE();
        cost.seq = opened + 2u;                 // -> even
        m_pendingFrameCostNs = 0u;
    }

    void RollTo(uint32_t generation)
    {
        AcCursorCertRing& ring = m_journal->rings[m_producer];
        if (ring.generation == generation) return;
        ResetCostStats(generation);
        ring.overflow = 0u;
        // The processed-phase ack is scoped to a generation; a new generation has processed
        // nothing yet, so reset it BEFORE the new generation becomes visible (else a COMPLETE
        // ack from the previous generation would linger into the new one's ARM). (R2.)
        ring.processed_phase = AC_CURSOR_CERT_PHASE_IDLE;
        AC_CURSOR_CERT_COMPILER_FENCE();
        ring.write_seq = 0u;
        AC_CURSOR_CERT_COMPILER_FENCE();
        ring.generation = generation;
    }

    void OpenNew(uint64_t nowNs)
    {
        RollTo(m_scratch.scenario_generation);
        AcCursorCertRing& ring = m_journal->rings[m_producer];
        if (ring.write_seq >= AC_CURSOR_CERT_RING_CAPACITY)
        {
            ring.overflow = 1u;
            return;
        }
        ring.generation = m_scratch.scenario_generation;
        m_scratch.sequence = ++m_sequence;
        ring.events[ring.write_seq] = m_scratch;
        Normalize(m_scratch, m_openIdentity);
        m_open = true;
        m_openPhase = m_scratch.phase;
        m_openFirstNs = nowNs;
    }

    AcCursorCertJournal* m_journal = NULL;
    uint32_t m_producer = AC_CURSOR_CERT_PRODUCER_COUNT;
    uint32_t m_bridgeEpoch = 0u;
    uint32_t m_sequence = 0u;        // per-producer monotonic event sequence
    uint32_t m_lastHeartbeat = 0u;   // last controller beat this producer observed
    uint64_t m_lastHeartbeatNs = 0u;
    bool m_heartbeatProven = false;  // a beat has MOVED since this ring was claimed
    bool m_open = false;             // a filled, unpublished slot is coalescing
    uint32_t m_openPhase = 0u;
    uint64_t m_openFirstNs = 0u;
    uint64_t m_pendingFrameCostNs = 0u; // cost accumulated this frame, folded by CommitFrameCost
    // The control snapshot THIS tick's Flush processed, so CommitFrameCost seals from the same
    // read (not an independent one). m_completeCommits counts consecutive COMPLETE flushes; the
    // window seals on the 2nd so the terminal frame's observer cost is folded first. (C1d-A.)
    uint32_t m_flushGen = 0u;
    uint32_t m_flushPhase = 0u;
    bool m_flushHaveControl = false;
    uint32_t m_completeCommits = 0u;

    AcCursorCertEvent m_scratch = {};
    AcCursorCertEvent m_openIdentity = {};
};
