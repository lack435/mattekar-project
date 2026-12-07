// sound_control.h -- ADR 0025 P2 PR-F: suppression + the drain handshake + readiness.
//
// PR-D made the dispatch hook PUBLISH-ONLY (always audible). PR-F flips it to
// SUPPRESSED when Unreal requests REPLAY mode, and closes the request/ack handshake
// the ADR 0022 mode transaction depends on:
//
//   * Suppression -- the dispatch (sound_hook.cpp) returns success WITHOUT calling
//     the original, so no admitted play reaches DirectSound. A lock-free,
//     render-thread-owned mode word gates it (AcBridge_AudioSuppressed).
//   * Drain -- engaging suppression does NOT silence the <=16 voices already in the
//     client's ring; they keep advancing their play cursors. So on a REPLAY request
//     the render thread arms suppression FIRST, then scans the ring and Stop/rewinds
//     every occupied voice, and only THEN acknowledges RING_DRAINED. Ordering matters:
//     arm before scan so no dispatch after the scan begins can start a new voice.
//   * Readiness -- AcAudioControl is a seqlocked, bridge-written block (single logical
//     writer, two internal writers -- the render tick and the stall watchdog --
//     serialized by a CRITICAL_SECTION). REPLAY readiness is
//     HOOKS_INSTALLED|SUPPRESSED|RING_DRAINED|GATES_NEUTRAL, published with the
//     generation/epoch pairing; EGRESS_CLEAN folds in the PR-E latch.
//   * Stall watchdog -- a stalled EndScene means the render thread never runs the
//     tick, so the drain never completes. A dedicated bridge thread samples the
//     present serial; on a stalled un-acked REPLAY request it publishes sticky FAULT
//     and silences the voices via the RETAINED-VOICE REGISTRY (never the live ring):
//     a bounded (<=16) set of AddRef'd IDirectSoundBuffer* the render thread mirrors
//     from the ring each tick, so the watchdog holds a lifetime-independent handle and
//     never dereferences a client SoundBuf/ring off the render thread.
//
// P5F adds EMITTING: the render thread first suppresses and drains any retained voices,
// then clears suppression and publishes the reduced
// HOOKS_INSTALLED|GATES_NEUTRAL|EMITTING readiness set for direct client playback.
#pragma once
#include <stdint.h>

struct AcAudioControl;   // ac_bridge_protocol.h
struct AcAudioRequest;   // ac_bridge_protocol.h
struct AcBridgeShared;   // ac_bridge_protocol.h

// --- Install-time reset (dllmain, before the render thread publishes) ---
// Re-baseline AcAudioControl for this install with the protocol's reset-first
// ordering (invalidate epoch, reset fields incl. sticky FAULT, publish new
// epoch/generation last). Consumes whatever AcAudioRequest.mode_gen survived a DLL
// reload by acking it REJECTED, so a stale pre-install request can never satisfy a
// fresh REPLAY -- Unreal must issue a strictly newer mode_gen. Also primes the
// bridge-internal control mirror the render tick + watchdog compute from.
void AcBridge_ResetAudioControl(AcAudioControl* ctl, const AcAudioRequest* req, uint32_t epoch);

// --- Hot path (render thread; the dispatch detour) ---
// Lock-free: true iff REPLAY suppression is engaged. sound_hook.cpp's HookedDispatch
// returns success (SoundBuf::Play's 1) WITHOUT calling the original when set. The
// render thread is the sole writer and the dispatch runs on that same thread, so this
// is a plain coherent read -- no lock, and it fails closed to "audible" only before
// REPLAY is ever armed (matching PR-D publish-only), never mid-transaction.
bool AcBridge_AudioSuppressed();

// True iff the explicit direct-emission token is set. Reset grants the legacy/bootstrap
// audible posture; a mode transition revokes it before suppression is armed; only a
// completed EMITTING drain grants it again. The DirectSound sentinel uses this token,
// not an inference from the suppression word, to classify the same COM return site.
bool AcBridge_AudioDirectEmissionAuthorized();

// Called by the resident DirectSound sentinel after it latches a foreign or
// mode-violating Play. Revokes direct emission and republishes the audio control
// state immediately so a stale EGRESS_CLEAN ack cannot be certified until the
// next EndScene tick.
void AcBridge_AudioEgressViolation();

