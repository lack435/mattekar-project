// sound_control.cpp -- ADR 0025 P2 PR-F: suppression + drain handshake + readiness.
//
// See sound_control.h for the design. This file owns four bridge-internal pieces:
//
//   1. The lock-free suppression word (g_suppressed) the dispatch reads.
//   2. The seqlocked AcAudioControl publication + its control mirror (g_mir), the
//      single authority the render tick AND the stall watchdog both compute from,
//      serialized by g_controlCS. FAULT is sticky in the mirror within a generation.
//      Request handling uses serial-number ordering for g_lastReqGen (new across
//      uint32 wrap, stale/duplicate otherwise) and a separate g_pendingDrainGen so an
//      incomplete drain RETRIES on later ticks instead of falsely acknowledging.
//   3. The RETAINED-VOICE registry: a bounded (<=16) set of AddRef'd
//      IDirectSoundBuffer* the render thread mirrors from the live voice ring each
//      tick AND notes at dispatch time (a non-blocking TryEnter handoff, so a voice
//      that starts between ticks is captured before a stall). The watchdog silences
//      through these COM refs alone -- never the client ring/SoundBuf structs -- so an
//      off-render-thread Stop is lifetime-safe (our AddRef holds the buffer). CRUCIAL:
//      g_retCS is NEVER held across a blocking COM call -- Stop/rewind copies the set
//      (taking an extra AddRef) under the lock, then Stops UNLOCKED, so the render tick
//      can never block on the watchdog's DirectSound calls.
//   4. The stall watchdog thread: samples the present serial and, on a stalled un-acked
//      REPLAY request (revalidated under the control lock), publishes FAULT +
//      Stop/rewinds the retained voices.
//
// The whole handshake runs on the client render thread (the tick) except the watchdog
// (its own thread). Both are serialized against each other by g_controlCS/g_retCS. The
// tick is non-blocking and does NO I/O (it runs through the eject teardown EndScene
// drain -- see re/offsets/sound.md sec 8 / the endscene-tick-no-blocking-io rule).

#include <windows.h>
#include <stdint.h>
#include <string.h>
#include "sound_control.h"
#include "sound_hook.h"           // AcBridge_SnapshotVoiceBuffers, AcBridge_SoundContextHooksInstalled
#include "sound_egress.h"         // AcBridge_GetEgressDiag / AcEgressDiag
#include "present_hook.h"         // AcBridge_GetPresentSerial
#include "ac_bridge_protocol.h"
#include "audio_mode_policy.h"

namespace {
    // ---- COM dispatch on IDirectSoundBuffer (all __stdcall, x86 COM) ----
    // Vtable slots (static analysis of SoundBuf): IUnknown AddRef=1,
    // Release=2; IDirectSoundBuffer SetCurrentPosition=13 (off 0x34, SoundBuf_Play),
    // Stop=18 (off 0x48, SoundBuf_Stop).
    const int VT_ADDREF = 1, VT_RELEASE = 2, VT_SETPOS = 13, VT_STOP = 18;
    typedef long(__stdcall* IUnkRefFn)(void*);
    typedef long(__stdcall* DsStopFn)(void*);
    typedef long(__stdcall* DsSetPosFn)(void*, unsigned int);

    inline void* const* Vtbl(void* p) { return *reinterpret_cast<void* const* const*>(p); }
    long ComAddRef(void* p)  { return reinterpret_cast<IUnkRefFn>(Vtbl(p)[VT_ADDREF])(p); }
    long ComRelease(void* p) { return reinterpret_cast<IUnkRefFn>(Vtbl(p)[VT_RELEASE])(p); }
    long ComStop(void* p)    { return reinterpret_cast<DsStopFn>(Vtbl(p)[VT_STOP])(p); }
    long ComSetPos0(void* p) { return reinterpret_cast<DsSetPosFn>(Vtbl(p)[VT_SETPOS])(p, 0); }

    // ---- the control mirror (bridge-side authority; g_controlCS guards writes) ----
    struct ControlMirror {
        uint32_t write_seq;      // even at rest; seqlock parity for AcAudioControl
        uint32_t epoch;          // == AcSoundEvents.epoch for this install
        uint32_t generation;     // bumped per REPLAY/EMITTING transaction; FAULT-scoping unit
        uint32_t acked_mode_gen; // last request generation acknowledged
        uint32_t acked_mode;     // AcAudioMode acked, or AC_AUDIO_MODE_REJECTED
        uint32_t flags;          // AcAudioControlFlags (FAULT sticky within a generation)
        uint32_t fault_code;     // AcAudioFaultCode
        uint32_t suppress_cutover_seq; // v62: sound_events.seq captured at the OFF->ON arm;
                                       // 0 while no REPLAY is armed. See PublishControlLocked.
    };
    ControlMirror g_mir = {};
    // Last request PAIR handled (g_controlCS). A request is actionable iff its
    // (mode_gen, desired_mode) differs from this -- so a duplicate is idempotent, AND a
    // same-mode_gen fallback from a rejected EMITTING to REPLAY still fires (the ADR's
    // "a later legitimate REPLAY in the same generation still succeeds"). Strict-greater
    // would have wrongly ignored that fallback.
    uint32_t g_lastReqGen  = 0;
    uint32_t g_lastReqMode = 0xFFFFFFFEu; // sentinel: no request handled yet (not a real mode)
    uint32_t g_pendingDrainGen = 0; // a REPLAY/EMITTING gen whose drain has not completed
      uint32_t g_pendingDrainMode = AC_AUDIO_MODE_REJECTED; // g_controlCS; sentinel means none
      bool g_requireNewerRequestAfterReset = false; // same-gen fallback forbidden until fresh request
      bool g_resetRequestUnresolved = false; // reset saw an odd/torn request; reject first coherent pair
    // The EndScene hook starts ticking BEFORE AcBridge_InstallSoundContextHooks runs later in
    // AcBridge_InstallPresentHook, so early ticks see hooks-not-installed. That is the install
    // WINDOW, not a failure -- only publish FAULT(install) once the install has been ATTEMPTED
    // and did not take (set by AcBridge_AudioMarkInstallAttempted after the install call).
    volatile LONG g_installAttempted = 0;

    CRITICAL_SECTION g_controlCS;
    CRITICAL_SECTION g_retCS;
    CRITICAL_SECTION g_watchLifeCS; // serializes Start/StopAudioWatchdog (watchdog thread NEVER takes it -> no join deadlock)
    bool g_locksInit = false;

    void EnsureLocksInit() {
        if (g_locksInit) return;
        // dllmain (DLL_PROCESS_ATTACH / bootstrap) is single-threaded here, so this is
        // race-free on first use; the watchdog is not yet started.
        InitializeCriticalSection(&g_controlCS);
        InitializeCriticalSection(&g_retCS);
        InitializeCriticalSection(&g_watchLifeCS);
        g_locksInit = true;
    }

