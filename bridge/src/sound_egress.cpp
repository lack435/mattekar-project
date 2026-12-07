// sound_egress.cpp -- ADR 0025 P2 PR-E: the DirectSound egress sentinel.
//
// Intercepts IDirectSoundBuffer::Play (the single shared DSOUND.dll impl reached via
// vtable slot 12 / offset 0x30). It reads the caller's return address and classifies each
// COM Play: AUTHORIZED only if it returns to SoundBuf::Play's COM-call site
// (acclient+0x1539f5) while direct emission is enabled; the same site while suppressed is
// a MODE VIOLATION; any other site is FOREIGN. Both violation classes latch sticky failure.
// The detour always calls the original after classifying the actual egress.
//
// Mechanism -- VTABLE SWAP, NOT a MinHook inline hook. The Play impl lives in DSOUND.dll, a
// SHARED SYSTEM DLL. A MinHook inline hook there is doubly wrong: (1) its address moves with
// Windows updates (so it must be resolved dynamically anyway), and (2) MinHook's thread-
// suspension (Freeze) has to manage a hook on a system DLL, which was observed to wedge the
// bridge's own EndScene teardown drain (the render thread could not cleanly leave EndScene).
// A vtable swap avoids MinHook entirely: we overwrite the shared vtable's slot-12 pointer
// with our detour and restore it on teardown -- one aligned pointer write each way, no code
// patching of DSOUND, no Freeze. The vtable is shared across the SoundManager path's buffers
// (re/offsets/sound.md sec 8), so one swap covers them all.
//
// Dynamic resolution: the PR-D dispatch hands us a live IDirectSoundBuffer on each admitted
// play; we read &vtable[12] and its current value from the FIRST one (set-once).
//
// Lifecycle: mirrors sound_hook.cpp's single-mutator reconcile. ONLY the render thread
// (AcBridge_EgressTick, every EndScene) swaps/unswaps the slot; the eject thread only sets
// the desired flag, polls, and waits the in-flight fence. Because the swap/unswap runs on
// the render thread inside EndScene, the render thread is provably not in the detour at that
// instant (single sound/render thread), so the restore cannot strand a render-thread call in
// freed code. The detour keeps a g_inFlight fence because the COM impl could in principle be
// entered off the render thread, so acbridge.dll is not unloaded until the fence drains.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <intrin.h>
#include "sound_egress.h"
#include "sound_hook.h"   // AcSoundHookState
#include "sound_control.h" // AcBridge_AudioDirectEmissionAuthorized
#include "audio_mode_policy.h"

#pragma intrinsic(_ReturnAddress)

namespace {
    // IDirectSoundBuffer::Play is __stdcall with `this` as the first stack arg (the
    // client's DSPlayFn call in SoundBuf::Play). Slot 12 == vtable off 0x30.
    const uint32_t DS_PLAY_VTBL_OFF   = 0x30;
    const uint32_t AUTHORIZED_RET_RVA = 0x1539f5; // SoundBuf::Play's `call [edx+0x30]` return site

    typedef long(__stdcall* DsPlayFn)(void* self, unsigned int r1, unsigned int r2, unsigned int flags);

    void**    g_slot   = nullptr;    // &vtable[12] -- the slot we swap (set once via NoteBuffer)
    void*     g_vtable = nullptr;    // the vtable we resolved (for second-topology detection)
    DsPlayFn  g_origPlay = nullptr;  // the original slot value, saved for restore + to call through
    bool      g_swapped = false;     // our detour is currently in the slot
    uintptr_t g_authorizedRet = 0;   // acclient_base + AUTHORIZED_RET_RVA (resolved on the render thread)

    // Single-mutator reconcile state (same model + states as the sound hooks). The render
    // thread converges the slot toward the desired state; the eject thread only sets desired.
    volatile LONG g_desiredDisabled = 0;                    // 0 = want swapped-in, 1 = want restored
    volatile LONG g_actualState = AC_SOUND_HOOKS_DISABLED;  // AcSoundHookState (DISABLED == restored)