// Hot path (render thread; the dispatch detour, ONLY for a buffer it is about to play
// audibly, i.e. not suppressed). Note the buffer into the retained-voice registry at the
// instant it plays, so a voice starting between two ticks is captured before a stall.
// NON-BLOCKING: a TryEnter that loses to the watchdog simply skips (the per-tick reconcile
// picks the buffer up from the ring). Never blocks the render thread.
void AcBridge_AudioNoteAudibleBuffer(void* directSoundBuffer);

// --- Render tick (present hook, throttled ~100 Hz) ---
// Service the request/ack handshake, refresh the retained-voice registry from the
// live ring, and republish AcAudioControl readiness (EGRESS_CLEAN tracks the PR-E
// latch). Render thread ONLY. Cheap + non-blocking (bounded CS holds, no I/O) so it
// is safe to run through the eject teardown EndScene drain. Publishes an audio FAULT
// if `hooksInstalled` is false (audio fail-closed at the subsystem level).
void AcBridge_TickAudio(AcBridgeShared* shared, bool hooksInstalled);

// --- Stall watchdog lifecycle (eject/inject thread) ---
// Call ONCE from AcBridge_InstallPresentHook, right after AcBridge_InstallSoundContextHooks,
// regardless of its result. Ends the install WINDOW: after this, hooks-not-installed is a
// genuine failure the tick publishes as FAULT(install) -- before it, early ticks stay quiet.
void AcBridge_AudioMarkInstallAttempted();

// Start the watchdog thread (idempotent). It samples AcBridge_GetPresentSerial()
// and, on a stalled un-acked REPLAY request, publishes FAULT + silences the retained voices.
// Returns true if the watchdog is running (already-alive, or newly started); false if
// CreateThread/event creation failed. Reaps an exited-but-unreaped worker before restarting, so
// a prior join-timeout does not permanently lose stall protection. Called only from the
// lifecycle install/rollback path; a transient creation failure safely withholds REPLAY
// readiness until that lifecycle path retries or the bridge is reloaded. The render tick must
// never start a worker because it can race teardown into a shared-memory UAF.
bool AcBridge_StartAudioWatchdog(AcBridgeShared* shared);
// Signal + JOIN the watchdog. MUST complete BEFORE the sound hooks are removed or the
// shared region is unmapped -- the watchdog reads both. Returns true iff the thread was
// joined (or was never running); returns FALSE if the bounded join timed out, in which
// case the caller MUST refuse teardown (the thread may still touch shared/registry --
// leak over crash). Idempotent; a later attempt re-joins.
bool AcBridge_StopAudioWatchdog();

// --- Retained-voice registry teardown (render thread / eject thread) ---
// Release every AddRef'd retained buffer and empty the registry. Call at teardown
// AFTER the watchdog has joined (so nothing reads the registry concurrently). Also
// disarms suppression so a refused/reloaded bridge starts audible.
void AcBridge_ReleaseRetainedVoices();

// Bridge-internal diagnostics for live verification (NOT shared memory).
struct AcAudioControlDiag {
    uint32_t suppressed;       // 1 iff REPLAY suppression engaged
    uint32_t generation;       // current bridge ownership generation
    uint32_t acked_mode_gen;   // last request generation acknowledged
    uint32_t acked_mode;       // AcAudioMode acked, or AC_AUDIO_MODE_REJECTED
    uint32_t flags;            // last published AcAudioControlFlags
    uint32_t fault_code;       // stall/fault code, 0 when clean
    uint32_t suppress_cutover_seq; // arm-time ring-seq boundary, 0 when no REPLAY is armed
    uint32_t retained_voices;  // current AddRef'd registry size (<=16)
    uint32_t drains;           // completed REPLAY ring drains
    uint32_t stops;            // IDirectSoundBuffer::Stop calls (drain + watchdog)
    uint32_t rejects;          // non-sticky capability/stale rejections
    uint32_t watchdog_faults;  // stall FAULTs raised by the watchdog
};
void AcBridge_GetAudioControlDiag(AcAudioControlDiag* out);
