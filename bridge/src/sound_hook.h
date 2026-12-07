// sound_hook.h -- ADR 0025 P2: capture the client's SoundManager play decisions.
//
// The client decides WHAT plays; Mattekar decides how it sounds. The bridge hooks
// the eight public SoundManager entries to push a per-thread capture context around
// each play, so the single dispatch hook (SoundBuf::Play, PR-D) can attribute an
// admitted play to its emitter/type/frame. See re/offsets/sound.md and
// docs/adr/0025-mattekar-audio-ownership.md.
//
// Scope of this file today (through PR-D): the eight context hooks + the per-thread
// context stack + the PR-D dispatch hook (SoundBuf::Play, the ninth managed hook) + the
// local capture ring + its drain into shared AcSoundEvents + the transactional
// (all-or-none) installer over all nine + an audio-in-flight teardown fence + the per-call
// gate FLIP (PR-C) + internal diagnostics. The entry hooks push a context, call the
// original, and pop on every exit path including the exceptional one; the dispatch hook
// reads that context and PUBLISHES an event but still calls the original (audible --
// suppression is PR-F). Later PRs build on this seam: the egress sentinel in PR-E;
// suppression + drain + the AcAudioControl readiness in PR-F.
#pragma once
#include <stdint.h>

struct AcSoundEvents; // ac_bridge_protocol.h (shared audio-event ring)

// The innermost live capture context for the current thread. The PR-D dispatch hook
// (same render thread) reads AcBridge_CurrentSoundContext() to attribute the play.
struct AcSoundContext {
    uint64_t frame_index;   // AcBridge_CurrentFrameIndex() at push
    uint32_t object_id;     // emitting CPhysicsObj id, or 0 (no emitter)
    uint32_t sound_type;    // retail SoundType for typed entries, else 0
    uint32_t correlation;   // monotonic id tying an event back to its entry
    uint32_t entry_flags;   // AcSoundEventFlags known at entry (FROM_CENTER/AMBIENT/
                            // INTERFACE/TYPED); the dispatch adds 3D/BACKSTOP/NESTED
    float    volume;        // caller volume where the entry carries one, else 0
    float    priority;      // caller priority where the entry carries one, else 0
                            // (NOT forwarded to the funnel -- see the ADR)
};

// Install / remove the nine managed SoundManager hooks (the eight context entries plus
// the PR-D dispatch, SoundBuf::Play) as a TRANSACTIONAL (all-or-none) set: if any of the
// nine fails to create or enable, none is left installed and Install returns false. The
// name keeps "ContextHooks" for compatibility, but the set now includes the dispatch.
// MinHook must ALREADY be initialized (the
// present hook owns MH_Initialize/Uninitialize), so call these between
// AcBridge_InstallPresentHook and AcBridge_RemovePresentHook.
//
// Audio is fail-closed at the SUBSYSTEM level: a false return withholds the audio
// readiness (PR-F publishes FAULT) but does NOT fail the whole bridge -- the world
// mirror, input, and the rest stay live.
bool AcBridge_InstallSoundContextHooks();

// Enable/disable uses a SINGLE-MUTATOR RECONCILE: only the render thread ever calls
// MH_Enable/DisableHook, from AcBridge_SoundHooksTick() (every EndScene tick), converging
// the hooks to a desired state the eject thread sets. Because the sound path is
// single-threaded on the render thread and the tick runs inside EndScene, the render
// thread is provably not in a sound detour when it disables -- quiescence proven,
// closing the pre-increment window a counter drain cannot. The eject thread NEVER calls
// MH_Enable/DisableHook (so there is no eject-vs-render MinHook race), and frees the
// trampolines only after the reconcile reports DISABLED and the EndScene drain proves
// the render thread has left EndScene.

// Achieved hook state, published by the render thread.
enum AcSoundHookState {
    AC_SOUND_HOOKS_ENABLED  = 0, // all nine live (capturing)
    AC_SOUND_HOOKS_DISABLED = 1, // all nine confirmed disabled (quiesced)
    AC_SOUND_HOOKS_FAILED   = 2, // a MH_* op failed; the render thread RETRIES each tick
};