    // Diagnostics (bridge-internal; read via AcBridge_GetEgressDiag; PR-F publishes
    // AcAudioControl.EGRESS_CLEAN). NOTE: this state is deliberately NOT emitted via
    // OutputDebugString from AcBridge_EgressTick -- that tick runs inside HookedEndScene on
    // EVERY frame, including through the eject teardown's EndScene drain, and an
    // OutputDebugString there stalls the render thread in HookedEndScene so g_presentInFlight
    // never drains and the unload is refused. Keep the EndScene hot path free of blocking I/O.
      volatile LONG g_total = 0, g_authorized = 0, g_foreign = 0, g_modeViolation = 0;
      volatile LONG g_latched = 0, g_inFlight = 0;
      SRWLOCK g_diagLock = SRWLOCK_INIT; // serializes latch changes with control publication
    // A second, DIFFERENT vtable/topology was seen on a later buffer (IDirectSoundBuffer8, a
    // second provider, ...). Our single swap does not cover it -- latch so it is never a
    // silent miss. Also folds into g_latched. Full route enumeration (PlayEx / primary /
    // provider variants) is a formally-open P0 item; PR-F must NOT assert EGRESS_CLEAN until
    // that coverage is proven (re/offsets/sound.md sec 9, egress row).
      volatile LONG g_multiVtable = 0;

      DWORD g_costLimit = 0;
      DWORD g_costSamples = 0;
      unsigned __int64 g_costTicks = 0;
      unsigned __int64 g_costMaxTicks = 0;
      unsigned __int64 g_costFrequency = 0;

    // The egress detour. `_ReturnAddress()` is captured FIRST so the classification reads the
    // caller's return address (the client's `call [vtable+0x30]`) before any frame setup.
    // Always calls the original -- publish-only.
    //
    // Teardown safety (why acbridge.dll is never unloaded with a live caller):
    //  * The RENDER thread is the sole observed caller (all egress is tid 35192,
    //    re/offsets/sound.md secs 3 and 8). It restores the slot itself, inside EndScene
    //    (AcBridge_EgressTick) -- so at restore time it is provably NOT in this detour and it
    //    has no half-issued call pending; its next play reads the restored slot. So the render
    //    thread has NO residual window.
    //  * A FOREIGN-thread caller (none observed -- the app-facing IDirectSoundBuffer::Play is
    //    not called by DSOUND's internal mixer threads) is covered by g_inFlight: teardown
    //    RESTORES the slot, then MANDATORILY drains this fence (refusing unload on timeout,
    //    present_hook.cpp) before FreeLibrary. The only theoretical gap is the classic
    //    pre-increment window (a foreign thread that loaded the detour pointer before the
    //    restore, preempted before InterlockedIncrement). That window requires a foreign
    //    caller that does not exist here, and it is the same residual posture the bridge's
    //    other client-thread hooks accept (they take no fence at all). Closing it fully would
    //    need thread parking/a resident thunk -- disproportionate for an unobserved caller.
    long __stdcall HookedDsPlay(void* self, unsigned int r1, unsigned int r2, unsigned int flags) {
        void* ra = _ReturnAddress();
        LARGE_INTEGER costStart = {};
        const bool costArmed = g_costSamples < g_costLimit;
        if (costArmed) QueryPerformanceCounter(&costStart);
        InterlockedIncrement(&g_inFlight);
        AcquireSRWLockExclusive(&g_diagLock);
        InterlockedIncrement(&g_total);
        AcAudioEgressDisposition disposition = AcAudio_ClassifyEgress(
            (uintptr_t)ra,
            g_authorizedRet,
            AcBridge_AudioDirectEmissionAuthorized() ? 1 : 0);
        if (disposition == AC_AUDIO_EGRESS_AUTHORIZED) {
            InterlockedIncrement(&g_authorized);
        } else if (disposition == AC_AUDIO_EGRESS_MODE_VIOLATION) {
            InterlockedIncrement(&g_modeViolation);
            InterlockedExchange(&g_latched, 1); // sticky: suppressed path reached audible COM
        } else {
            InterlockedIncrement(&g_foreign);
            InterlockedExchange(&g_latched, 1); // sticky: never cleared within this install
        }
        if (costArmed && g_costSamples < g_costLimit) {
            LARGE_INTEGER costEnd = {};
            QueryPerformanceCounter(&costEnd);
            const unsigned __int64 ticks = static_cast<unsigned __int64>(
                costEnd.QuadPart - costStart.QuadPart);
            g_costTicks += ticks;
            if (ticks > g_costMaxTicks) g_costMaxTicks = ticks;
            ++g_costSamples;
        }
        ReleaseSRWLockExclusive(&g_diagLock);
        if (disposition != AC_AUDIO_EGRESS_AUTHORIZED)
            AcBridge_AudioEgressViolation();
        DsPlayFn orig = g_origPlay;
        long r = 0;
        __try {
            if (orig) r = orig(self, r1, r2, flags);
        } __finally { InterlockedDecrement(&g_inFlight); }
        return r;
    }

