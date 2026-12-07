// sound_egress.h -- ADR 0025 P2 PR-E: the DirectSound egress sentinel.
//
// The client's ONLY audible egress on the SoundManager path is
// IDirectSoundBuffer::Play (vtable slot 12) on a single shared DSOUND.dll impl; every
// natural call returns to SoundBuf::Play (acclient+0x1539f5, re/offsets/sound.md
// secs 3 and 8). The sentinel classifies each COM Play by its return site and LATCHES a
// sticky-per-generation failure if any play escapes from an unenumerated route -- the
// evidence that suppression (PR-F) has exactly one route to close.
//
// Mechanism = a VTABLE SWAP, NOT a MinHook inline hook: the Play impl is in the shared
// system DLL DSOUND.dll, whose base moves with Windows updates (so the target must be
// resolved dynamically anyway) and where a MinHook inline hook wedges the bridge's own
// EndScene teardown drain. We overwrite the shared vtable's slot-12 pointer with our detour
// and restore it on teardown (one aligned pointer write each way; no DSOUND code patch, no
// MinHook Freeze). The target (&vtable[12] + its current value) is resolved DYNAMICALLY from
// the first live buffer the PR-D dispatch feeds here. Same render thread and the same
// single-mutator + in-flight-fence discipline as the sound hooks. PR-E latches + exposes
// diagnostics only; PR-F reads the control mode and publishes AcAudioControl.EGRESS_CLEAN.
#pragma once
#include <windows.h>
#include <stdint.h>

// PR-D dispatch feeds a live IDirectSoundBuffer* here on each admitted play. The first
// non-null buffer resolves vtable[12] as the sentinel target (set-once). AFTER that it is
// NOT a bare no-op: it still compares each later buffer's vtable to the resolved one and, on
// a DIFFERENT vtable (a second topology our single swap does not cover -- IDirectSoundBuffer8,
// another provider), latches it (see AcBridge_EgressLatched). Same render thread as the tick;
// only pointer reads, no cross-thread op.
void AcBridge_EgressNoteBuffer(void* directSoundBuffer);

// RENDER THREAD ONLY (present tick, every frame): swap our detour into the shared vtable
// slot once its target is resolved, then reconcile toward the desired state. The ONLY writer
// of the slot, so nothing races it. Cheap no-op before the target resolves or once
// converged. Safe during teardown.
void AcBridge_EgressTick();

// Eject/inject thread: set the desired state. Only sets a flag; the render tick performs
// the MH op on its next frame (no eject-thread MinHook op, hence no race). When nothing was
// created the terminal state is published directly so a WaitState never spins to timeout.
void AcBridge_EgressRequestDisable();
void AcBridge_EgressRequestEnable();

// Eject thread: poll the achieved state (an AcSoundHookState) until it equals `target` or
// timeout_ms elapses; returns the achieved state.
int AcBridge_EgressWaitState(int target, uint32_t timeout_ms);

// Eject thread: wait (bounded) until no egress detour is executing. The COM Play impl can in
// principle be called off the render thread (a foreign route), so acbridge.dll must not be
// unloaded while a detour is in flight. Returns true iff quiesced within timeout_ms.
bool AcBridge_EgressWaitQuiesced(uint32_t timeout_ms);

// Eject thread: finalize removal. With a vtable swap there is no trampoline to free -- the
// slot was already restored by the render-thread rendezvous; this is a best-effort restore
// and a no-op otherwise. Returns true.
bool AcBridge_EgressRemove();

// Bridge-internal diagnostics (NOT shared memory; PR-F publishes AcAudioControl.EGRESS_CLEAN).
struct AcEgressDiag {
    uint32_t target_set;  // 1 once vtable[12] was resolved from a live buffer
    uint32_t hooked;      // 1 while our detour is swapped into the vtable slot
    uint32_t total;       // COM Play calls seen through the sentinel
    uint32_t authorized;  // SoundBuf::Play return site while direct emission was enabled
    uint32_t foreign;     // returned from any other site (an unenumerated route)
    uint32_t mode_violation; // authorized site reached while direct emission was suppressed
    uint32_t latched;     // 1 once a foreign egress OR a second vtable latched (sticky per install)
    uint32_t in_flight;   // detours currently executing (teardown fence)
    uint32_t multi_vtable; // 1 if a later buffer used a DIFFERENT vtable our single swap misses
};
void AcBridge_GetEgressDiag(AcEgressDiag* out);

// Control-publication snapshot. LockEgressDiag fills `out` and holds the sentinel
// state lock so no foreign COM caller can latch between the snapshot and the caller's
// AcAudioControl publication. The caller MUST pair it with UnlockEgressDiag quickly;
// never hold it across COM, I/O, or another egress operation.
void AcBridge_LockEgressDiag(AcEgressDiag* out);
void AcBridge_UnlockEgressDiag();

// True iff the sentinel has EVER latched since install (sticky): a FOREIGN-route COM Play
// (returned from a site other than SoundBuf::Play) OR a second vtable topology our single
// swap does not cover. PR-F reads this to hold/clear AcAudioControl.EGRESS_CLEAN.
bool AcBridge_EgressLatched();

// Bounded live P5 certification probe. The sentinel stays resident in production; this
// lease measures only its added classification path (entry through diagnostic unlock,
// before the original COM Play) for at most 4096 real calls. Statistics are integer ns:
// selector 0=samples, 1=requested sample limit, 2=mean ns, 3=max ns. Passing zero disarms.
extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_SetAudioEgressCostProbe(DWORD sample_limit);
extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_GetAudioEgressCostProbeStat(DWORD selector);

// Read one resident-sentinel counter without exposing an ABI struct to the probe:
// 0=target_set, 1=hooked, 2=total, 3=authorized, 4=foreign,
// 5=mode_violation, 6=latched, 7=in_flight, 8=multi_vtable,
// 9=original Play target address (x86 certification only).
extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_GetAudioEgressStat(DWORD selector);