// RENDER THREAD ONLY: call every EndScene tick from HookedEndScene. Reconciles the hooks
// toward the desired state (checked disable/enable, retrying on failure), and publishes
// the achieved state. Cheap no-op when already converged -- safe even during teardown.
void AcBridge_SoundHooksTick();

// Eject/inject thread: set the desired state. These only set a flag; the render thread
// performs the actual MH_* op on its next tick. RequestSoundEnable is how a refused eject
// restores capture (no eject-thread MinHook op, so no race with an in-progress disable).
void AcBridge_RequestSoundDisable();
void AcBridge_RequestSoundEnable();

// Eject/inject thread: poll until the achieved state equals `target` or timeout_ms
// elapses; returns the achieved AcSoundHookState (which the caller compares to target).
int AcBridge_WaitSoundState(int target, uint32_t timeout_ms);

// Eject thread: free the nine trampolines (eight entries + the dispatch). SAFE only once
// the reconcile reports DISABLED and the render thread has left EndScene (drain fence) --
// then no reconcile is in flight and no detour is active. No-op if nothing was created.
bool AcBridge_RemoveSoundContextHooks();

// True once the transactional install has succeeded and not been removed.
bool AcBridge_SoundContextHooksInstalled();

// ADR 0025 P2 PR-D: the dispatch hook (SoundBuf::Play) is installed as the ninth member
// of the managed set by AcBridge_InstallSoundContextHooks and captures each admitted play
// into a local ring. These drain/reset it into shared memory:
//
// Bridge install (dllmain): re-baseline the shared ring with the protocol's 3-step
// reset-first epoch ordering. `epoch` is the per-install bridge epoch (nonzero).
void AcBridge_ResetSoundEvents(AcSoundEvents* ring, uint32_t epoch);
// RENDER THREAD ONLY (present tick): drain captured events into the shared ring
// (store, MemoryBarrier, ++seq). Cheap no-op when nothing was captured.
void AcBridge_PublishSoundEvents(AcSoundEvents* ring);

// ADR 0025 P2 PR-F: snapshot the live voice ring's DirectSound buffers (up to `maxN`
// distinct non-null IDirectSoundBuffer* from the 16 SoundPlayingData slots) for the
// retained-voice registry. Sets *complete true iff all 16 slots were scanned without a
// fault (a partial scan is not a complete drain). RENDER THREAD ONLY (reads the client
// ring + SoundBuf structs, same thread as the funnel); SEH-guarded. Returns the count.
uint32_t AcBridge_SnapshotVoiceBuffers(void** out, uint32_t maxN, bool* complete);

// The innermost live capture context for the current thread, or nullptr if the
// context stack is empty (or overflowed). Same-thread read from the dispatch hook.
const AcSoundContext* AcBridge_CurrentSoundContext();

// Current per-thread context-stack depth (0 == no live entry). Depth > 1 is an
// unenumerated nesting the dispatch flags as AC_SOUND_NESTED.
uint32_t AcBridge_CurrentSoundContextDepth();

// Bridge-internal diagnostics for live verification (PR-B gate). NOT shared memory.
struct AcSoundHookDiag {
    uint32_t entry_hits[8]; // per public entry, in install order (see sound_hook.cpp)
    uint32_t total_entries; // sum of entry_hits
    uint32_t max_depth;     // deepest context nesting observed (expect 1)
    uint32_t nested_hits;   // pushes at depth > 0 (an unenumerated nesting)
    uint32_t overflow_hits; // pushes beyond the fixed stack depth (should be 0)
    uint32_t in_flight;     // detours currently executing (teardown fence)
    uint32_t last_tid;      // GetCurrentThreadId of the last entry
};
void AcBridge_GetSoundHookDiag(AcSoundHookDiag* out);