    DWORD g_origProt = 0;      // the slot page's TRUE original protection, captured once
    bool  g_origProtSaved = false;

    // Overwrite one aligned pointer slot, briefly making its page writable. Returns false ONLY
    // when making the page writable fails (no write happened); otherwise the write occurred and
    // it returns true -- this is what the caller keys g_swapped on. *protOk separately reports
    // whether the page protection was restored to its original: the caller keeps the state
    // FAILED (retrying the SAME transition) when the write happened but protection could not be
    // restored, so the page is never silently left writable and the slot content and g_swapped
    // never disagree. x86 aligned pointer stores are atomic, so a concurrent read is never torn.
    bool WriteSlot(void** slot, void* value, bool* protOk) {
        *protOk = false;
        DWORD cur = 0;
        if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &cur)) return false; // no write
        // Capture the ORIGINAL protection only on the first successful make-writable. On a
        // retry after a failed restore the page is already PAGE_READWRITE, so `cur` would be
        // PAGE_READWRITE -- do NOT let that overwrite the saved original, or a later restore
        // would "restore" the page to writable.
        if (!g_origProtSaved) { g_origProt = cur; g_origProtSaved = true; }
        *slot = value; // aligned pointer store: atomic on x86, so a concurrent read is never torn
        DWORD tmp = 0;
        *protOk = VirtualProtect(slot, sizeof(void*), g_origProt, &tmp) != 0; // restore true original
        return true; // the write happened regardless of the protection-restore outcome
    }

}