    // Suppression word: render thread is the sole writer; the dispatch (same thread)
    // and the watchdog/diag (cross-thread, advisory) read it.
      volatile LONG g_suppressed = 0;
      // Explicit authorization token for the egress sentinel. Reset starts in the
      // legacy/bootstrap audible posture; every ownership transition revokes it
      // before arming suppression, and only a completed EMITTING drain restores it.
      volatile LONG g_directEmissionAuthorized = 1;
      // Last live shared region observed by TickAudio. The egress detour uses it
      // only while installed; teardown quiesces that detour before clearing this
      // pointer in AcBridge_ReleaseRetainedVoices.
      void* volatile g_audioShared = nullptr;

    // Retained-voice registry (AddRef'd IDirectSoundBuffer*). g_retCS-guarded. ReconcileLocked
    // REBUILDS this from the live ring every tick, so it never grows unbounded: after a reconcile
    // it holds exactly the <=16 ring buffers, and the <=16 currently-PLAYING voices are ALWAYS in
    // the ring, hence always captured. The dispatch-time note only bridges the sub-tick gap for a
    // just-started PUBLISH-ONLY voice (a suppressed play never reaches COM, so needs no silencing);
    // the 64-entry headroom (4x the ring) covers up to (64 - last-reconcile <=16) distinct new
    // audible buffers per ~10ms interval, far beyond any rate the 16-voice ring can produce (an
    // overflow is counted in g_noteDropped). Why this is FAIL-CLOSED regardless: (1) the PRIMARY
    // REPLAY drain reads the ring directly, so its completeness is note-independent; (2) a stalled
    // render ALWAYS publishes FAULT (mode transaction blocked) irrespective of note coverage -- a
    // note drop can only leave one voice audible on an already-frozen+FAULTed client, which is the
    // ADR's explicitly best-effort stall silence, never a false REPLAY certification.
    const uint32_t RET_MAX = 64;
    void*    g_ret[RET_MAX] = { nullptr };
    uint32_t g_retCount = 0;

    // Watchdog. Start/Stop are called ONLY from the bridge lifecycle path (install / rollback /
    // teardown), NEVER from the render tick, so g_watchThread/g_watchStopEvent are only ever
    // touched by those sequential calls -- no render involvement, no lock needed on the handles.
    // g_watchdogRunning is an atomic the render tick READS to gate REPLAY readiness (fail-closed:
    // no live stall watchdog -> no certified REPLAY).
    HANDLE        g_watchThread = nullptr;
    HANDLE        g_watchStopEvent = nullptr;
    volatile LONG g_watchdogRunning = 0;      // 1 while a worker is live (set by Start, cleared on exit/Stop)
    const DWORD    WATCH_INTERVAL_MS  = 100;  // sample cadence
    const uint32_t STALL_THRESHOLD_MS = 1000; // un-acked REPLAY + no serial progress this long => stall
    const DWORD    WATCH_JOIN_MS      = 5000;  // bounded join (the watchdog only sleeps + brief CS + Stop)

    // Diagnostics (bridge-internal).
    volatile LONG g_drains = 0, g_stops = 0, g_rejects = 0, g_watchdogFaults = 0, g_noteDropped = 0;

    // Seqlock reader for the UE-written AcAudioRequest. Returns false (skip) if the
    // writer holds it odd across our bounded retries. Does NOT take any bridge lock.
    bool ReadRequest(const AcAudioRequest* req, uint32_t* modeGen, uint32_t* desired) {
        if (!req) return false;
        for (int t = 0; t < 8; ++t) {
            uint32_t s1 = *reinterpret_cast<volatile const uint32_t*>(&req->write_seq);
            if (s1 & 1u) continue;            // writer mid-update
            MemoryBarrier();
            uint32_t mg = req->mode_gen;
            uint32_t dm = req->desired_mode;
            MemoryBarrier();
            uint32_t s2 = *reinterpret_cast<volatile const uint32_t*>(&req->write_seq);
            if (s1 == s2) { *modeGen = mg; *desired = dm; return true; }
        }
        return false;
    }

    // Publish the mirror to the shared control block under a seqlock. CALLER HOLDS g_controlCS.
    void PublishControlLocked(AcAudioControl* ctl) {
        uint32_t s = g_mir.write_seq + 1u;    // odd: update in progress
        ctl->write_seq = s;
        MemoryBarrier();
        ctl->epoch          = g_mir.epoch;
        ctl->generation     = g_mir.generation;
        ctl->acked_mode_gen = g_mir.acked_mode_gen;
        ctl->acked_mode     = g_mir.acked_mode;
        ctl->flags          = g_mir.flags;
        ctl->fault_code     = g_mir.fault_code;
        ctl->suppress_cutover_seq = g_mir.suppress_cutover_seq;
        MemoryBarrier();
        g_mir.write_seq = s + 1u;             // even: complete
        ctl->write_seq = g_mir.write_seq;
    }

    uint32_t BumpGeneration() {
        uint32_t g = g_mir.generation + 1u;
        if (g == 0u) g = 1u;                  // never 0 (a reset/uninitialized sentinel)
        return g;
    }