void AcBridge_EgressNoteBuffer(void* dsBuf) {
    if (!dsBuf) return;
    __try {
        void** vtbl = *reinterpret_cast<void** const*>(dsBuf);
        if (g_slot) {
            // Already armed on the first buffer's vtable. If a LATER buffer uses a DIFFERENT
            // vtable, our single swap does not cover it -- latch it so it is never a silent
            // miss (a false "clean"). Same render thread, so a plain compare is fine.
              if (reinterpret_cast<void*>(vtbl) != g_vtable) {
                  AcquireSRWLockExclusive(&g_diagLock);
                  InterlockedExchange(&g_multiVtable, 1);
                  InterlockedExchange(&g_latched, 1); // sticky: an unenumerated egress topology
                  ReleaseSRWLockExclusive(&g_diagLock);
                  // This runs before the caller's current SoundBuf::Play reaches
                  // DirectSound. Quarantine immediately instead of leaving the
                  // previously certified direct token live until the next EndScene.
                  AcBridge_AudioEgressViolation();
            }
            return;
        }
        void** slot = reinterpret_cast<void**>(
            reinterpret_cast<uint8_t*>(vtbl) + DS_PLAY_VTBL_OFF);
        void* orig = *slot;
        if (!orig) return;
        g_origPlay = reinterpret_cast<DsPlayFn>(orig);
        g_vtable = reinterpret_cast<void*>(vtbl);
        g_slot = slot; // publish last: EgressTick keys install on g_slot != null
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void AcBridge_EgressTick() {
    // Resolve the authorized return site once (acclient base is stable within a session).
    if (g_authorizedRet == 0) {
        HMODULE base = AcClientModule();
        if (base) g_authorizedRet = reinterpret_cast<uintptr_t>(base) + AUTHORIZED_RET_RVA;
    }
    if (!g_slot) return;  // target not resolved yet (no admitted play seen)

    // Reconcile the slot toward the desired state. Render thread only, inside EndScene, so
    // the render thread is provably not inside HookedDsPlay right now -- the restore cannot
    // strand a render-thread call in freed code. Gate on g_actualState (NOT g_swapped) so a
    // write that succeeded but could not restore the page protection stays FAILED and RETRIES
    // the SAME transition; g_swapped tracks only the slot's actual content, updated whenever
    // the pointer write occurred (even if the protection restore then failed).
    LONG want = g_desiredDisabled;
    if (want == 0 && g_actualState != AC_SOUND_HOOKS_ENABLED) {
        bool protOk = false;
        if (WriteSlot(g_slot, reinterpret_cast<void*>(&HookedDsPlay), &protOk)) g_swapped = true;
        InterlockedExchange(&g_actualState,
            (g_swapped && protOk) ? AC_SOUND_HOOKS_ENABLED : AC_SOUND_HOOKS_FAILED);
    } else if (want == 1 && g_actualState != AC_SOUND_HOOKS_DISABLED) {
        bool protOk = false;
        if (WriteSlot(g_slot, reinterpret_cast<void*>(g_origPlay), &protOk)) g_swapped = false;
        InterlockedExchange(&g_actualState,
            (!g_swapped && protOk) ? AC_SOUND_HOOKS_DISABLED : AC_SOUND_HOOKS_FAILED);
    }
}

void AcBridge_EgressRequestDisable() {
    // When the target was never resolved (no play seen) there is nothing to restore, so
    // publish DISABLED directly -- otherwise WaitState spins to timeout on every unload of a
    // never-armed sentinel.
    if (!g_slot) { InterlockedExchange(&g_actualState, AC_SOUND_HOOKS_DISABLED); return; }
    InterlockedExchange(&g_desiredDisabled, 1);
}
void AcBridge_EgressRequestEnable() {
    InterlockedExchange(&g_desiredDisabled, 0);
}

int AcBridge_EgressWaitState(int target, uint32_t timeout_ms) {
    const uint32_t step = 2;
    uint32_t waited = 0;
    for (;;) {
        LONG s = g_actualState;
        if (s == target || waited >= timeout_ms) return (int)s;
        Sleep(step);
        waited += step;
    }
}

bool AcBridge_EgressWaitQuiesced(uint32_t timeout_ms) {
    const uint32_t step = 2;
    uint32_t waited = 0;
    for (;;) {
        if (g_inFlight == 0) return true;
        if (waited >= timeout_ms) return false;
        Sleep(step);
        waited += step;
    }
}

bool AcBridge_EgressRemove() {
    // Vtable swap: there is no trampoline to free. The slot was already restored by the
    // render-thread rendezvous (AcBridge_EgressRequestDisable + the tick), and the caller
    // drains the in-flight fence before unloading acbridge.dll. Best-effort restore in case
    // this is reached without a prior rendezvous (e.g. a never-quiesced retained state).
    if (g_slot && g_swapped) {
        bool protOk = false;
        if (WriteSlot(g_slot, reinterpret_cast<void*>(g_origPlay), &protOk)) g_swapped = false;
    }
    return true;
}

namespace {
void FillEgressDiagUnlocked(AcEgressDiag* out) {
      if (!out) return;
    out->target_set = g_slot ? 1u : 0u;
    out->hooked     = g_swapped ? 1u : 0u;
    out->total      = (uint32_t)g_total;
    out->authorized = (uint32_t)g_authorized;
    out->foreign    = (uint32_t)g_foreign;
    out->mode_violation = (uint32_t)g_modeViolation;
    out->latched     = (uint32_t)g_latched;
    out->in_flight   = (uint32_t)g_inFlight;
      out->multi_vtable = (uint32_t)g_multiVtable;
}
}

void AcBridge_GetEgressDiag(AcEgressDiag* out) {
    if (!out) return;
    AcquireSRWLockShared(&g_diagLock);
    FillEgressDiagUnlocked(out);
    ReleaseSRWLockShared(&g_diagLock);
}

void AcBridge_LockEgressDiag(AcEgressDiag* out) {
    AcquireSRWLockExclusive(&g_diagLock);
    FillEgressDiagUnlocked(out);
}

void AcBridge_UnlockEgressDiag() {
    ReleaseSRWLockExclusive(&g_diagLock);
}

bool AcBridge_EgressLatched() {
    AcquireSRWLockShared(&g_diagLock);
    bool latched = g_latched != 0;
    ReleaseSRWLockShared(&g_diagLock);
    return latched;
}

extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_SetAudioEgressCostProbe(DWORD sampleLimit) {
    if (sampleLimit > 4096u) sampleLimit = 4096u;
    AcquireSRWLockExclusive(&g_diagLock);
    LARGE_INTEGER frequency = {};
    QueryPerformanceFrequency(&frequency);
    g_costLimit = sampleLimit;
    g_costSamples = 0;
    g_costTicks = 0;
    g_costMaxTicks = 0;
    g_costFrequency = frequency.QuadPart > 0
        ? static_cast<unsigned __int64>(frequency.QuadPart) : 0u;
    ReleaseSRWLockExclusive(&g_diagLock);
    return g_slot && g_swapped && g_costFrequency != 0u ? 1u : 0u;
}

extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_GetAudioEgressCostProbeStat(DWORD selector) {
    AcquireSRWLockShared(&g_diagLock);
    DWORD value = 0;
    if (selector == 0u) value = g_costSamples;
    else if (selector == 1u) value = g_costLimit;
    else if ((selector == 2u || selector == 3u) && g_costFrequency != 0u) {
        const double ticks = selector == 2u && g_costSamples != 0u
            ? static_cast<double>(g_costTicks) / static_cast<double>(g_costSamples)
            : static_cast<double>(g_costMaxTicks);
        const double nanoseconds = ticks * 1000000000.0 /
            static_cast<double>(g_costFrequency);
        value = nanoseconds >= static_cast<double>(MAXDWORD)
            ? MAXDWORD : static_cast<DWORD>(nanoseconds + 0.5);
    }
    ReleaseSRWLockShared(&g_diagLock);
    return value;
}

extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_GetAudioEgressStat(DWORD selector) {
    if (selector == 9u) {
        AcquireSRWLockShared(&g_diagLock);
        const DWORD value = static_cast<DWORD>(
            reinterpret_cast<uintptr_t>(g_origPlay));
        ReleaseSRWLockShared(&g_diagLock);
        return value;
    }
    AcEgressDiag diag = {};
    AcBridge_GetEgressDiag(&diag);
    switch (selector) {
    case 0u: return diag.target_set;
    case 1u: return diag.hooked;
    case 2u: return diag.total;
    case 3u: return diag.authorized;
    case 4u: return diag.foreign;
    case 5u: return diag.mode_violation;
    case 6u: return diag.latched;
    case 7u: return diag.in_flight;
    case 8u: return diag.multi_vtable;
    default: return 0u;
    }
}