    // Reconcile the registry against the live ring snapshot. CALLER HOLDS g_retCS.
    // Diffs `live[0..n)` against g_ret: carries matched refs, AddRefs newcomers, Releases
    // drop-outs. Only AddRef/Release (non-blocking COM) run here -- never Stop -- so
    // holding g_retCS across this is safe for the render tick. Returns false if any live
    // buffer could NOT be retained (AddRef faulted, or the registry cap was hit): a drain
    // that could not retain a live voice is INCOMPLETE and must not be acknowledged.
      bool ReconcileLocked(void** live, uint32_t n, bool snapshotComplete) {
          // A partial/faulted ring scan cannot prove that an unmatched retained
          // buffer stopped being live. Preserve every existing ref and only add
          // newly observed buffers; otherwise the watchdog could lose its only
          // lifetime-safe handle to an unscanned playing voice. A later complete
          // scan performs the normal exact rebuild and releases true drop-outs.
          if (!AcAudio_MayReleaseRetainedDropouts(snapshotComplete ? 1 : 0)) {
              bool allRetained = true;
              for (uint32_t j = 0; j < n; ++j) {
                  void* b = live[j];
                  if (!b) continue;
                  bool present = false;
                  for (uint32_t i = 0; i < g_retCount; ++i)
                      if (g_ret[i] == b) { present = true; break; }
                  if (present) continue;
                  if (g_retCount >= RET_MAX) { allRetained = false; continue; }
                  bool ok = false;
                  __try { ComAddRef(b); g_ret[g_retCount++] = b; ok = true; }
                  __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
                  if (!ok) allRetained = false;
              }
              return allRetained;
          }
          bool     allRetained = true;
        void*    next[RET_MAX];
        uint32_t nextN = 0;
        bool     matched[RET_MAX] = { false };
        for (uint32_t j = 0; j < n; ++j) {
            void* b = live[j];
            if (!b) continue;
            bool dup = false;
            for (uint32_t k = 0; k < nextN; ++k) if (next[k] == b) { dup = true; break; }
            if (dup) continue;
            if (nextN >= RET_MAX) { allRetained = false; continue; } // cannot retain (cap)
            int found = -1;
            for (uint32_t i = 0; i < g_retCount; ++i) if (g_ret[i] == b) { found = (int)i; break; }
            if (found >= 0) { matched[found] = true; next[nextN++] = b; }  // carry existing ref
            else {
                bool ok = false;
                __try { ComAddRef(b); next[nextN++] = b; ok = true; }
                __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
                if (!ok) allRetained = false;               // a live voice we could not retain
            }
        }
        for (uint32_t i = 0; i < g_retCount; ++i)
            if (!matched[i] && g_ret[i]) { __try { ComRelease(g_ret[i]); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
        for (uint32_t i = 0; i < nextN; ++i) g_ret[i] = next[i];
        g_retCount = nextN;
        return allRetained;
    }

    // Copy the registry into out[] AND take a fresh extra AddRef on each, under g_retCS.
    // The extra ref keeps every pointer alive across the UNLOCKED Stop below even if a
    // concurrent reconcile Releases the registry's own ref. Returns the count copied.
    uint32_t SnapshotAndAddRefLocked(void** out, bool* complete) {
        if (complete) *complete = true;
        uint32_t k = 0;
        for (uint32_t i = 0; i < g_retCount; ++i) {
            if (!g_ret[i]) continue;
            __try { ComAddRef(g_ret[i]); out[k++] = g_ret[i]; }
            __except (EXCEPTION_EXECUTE_HANDLER) {
                if (complete) *complete = false; // skip; do NOT count -> no over-release
            }
        }
        return k;
    }

    // UNLOCKED. Stop + rewind each buffer, then Release the extra ref taken above.
    // Returns true iff EVERY Stop AND SetCurrentPosition(0) reported success. A nonzero
    // HRESULT (e.g. a lost buffer) means the voice may not be fully silenced/rewound, so
    // the drain is INCOMPLETE -- the ADR's "Stop and rewind" is both operations.
    bool StopAndReleaseUnlocked(void** bufs, uint32_t n) {
        bool allOk = true;
        for (uint32_t i = 0; i < n; ++i) {
            __try {
                long hrStop = ComStop(bufs[i]);
                long hrPos  = ComSetPos0(bufs[i]);   // rewind
                InterlockedIncrement(&g_stops);
                if (hrStop != 0 || hrPos != 0) allOk = false;
            } __except (EXCEPTION_EXECUTE_HANDLER) { allOk = false; }
            __try { ComRelease(bufs[i]); } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        return allOk;
    }

    // RENDER THREAD (present tick): reconcile the registry from the live ring. If `stop`,
    // also Stop/rewind the current voices and return whether the drain COMPLETED (the ring
    // scan was whole AND every Stop succeeded). The Stop runs UNLOCKED (finding: never hold
    // g_retCS across blocking COM). `stop=false` only maintains the registry (no completeness).
    bool RefreshRetainedFromRing(bool stop) {
        void* live[RET_MAX];
        bool  snapComplete = false;
        uint32_t n = AcBridge_SnapshotVoiceBuffers(live, RET_MAX, &snapComplete);
        void*    toStop[RET_MAX];
        uint32_t stopN = 0;
        bool snapshotRefsComplete = true;
        EnterCriticalSection(&g_retCS);
          bool allRetained = ReconcileLocked(live, n, snapComplete);
        if (stop) stopN = SnapshotAndAddRefLocked(toStop, &snapshotRefsComplete);
        LeaveCriticalSection(&g_retCS);
        if (!stop) return true;
        bool allOk = StopAndReleaseUnlocked(toStop, stopN);
        // A complete drain requires: the whole ring was scanned, every live voice was retained,
        // and every Stop+rewind succeeded. Anything less leaves the drain pending for a retry.
        return AcAudio_DrainEvidenceComplete(
            snapComplete ? 1 : 0,
            allRetained ? 1 : 0,
            snapshotRefsComplete ? 1 : 0,
            allOk ? 1 : 0) != 0;
    }

    DWORD WINAPI WatchdogProc(void* param) {
        AcBridgeShared* shared = reinterpret_cast<AcBridgeShared*>(param);
        LONG prevSerial = AcBridge_GetPresentSerial();
        uint32_t stalledMs = 0;
        for (;;) {
            if (WaitForSingleObject(g_watchStopEvent, WATCH_INTERVAL_MS) == WAIT_OBJECT_0) break;
            LONG serial = AcBridge_GetPresentSerial();
            bool advancing = (serial != prevSerial);
            prevSerial = serial;

            uint32_t mg = 0, dm = 0;
            bool haveReq = ReadRequest(&shared->audio_request, &mg, &dm);

            // The stall TIMER must use the SAME actionable-pair predicate as the fault decision
            // (and TickAudio), or a same-generation REJECTED->REPLAY capability fallback
            // would never accumulate stall time and the threshold -- hence the correct final
            // revalidation -- would never be reached. Read the pair state + pending drain under lock.
            uint32_t lastGen, lastMode, pendGen, pendMode, curFlags;
            bool allowSameGeneration;
            EnterCriticalSection(&g_controlCS);
            lastGen  = g_lastReqGen;
            lastMode = g_lastReqMode;
            pendGen  = g_pendingDrainGen;
            pendMode = g_pendingDrainMode;
            curFlags = g_mir.flags;
            allowSameGeneration = AcAudio_SameGenerationFallbackAllowed(
                g_mir.acked_mode_gen,
                g_mir.acked_mode,
                g_mir.flags,
                g_lastReqGen,
                g_pendingDrainGen,
                g_requireNewerRequestAfterReset ? 1 : 0) != 0;
            LeaveCriticalSection(&g_controlCS);

            bool actionableReplay = haveReq && dm == AC_AUDIO_MODE_REPLAY &&
                !AcAudio_ModeRequestDeferredByPending(mg, dm, pendGen, pendMode) &&
                AcAudio_ModeRequestActionable(
                    mg, dm, lastGen, lastMode, allowSameGeneration ? 1 : 0) != 0;
            bool pendingReplay = actionableReplay ||
                (pendGen != 0 && pendMode == AC_AUDIO_MODE_REPLAY);
            if (pendingReplay && !advancing) stalledMs += WATCH_INTERVAL_MS;
            else                              stalledMs = 0;

            if (stalledMs >= STALL_THRESHOLD_MS && !(curFlags & AC_AUDIO_FAULT)) {
                // Stalled pending drain: the render thread is not running the tick, so the drain
                // can never complete. Before faulting, RE-SAMPLE the serial (close the tiny window
                // where the render resumed between the top-of-loop sample and here -- a resumed
                // render is not stalled), and REVALIDATE under the control lock against a request
                // read taken INSIDE the lock (not the earlier unlocked sample), so a generation the
                // render accepted/acked in the meantime is faulted correctly or not at all.
                bool faulted = false;
                LONG serialNow = AcBridge_GetPresentSerial();
                if (serialNow != prevSerial) { prevSerial = serialNow; stalledMs = 0; }
                else {
                    EnterCriticalSection(&g_controlCS);
                    uint32_t fmg = 0, fdm = 0;
                    bool fhave = ReadRequest(&shared->audio_request, &fmg, &fdm); // ReadRequest takes no bridge lock
                    // Match TickAudio's actionable-pair predicate so the watchdog neither false-faults a
                    // stale LOWER generation (frozen-before-tick case) nor misses a same-generation
                    // REJECTED->REPLAY fallback; OR a drain the render already started but froze mid-way
                    // (g_pendingDrainGen set). Both read under g_controlCS.
                    bool freshActionableReplay = fhave && fdm == AC_AUDIO_MODE_REPLAY &&
                        !AcAudio_ModeRequestDeferredByPending(
                            fmg, fdm, g_pendingDrainGen, g_pendingDrainMode) &&
                        AcAudio_ModeRequestActionable(
                            fmg, fdm, g_lastReqGen, g_lastReqMode,
                        AcAudio_SameGenerationFallbackAllowed(
                            g_mir.acked_mode_gen,
                            g_mir.acked_mode,
                            g_mir.flags,
                            g_lastReqGen,
                            g_pendingDrainGen,
                            g_requireNewerRequestAfterReset ? 1 : 0)) != 0;
                    // Also require the watchdog to still be RUNNING (checked under g_controlCS, the same
                    // lock StopAudioWatchdog clears it under): if teardown began stopping us after our
                    // timer fired but before this lock, we observe the cleared flag and exit WITHOUT
                    // publishing a spurious DRAIN_STALL (which a later rolled-back teardown would leave
                    // stuck). The stop event alone cannot cancel work already past the timed wait.
                    bool stillRunning = InterlockedCompareExchange(&g_watchdogRunning, 0, 0) != 0;
                    bool stillPending = (freshActionableReplay ||
                                        (g_pendingDrainGen != 0 &&
                                         g_pendingDrainMode == AC_AUDIO_MODE_REPLAY)) &&
                                        !(g_mir.flags & AC_AUDIO_FAULT) && stillRunning;
                    if (stillPending) {
                        AcAudioModePolicyState faultedState = {};
                        faultedState.flags = g_mir.flags;
                        faultedState.fault_code = g_mir.fault_code;
                        faultedState.suppress_cutover_seq = g_mir.suppress_cutover_seq;
                        faultedState.pending_drain_gen = g_pendingDrainGen;
                        faultedState.pending_drain_mode = g_pendingDrainMode;
                        faultedState.suppressed = AcBridge_AudioSuppressed() ? 1u : 0u;
                        faultedState = AcAudio_ApplyDrainStallFault(
                            faultedState,
                            *reinterpret_cast<volatile const uint32_t*>(&shared->sound_events.seq));
                        InterlockedExchange(&g_directEmissionAuthorized, 0);
                        InterlockedExchange(&g_suppressed, faultedState.suppressed ? 1 : 0);
                        g_mir.flags = faultedState.flags;
                        g_mir.fault_code = faultedState.fault_code;
                        g_mir.suppress_cutover_seq = faultedState.suppress_cutover_seq;
                        g_pendingDrainGen = faultedState.pending_drain_gen;
                        g_pendingDrainMode = faultedState.pending_drain_mode;
                        PublishControlLocked(&shared->audio_control);
                        faulted = true;
                    }
                    LeaveCriticalSection(&g_controlCS);
                if (faulted) {
                    // Silence via the retained COM refs ONLY (never the live ring), UNLOCKED.
                    void*    toStop[RET_MAX];
                    uint32_t stopN;
                    EnterCriticalSection(&g_retCS);
                      stopN = SnapshotAndAddRefLocked(toStop, nullptr);
                    LeaveCriticalSection(&g_retCS);
                    StopAndReleaseUnlocked(toStop, stopN);
                    InterlockedIncrement(&g_watchdogFaults);
                }
                stalledMs = 0; // FAULT is sticky within the generation; a new gen re-arms detection
                } // end else (serial did not advance)
            }
        }
        // Worker exiting -> readiness gate fails closed. Under g_controlCS to serialize with
        // TickAudio's locked read-then-ack (same discipline as StopAudioWatchdog). By here Stop has
        // already cleared it under the lock, so this is a consistent redundant clear.
        EnterCriticalSection(&g_controlCS);
        InterlockedExchange(&g_watchdogRunning, 0);
        LeaveCriticalSection(&g_controlCS);
        return 0;
    }
}

// ---------------------------------------------------------------------------

void AcBridge_ResetAudioControl(AcAudioControl* ctl, const AcAudioRequest* req, uint32_t epoch) {
    if (!ctl) return;
    EnsureLocksInit();
    EnterCriticalSection(&g_controlCS);
    // Continue write_seq strictly past whatever survived a DLL reload so a reader that
    // spans the reload sees a changed seq (belt-and-braces alongside the epoch change).
    uint32_t survivingSeq = *reinterpret_cast<volatile uint32_t*>(&ctl->write_seq);
    g_mir.write_seq     = (survivingSeq + 2u) & ~1u; // next even, strictly greater
    g_mir.epoch         = epoch ? epoch : 1u;
    g_mir.generation    = 1u;               // first generation of this install
    g_mir.flags         = 0;                // FAULT cleared; readiness withheld until the tick sets it
    g_mir.fault_code    = AC_AUDIO_FAULT_NONE;
      g_mir.suppress_cutover_seq = 0;         // no REPLAY armed on a fresh install
      g_pendingDrainGen   = 0;
      g_pendingDrainMode  = AC_AUDIO_MODE_REJECTED;
    // Consume any pre-reload request: ack its mode_gen REJECTED and set the high-water mark so
    // a stale generation can never satisfy a fresh REPLAY -- UE must issue a strictly newer
    // mode_gen. mode_gen 0 means "no request", which is left un-acked (nothing to reject).
      uint32_t staleGen = 0, staleMode = 0;
      bool staleResolved = !req || ReadRequest(req, &staleGen, &staleMode);
      g_resetRequestUnresolved = AcAudio_ResetRequestUnresolved(
          req ? 1 : 0,
          staleResolved ? 1 : 0) != 0;
      g_requireNewerRequestAfterReset = !staleResolved || staleGen != 0;
    if (staleGen != 0) { g_mir.acked_mode_gen = staleGen; g_mir.acked_mode = AC_AUDIO_MODE_REJECTED; }
    else               { g_mir.acked_mode_gen = 0;        g_mir.acked_mode = 0; }
    // Record the pre-reload request as the last handled PAIR, so the SAME (gen, mode) is treated
    // as already-consumed (ignored, already acked REJECTED) -- UE must issue a new gen or a mode
      // change only after a strictly newer request re-engages this install. This enforces
      // the ADR's "recovery requires a new generation" reload boundary.
    g_lastReqGen  = staleGen;
    g_lastReqMode = (staleGen != 0) ? staleMode : 0xFFFFFFFEu;
      InterlockedExchange(&g_suppressed, 0);   // start audible; REPLAY re-armed on request
      InterlockedExchange(&g_directEmissionAuthorized, 1); // explicit bootstrap emission token
    InterlockedExchange(&g_installAttempted, 0); // re-enter the install window for this install
    PublishControlLocked(ctl);
    LeaveCriticalSection(&g_controlCS);
}

void AcBridge_AudioMarkInstallAttempted() {
    // Called once from AcBridge_InstallPresentHook AFTER AcBridge_InstallSoundContextHooks.
    // Ends the install window: from now on hooks-not-installed means install FAILED -> the tick
    // publishes FAULT(install) (fail-closed at the audio subsystem level).
    InterlockedExchange(&g_installAttempted, 1);
}

bool AcBridge_AudioSuppressed() {
    return InterlockedCompareExchange(&g_suppressed, 0, 0) != 0;
}

bool AcBridge_AudioDirectEmissionAuthorized() {
    return InterlockedCompareExchange(&g_directEmissionAuthorized, 0, 0) != 0;
}

void AcBridge_AudioEgressViolation() {
    if (!g_locksInit) return;

    // Fail closed before waiting for the control lock. A concurrent TickAudio
    // publication either observes the already-latched sentinel or is followed by
    // the corrective publication below.
    InterlockedExchange(&g_directEmissionAuthorized, 0);
    InterlockedExchange(&g_suppressed, 1);
    AcBridgeShared* shared = reinterpret_cast<AcBridgeShared*>(
        InterlockedCompareExchangePointer(&g_audioShared, nullptr, nullptr));
    if (!shared) return;

    EnterCriticalSection(&g_controlCS);
    AcAudioModePolicyState result = {};
    result.flags = g_mir.flags;
    result.fault_code = g_mir.fault_code;
    result.suppress_cutover_seq = g_mir.suppress_cutover_seq;
    result.pending_drain_gen = g_pendingDrainGen;
    result.pending_drain_mode = g_pendingDrainMode;
    result.acked_mode_gen = g_mir.acked_mode_gen;
    result.acked_mode = g_mir.acked_mode;
    result.suppressed = 1u;
    result = AcAudio_ApplyEgressViolation(
        result,
        *reinterpret_cast<volatile const uint32_t*>(&shared->sound_events.seq));
    g_mir.flags = result.flags;
    g_mir.fault_code = result.fault_code;
    g_mir.suppress_cutover_seq = result.suppress_cutover_seq;
    g_mir.acked_mode_gen = result.acked_mode_gen;
    g_mir.acked_mode = result.acked_mode;
    g_pendingDrainGen = result.pending_drain_gen;
    g_pendingDrainMode = result.pending_drain_mode;
    PublishControlLocked(&shared->audio_control);
    LeaveCriticalSection(&g_controlCS);
    if (result.rejected) InterlockedIncrement(&g_rejects);
}

void AcBridge_AudioNoteAudibleBuffer(void* directSoundBuffer) {
    // RENDER THREAD, dispatch hot path: capture an audibly-played buffer into the registry
    // at the moment it plays, so a voice that starts between two ticks is covered by the
    // watchdog fallback before a stall. NON-BLOCKING: a TryEnter that fails (the watchdog is
    // mid-Stop) simply skips -- the per-tick reconcile picks the buffer up from the ring.
    if (!directSoundBuffer || !g_locksInit) return;
    if (!TryEnterCriticalSection(&g_retCS)) return;
    __try {
        bool present = false;
        for (uint32_t i = 0; i < g_retCount; ++i) if (g_ret[i] == directSoundBuffer) { present = true; break; }
        if (!present) {
            if (g_retCount < RET_MAX) {
                __try { ComAddRef(directSoundBuffer); g_ret[g_retCount++] = directSoundBuffer; }
                __except (EXCEPTION_EXECUTE_HANDLER) {}
            } else {
                InterlockedIncrement(&g_noteDropped); // registry full (see RET_MAX note) -- diagnostic
            }
        }
    } __finally { LeaveCriticalSection(&g_retCS); }
}

void AcBridge_TickAudio(AcBridgeShared* shared, bool hooksInstalled) {
    if (!shared || !g_locksInit) return;
    InterlockedExchangePointer(&g_audioShared, shared);
    AcAudioControl* ctl = &shared->audio_control;
    const AcAudioRequest* req = &shared->audio_request;
    // NOTE: the render tick NEVER starts/stops the watchdog -- that is lifecycle-thread-only
    // (install / rollback / teardown). A render-thread self-heal could, while blocked on the
    // lifecycle lock during a teardown join, start a NEW worker after teardown declared the old
    // one stopped, then teardown would unmap shmem under it (a UAF). Instead REPLAY readiness is
    // gated on g_watchdogRunning below (fail-closed), and rollback restarts the watchdog.

    // 1. Not installed. Distinguish the harmless install WINDOW (hooks not created yet -- early
    // ticks before AcBridge_InstallSoundContextHooks runs) from a genuine install FAILURE (the
    // attempt ran and did not take). Only the latter is fail-closed FAULT(install); the window
    // just withholds readiness and publishes nothing.
      if (!hooksInstalled) {
          if (!InterlockedCompareExchange(&g_installAttempted, 0, 0)) return; // still the install window
          EnterCriticalSection(&g_controlCS);
          InterlockedExchange(&g_directEmissionAuthorized, 0);
          InterlockedExchange(&g_suppressed, 0);
          if (!(g_mir.flags & AC_AUDIO_FAULT) || g_mir.fault_code != AC_AUDIO_FAULT_INSTALL) {
                g_mir.flags = (g_mir.flags & ~(uint32_t)(AC_AUDIO_HOOKS_INSTALLED | AC_AUDIO_SUPPRESSED |
                              AC_AUDIO_RING_DRAINED | AC_AUDIO_GATES_NEUTRAL | AC_AUDIO_EGRESS_CLEAN |
                              AC_AUDIO_EMITTING))
                          | AC_AUDIO_FAULT;
            g_mir.fault_code = AC_AUDIO_FAULT_INSTALL;
            g_mir.suppress_cutover_seq = 0; // SUPPRESSED cleared -> no valid cutover
            PublishControlLocked(ctl);
        }
        LeaveCriticalSection(&g_controlCS);
        return;
    }

    // 2. Service a new request. Actionable iff mode_gen is serial-number NEWER than the last
      // handled (including uint32 wrap), OR the SAME mode_gen with a DIFFERENT mode only
      // after a non-sticky REJECTED ack (the ADR's capability-fallback case). FAULT and
      // reload recovery always require a newer generation. A stale generation is ignored;
      // a duplicate (same gen+mode) is idempotent.
      uint32_t modeGen = 0, desiredMode = 0;
      bool haveRequest = ReadRequest(req, &modeGen, &desiredMode);
      bool requestDeferredByPending = false;
      if (haveRequest) {
          EnterCriticalSection(&g_controlCS);
          requestDeferredByPending = AcAudio_ModeRequestDeferredByPending(
              modeGen, desiredMode, g_pendingDrainGen, g_pendingDrainMode) != 0;
          LeaveCriticalSection(&g_controlCS);
      }
      if (haveRequest && !requestDeferredByPending) {
          EnterCriticalSection(&g_controlCS);
          if (g_resetRequestUnresolved) {
              // Reset could not coherently consume the surviving request because its
              // seqlock stayed odd. Reject the first pair that becomes readable rather
              // than treating an unknown pre-reload generation as fresh. A nonzero pair
              // establishes the high-water mark; recovery must publish a newer one.
              g_resetRequestUnresolved = false;
              g_lastReqGen = modeGen;
              g_lastReqMode = modeGen != 0u ? desiredMode : 0xFFFFFFFEu;
              g_requireNewerRequestAfterReset = modeGen != 0u;
              if (modeGen != 0u) {
                  g_mir.acked_mode_gen = modeGen;
                  g_mir.acked_mode = AC_AUDIO_MODE_REJECTED;
                  PublishControlLocked(ctl);
                  InterlockedIncrement(&g_rejects);
              }
              LeaveCriticalSection(&g_controlCS);
              return;
          }
            bool allowSameGeneration = AcAudio_SameGenerationFallbackAllowed(
                g_mir.acked_mode_gen,
                g_mir.acked_mode,
                g_mir.flags,
                g_lastReqGen,
                g_pendingDrainGen,
                g_requireNewerRequestAfterReset ? 1 : 0) != 0;
          bool actionable = AcAudio_ModeRequestActionable(
              modeGen,
              desiredMode,
              g_lastReqGen,
              g_lastReqMode,
              allowSameGeneration ? 1 : 0) != 0;
          if (actionable) {
                bool sameGenerationFallback = AcAudio_SameGenerationFallbackAccepted(
                    modeGen,
                    desiredMode,
                    g_lastReqGen,
                    g_lastReqMode,
                    allowSameGeneration ? 1 : 0) != 0;
              if (AcAudio_ModeGenIsNewer(modeGen, g_lastReqGen))
                  g_requireNewerRequestAfterReset = false;
              g_lastReqGen  = modeGen;
              g_lastReqMode = desiredMode;
              if (sameGenerationFallback) {
                  // Consume the REJECTED escape hatch exactly once. Clearing the old
                  // ack prevents another same-generation mode flip while this known
                  // transaction is pending; completion publishes the real ack.
                  g_mir.acked_mode_gen = 0u;
                  g_mir.acked_mode = 0u;
              }
                AcAudioModePolicyState policy = {};
                policy.flags = g_mir.flags;
                policy.fault_code = g_mir.fault_code;
                policy.suppress_cutover_seq = g_mir.suppress_cutover_seq;
              policy.pending_drain_gen = g_pendingDrainGen;
              policy.pending_drain_mode = g_pendingDrainMode;
                policy.acked_mode_gen = g_mir.acked_mode_gen;
                policy.acked_mode = g_mir.acked_mode;
                policy.suppressed = AcBridge_AudioSuppressed() ? 1u : 0u;
                policy = AcAudio_ApplyModeRequest(
                    policy,
                    desiredMode,
                    modeGen,
                    *reinterpret_cast<volatile const uint32_t*>(&shared->sound_events.seq));
              if (desiredMode == AC_AUDIO_MODE_REPLAY ||
                  desiredMode == AC_AUDIO_MODE_EMITTING) {
                  // Both known transitions arm suppression before draining retained voices.
                  // REPLAY captures its OFF->ON cutover; EMITTING keeps the boundary closed
                  // until the drain completes and then opens direct playback with its ack.
                    //
                    // The cutover (audible/silent boundary) is captured ONLY on the OFF->ON
                    // transition -- the first arm after the client was emitting. An active-REPLAY
                    // re-drain (SUPPRESSED already set, e.g. FAULT recovery) PRESERVES the original
                    // cutover: suppression never lifted, so the boundary is unchanged; recapturing a
                    // higher seq would wrongly claim the client voiced events it actually suppressed.
                  g_pendingDrainGen = policy.pending_drain_gen;
                  g_pendingDrainMode = policy.pending_drain_mode;
                    if (policy.bump_generation) g_mir.generation = BumpGeneration();
                    g_mir.flags = policy.flags;
                    g_mir.fault_code = policy.fault_code;
                    g_mir.suppress_cutover_seq = policy.suppress_cutover_seq;
                  // Mute BEFORE publishing SUPPRESSED+cutover, so a reader that observes the arm
                    // snapshot is guaranteed the client is already silenced. Same render thread as the
                    // dispatch, so this ordering is a plain store-then-publish; the InterlockedExchange
                    // is a full barrier.
                  InterlockedExchange(&g_directEmissionAuthorized, 0);
                  InterlockedExchange(&g_suppressed, policy.suppressed ? 1 : 0);
                    PublishControlLocked(ctl);
                } else {
                    // Unknown mode: non-sticky capability rejection. Preserve the established
                    // audible state, but cancel a superseded pending drain.
                  g_pendingDrainGen = policy.pending_drain_gen;
                  g_pendingDrainMode = policy.pending_drain_mode;
                    g_mir.acked_mode_gen = policy.acked_mode_gen;
                    g_mir.acked_mode = policy.acked_mode;
                    PublishControlLocked(ctl);
                    InterlockedIncrement(&g_rejects);
                }
            }
        LeaveCriticalSection(&g_controlCS);
    }

    // 3. Drain: both known modes require a VERIFIED-COMPLETE Stop/rewind before ack.
    // REPLAY additionally requires a live stall watchdog. Otherwise leave the request
    // pending and retry next tick; suppression is armed, so no new audible voice arrives.
    uint32_t pend, pendMode;
    EnterCriticalSection(&g_controlCS);
    pend = g_pendingDrainGen;
    pendMode = g_pendingDrainMode;
    LeaveCriticalSection(&g_controlCS);
    if (pend != 0) {
        // The drain (Stop/rewind) runs regardless -- silencing voices is always good. Only the
        // RING_DRAINED ACK is gated on a live watchdog, and that gate is re-read UNDER the control
        // lock right before publishing (a stale local could otherwise certify after the watchdog
        // exited). No live watchdog -> no certified REPLAY (a later stall could not be detected).
        bool complete = RefreshRetainedFromRing(true);
        if (complete) {
              EnterCriticalSection(&g_controlCS);
              bool watchdogLive = InterlockedCompareExchange(&g_watchdogRunning, 0, 0) != 0;
                bool modeReady = pendMode == AC_AUDIO_MODE_EMITTING || watchdogLive;
                if (g_pendingDrainGen == pend && g_pendingDrainMode == pendMode &&
                    modeReady && !(g_mir.flags & AC_AUDIO_FAULT)) {
                    AcAudioModePolicyState result = {};
                    result.flags = g_mir.flags;
                    result.suppress_cutover_seq = g_mir.suppress_cutover_seq;
                    result.pending_drain_gen = g_pendingDrainGen;
                    result.pending_drain_mode = g_pendingDrainMode;
                    result.acked_mode_gen = g_mir.acked_mode_gen;
                    result.acked_mode = g_mir.acked_mode;
                    result.suppressed = AcBridge_AudioSuppressed() ? 1u : 0u;
                    AcEgressDiag drainEgress = {};
                    AcBridge_LockEgressDiag(&drainEgress);
                    bool drainEgressClean =
                        drainEgress.hooked != 0 && drainEgress.latched == 0;
                    if (pendMode == AC_AUDIO_MODE_EMITTING && !drainEgressClean) {
                        // Never open direct emission against a dirty or absent sentinel.
                        // Restore certified REPLAY suppression and reject this transaction;
                        // UE observes REJECTED and advances to a newer REPLAY request.
                        result = AcAudio_RejectEmissionForDirtyEgress(result, pend);
                        InterlockedExchange(&g_directEmissionAuthorized, 0);
                        InterlockedExchange(&g_suppressed, 1);
                    } else {
                        result = AcAudio_CompleteModeDrain(result, pendMode, pend);
                        // Apply the suppression boundary before publishing the matching ack
                        // so readers cannot observe a false mode or stale egress certification.
                        if (pendMode == AC_AUDIO_MODE_EMITTING) {
                            // Egress is locked and clean. Open the audible dispatch boundary
                            // first, then grant the direct token.
                            InterlockedExchange(&g_suppressed, 0);
                            InterlockedExchange(&g_directEmissionAuthorized, 1);
                        } else {
                            // Revoke authorization before affirming REPLAY suppression so a
                            // foreign-thread COM Play cannot observe an authorized window.
                            InterlockedExchange(&g_directEmissionAuthorized, 0);
                            InterlockedExchange(&g_suppressed, 1);
                        }
                        if (drainEgressClean)
                            result.flags |= AC_AUDIO_EGRESS_CLEAN;
                        else
                            result.flags &= ~(uint32_t)AC_AUDIO_EGRESS_CLEAN;
                    }
                    g_mir.flags = result.flags;
                    g_mir.fault_code = result.fault_code;
                    g_mir.suppress_cutover_seq = result.suppress_cutover_seq;
                    g_mir.acked_mode_gen = result.acked_mode_gen;
                    g_mir.acked_mode = result.acked_mode;
                    g_pendingDrainGen = result.pending_drain_gen;
                    g_pendingDrainMode = result.pending_drain_mode;
                    PublishControlLocked(ctl);
                    AcBridge_UnlockEgressDiag();
                    if (result.rejected)
                        InterlockedIncrement(&g_rejects);
                    else
                        InterlockedIncrement(&g_drains);
                }
              LeaveCriticalSection(&g_controlCS);
        }
    } else {
        RefreshRetainedFromRing(false);
    }

    // 4. Refresh the volatile readiness bits (HOOKS_INSTALLED|GATES_NEUTRAL always; EGRESS_CLEAN
    // only once the sentinel is RESIDENT and not latched). Republish only on change.
    EnterCriticalSection(&g_controlCS);
    AcEgressDiag ed = {};
    AcBridge_LockEgressDiag(&ed);
    bool egressClean = (ed.hooked != 0) && (ed.latched == 0);
    uint32_t f = g_mir.flags | AC_AUDIO_HOOKS_INSTALLED | AC_AUDIO_GATES_NEUTRAL;
    bool publish = false;
    if (ed.latched != 0) {
        // A sentinel latch is sticky for this install. Keep every published mode
        // fail-closed and REJECTED, including a REPLAY drain that completed after
        // the original detour callback. UE then keeps its replay owner but cannot
        // mistake the quarantined bridge for fresh entry readiness.
        AcAudioModePolicyState result = {};
        result.flags = f;
        result.fault_code = g_mir.fault_code;
        result.suppress_cutover_seq = g_mir.suppress_cutover_seq;
        result.pending_drain_gen = g_pendingDrainGen;
        result.pending_drain_mode = g_pendingDrainMode;
        result.acked_mode_gen = g_mir.acked_mode_gen;
        result.acked_mode = g_mir.acked_mode;
        result.suppressed = AcBridge_AudioSuppressed() ? 1u : 0u;
        result = AcAudio_ApplyEgressViolation(
            result,
            *reinterpret_cast<volatile const uint32_t*>(&shared->sound_events.seq));
        InterlockedExchange(&g_directEmissionAuthorized, 0);
        InterlockedExchange(&g_suppressed, 1);
        publish = result.flags != g_mir.flags ||
            result.suppress_cutover_seq != g_mir.suppress_cutover_seq ||
            result.acked_mode_gen != g_mir.acked_mode_gen ||
            result.acked_mode != g_mir.acked_mode ||
            result.pending_drain_gen != g_pendingDrainGen ||
            result.pending_drain_mode != g_pendingDrainMode;
        g_mir.flags = result.flags;
        g_mir.fault_code = result.fault_code;
        g_mir.suppress_cutover_seq = result.suppress_cutover_seq;
        g_mir.acked_mode_gen = result.acked_mode_gen;
        g_mir.acked_mode = result.acked_mode;
        g_pendingDrainGen = result.pending_drain_gen;
        g_pendingDrainMode = result.pending_drain_mode;
        if (result.rejected) InterlockedIncrement(&g_rejects);
    } else {
        if (egressClean) f |= AC_AUDIO_EGRESS_CLEAN;
        else f &= ~(uint32_t)AC_AUDIO_EGRESS_CLEAN;
        publish = f != g_mir.flags;
        g_mir.flags = f;
    }
    if (publish) PublishControlLocked(ctl);
    AcBridge_UnlockEgressDiag();
    LeaveCriticalSection(&g_controlCS);
}

bool AcBridge_StartAudioWatchdog(AcBridgeShared* shared) {
    // LIFECYCLE THREAD ONLY (install / rollback). Never called from the render tick. g_watchLifeCS
    // serializes it against StopAudioWatchdog (belt-and-braces; the watchdog thread never takes it,
    // so no join deadlock, and the render thread never touches it, so it cannot block EndScene).
    EnsureLocksInit();
    EnterCriticalSection(&g_watchLifeCS);
    bool ok;
    if (g_watchThread) {
        // A handle survives from a prior StopAudioWatchdog whose bounded join TIMED OUT (rollback
        // path). The stop event is already signaled, so the worker is exiting -- join it (bounded)
        // and reap before restarting, so stall protection is not permanently lost. If it is still
        // alive after that (should not happen), leave it and report failure rather than leak a 2nd.
        if (g_watchStopEvent) SetEvent(g_watchStopEvent);
        if (WaitForSingleObject(g_watchThread, WATCH_JOIN_MS) != WAIT_OBJECT_0) {
            LeaveCriticalSection(&g_watchLifeCS);
            return false;
        }
        CloseHandle(g_watchThread); g_watchThread = nullptr;
        if (g_watchStopEvent) { CloseHandle(g_watchStopEvent); g_watchStopEvent = nullptr; }
    }
    if (!g_watchStopEvent) g_watchStopEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr); // manual-reset
    if (!g_watchStopEvent) { LeaveCriticalSection(&g_watchLifeCS); return false; }
    ResetEvent(g_watchStopEvent);
    g_watchThread = CreateThread(nullptr, 0, WatchdogProc, shared, 0, nullptr);
    ok = (g_watchThread != nullptr);
    // Set running ONLY AFTER the worker exists -- never before CreateThread, so a CreateThread
    // failure can never leave a window where a tick reads "running" with no worker (fail-closed).
    if (ok) InterlockedExchange(&g_watchdogRunning, 1);
    LeaveCriticalSection(&g_watchLifeCS);
    return ok;
}

bool AcBridge_StopAudioWatchdog() {
    if (!g_locksInit) return true;
    // g_watchLifeCS (NOT g_controlCS/g_retCS, which the watchdog takes) is safe to hold across
    // the join: the watchdog thread never waits on it, so there is no join deadlock.
    EnterCriticalSection(&g_watchLifeCS);
    // Clear running UNDER g_controlCS so it serializes with TickAudio's locked read-then-ack: once
    // we begin stopping, a concurrent in-flight tick cannot read "running" and then certify REPLAY.
    // Released before the join (never held across it). Lock order g_watchLifeCS -> g_controlCS is
    // unique to this function (Start takes only g_watchLifeCS; TickAudio/the watchdog take only
    // g_controlCS), so there is no ordering deadlock.
    EnterCriticalSection(&g_controlCS);
    InterlockedExchange(&g_watchdogRunning, 0);
    LeaveCriticalSection(&g_controlCS);
    if (!g_watchThread) {
        if (g_watchStopEvent) { CloseHandle(g_watchStopEvent); g_watchStopEvent = nullptr; }
        LeaveCriticalSection(&g_watchLifeCS);
        return true;
    }
    if (g_watchStopEvent) SetEvent(g_watchStopEvent);
    if (WaitForSingleObject(g_watchThread, WATCH_JOIN_MS) != WAIT_OBJECT_0) {
        // The watchdog did not exit in time. It may still read `shared` / the registry, so DO
        // NOT close the handle or free anything -- report failure so teardown REFUSES (leak
        // over crash). The stop event stays set; a later teardown re-attempts the join.
        LeaveCriticalSection(&g_watchLifeCS);
        return false;
    }
    CloseHandle(g_watchThread);
    g_watchThread = nullptr;
    if (g_watchStopEvent) { CloseHandle(g_watchStopEvent); g_watchStopEvent = nullptr; }
    LeaveCriticalSection(&g_watchLifeCS);
    return true;
}

void AcBridge_ReleaseRetainedVoices() {
      InterlockedExchange(&g_suppressed, 0);
      InterlockedExchange(&g_directEmissionAuthorized, 1);
    InterlockedExchangePointer(&g_audioShared, nullptr);
    if (!g_locksInit) return;
    EnterCriticalSection(&g_retCS);
    for (uint32_t i = 0; i < g_retCount; ++i) {
        if (g_ret[i]) { __try { ComRelease(g_ret[i]); } __except (EXCEPTION_EXECUTE_HANDLER) {} g_ret[i] = nullptr; }
    }
    g_retCount = 0;
    LeaveCriticalSection(&g_retCS);
}

void AcBridge_GetAudioControlDiag(AcAudioControlDiag* out) {
    if (!out) return;
    if (g_locksInit) EnterCriticalSection(&g_controlCS);
    out->suppressed     = AcBridge_AudioSuppressed() ? 1u : 0u;
    out->generation     = g_mir.generation;
    out->acked_mode_gen = g_mir.acked_mode_gen;
    out->acked_mode     = g_mir.acked_mode;
    out->flags          = g_mir.flags;
    out->fault_code     = g_mir.fault_code;
    out->suppress_cutover_seq = g_mir.suppress_cutover_seq;
    if (g_locksInit) LeaveCriticalSection(&g_controlCS);
      if (g_locksInit) EnterCriticalSection(&g_retCS);
      out->retained_voices = g_retCount;
      if (g_locksInit) LeaveCriticalSection(&g_retCS);
    out->drains          = (uint32_t)g_drains;
    out->stops           = (uint32_t)g_stops;
    out->rejects         = (uint32_t)g_rejects;
    out->watchdog_faults = (uint32_t)g_watchdogFaults;
}
