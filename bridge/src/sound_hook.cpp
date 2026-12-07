// sound_hook.cpp -- ADR 0025 P2: the SoundManager context hooks + the dispatch hook.
//
// Each of the eight public SoundManager entries funnels through
// SoundManager::PlaySoundInternal (0x550AD0) and, after voice-ring admission, through
// the single dispatch SoundBuf::Play (0x553970). The client's own probability roll,
// sound-table die roll, and attenuation floor sit BETWEEN the entry and the dispatch,
// so an entry captures a REQUEST, not a decision. The eight entry hooks push a capture
// context (emitter/type/caller-values/frame) around the original call; the dispatch hook
// (PR-D, the ninth managed hook) reads the innermost live context to attribute an ADMITTED
// play, and appends an AcSoundEvent to a local ring the render tick drains into shared
// AcSoundEvents. It is PUBLISH-ONLY -- it always calls the original (audible); suppression
// is PR-F. All nine hooks share one transactional install + one single-mutator reconcile +
// one g_inFlight teardown fence.
//
// ABI: all eight entries are __cdecl and return void (verified live -- sound.md sec 1
// for the cdecl prologues; return type confirmed void by Ghidra analysis of
// SoundManager: PlaySoundInternal/PlaySoundA*/PlayAmbientSound*/
// PlaySoundFromCenter* are all `void`). The "phantom self" Ghidra infers is not a real
// receiver. Gate neutralization (PR-C) is the per-call gate FLIP around the original
// call (see FlipGatesOpen/Close below), so the client's preference gates cannot silence
// Mattekar -- no post-gate resume trampolines, no persisted global held across calls.
//
// Threading: the whole sound path is single-threaded on the client render thread
// (tid 35192, sound.md sec 7), the same thread as EndScene. The context stack is
// per-thread TLS anyway (the ADR's own wording) so a stray-thread push is isolated,
// never shared. SEH __try/__finally wraps the WHOLE body so the pop + the in-flight
// decrement run on every exit path, including an access violation inside the original
// (the client has no C++ unwind).
//
// Lifecycle safety: install is two-phase (create all -- not yet live -- then enable
// all), so a create-phase failure reverts hooks that never became live. Rollback and
// teardown DISABLE every hook first (reverts the inline patch, stops new entries), wait
// a bounded time for any in-flight detour on the render thread to return, and only then
// MH_RemoveHook -- never freeing a trampoline a detour may still be executing.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include "MinHook.h"
#include "sound_hook.h"
#include "diag_log.h"
#include "sound_egress.h"         // AcBridge_EgressNoteBuffer (PR-E)
#include "sound_control.h"        // AcBridge_AudioSuppressed (PR-F)
#include "object_walk.h"          // AcBridge_CurrentFrameIndex()
#include "ac_bridge_protocol.h"   // AcSoundEventFlags
#include "scene_ambience_policy.h" // #7255 scene-take ambient opt-in

namespace {
    // The eight public entries, in a fixed order that indexes entry_hits[] and the
    // hook tables below. RVAs from re/offsets/sound.md sec 1 (module base 0x400000).
    const uint32_t RVA[8] = {
        0x151340, // [0] PlaySoundA(DID, CPhysicsObj*)                     -- world, DID
        0x1513B0, // [1] PlaySoundA__1(DID, CPhysicsObj*, pri, prob, vol)  -- world, DID (+pri/vol)
        0x151700, // [2] PlaySoundA__2(SoundType, CPhysicsObj*, vol)       -- world, typed
        0x151780, // [3] PlaySoundA__3(SoundType, CPhysicsObj*)            -- world, typed
        0x151430, // [4] PlayAmbientSound(SoundType, CSoundTable*, Pos*, vol) -- ambient, typed
        0x1514C0, // [5] PlayAmbientSoundFromCenter(SoundType, CSoundTable*, vol) -- ambient, typed, center
        0x151560, // [6] PlaySoundFromCenter(SoundType, CSoundTable*)      -- interface, typed, center
        0x1515F0, // [7] PlaySoundFromCenter__1(DID, vol)                  -- interface, DID, center
    };
    const uint32_t PHYSOBJ_ID = 8; // CPhysicsObj id (HashBaseData N_ID), same as the object walk

    // ADR 0025 P2 gate neutralization (PR-C): the "per-call flip". The client's play
    // paths gate on four preference/state bytes; on a hidden client (or a player whose
    // saved config disables sound / "play only when active") they would silence Mattekar.
    // We do NOT hold these globals (a live assignment reaches the saved UserPreferences.ini
    // via UserPreferences::Save @ 0x438230 -- see re/offsets/sound.md sec 6). Instead each
    // entry hook sets them to "enabled" ONLY across the synchronous original call, then
    // restores the observed values. This window is CLOSED against Save, not merely shrunk,
    // by a CALLER-INDEPENDENT argument: the whole client is single-threaded on the
    // render/main/message-pump thread (tid 35192, re/offsets/sound.md sec 8), and the flip
    // window (set -> original -> restore) is a synchronous sequence on that thread that
    // never pumps messages, so NO other client code runs on 35192 during the window except
    // the original sound play itself. Save is therefore excluded regardless of how many
    // callers it has, PROVIDED the sound play does not reentrantly reach a Save caller --
    // and it does not (the play path is PlaySoundInternal -> funnel -> SoundBuf::Play ->
    // DirectSound, with no Save). Save's known callers are all such non-reentrant main-loop/
    // UI code: Client_CleanupPreferences (teardown, 0x411580), ConsoleCommand_SavePreferences
    // (0x4386C0), and the keyboard-UI settings-apply at 0x4DDD9D (a `call 0x438230`). The one
    // load-bearing assumption is the single-thread fact (sound.md sec 8); a teardown-
    // or settings-apply-triggered live Save-thread capture is the clean confirmation (follow-up).
    //
    // The four bytes (RVAs; VA = base + RVA; all are 1-byte bools/flags -- write BYTES, not
    // dwords: 0x838197 is unaligned and a dword store would clobber its neighbours):
    //   0x820074 "Sound Disabled"        -> 1 (world entries + PlaySoundA*)
    //   0x82007c "Ambient Sound Disabled" -> 1 (ambient entries)
    //   0x820084 "Interface Sound Disabled" -> 1 (interface entries)
    //   0x838197 m_bIsActiveApp           -> 1 (NOT persisted; satisfies the "play only when
    //                                          active" (0x82008c) clause at BOTH the entry
    //                                          gates and the funnel 0x550AD0, so a hostile
    //                                          saved 0x82008c=1 cannot drop a play)
    // Setting all four for every entry is uniform and harmless (an entry that does not read a
    // given gate is unaffected). Depth-gated so a (hypothetical) nested entry restores to the
    // ORIGINAL observed values, not an already-flipped one. Render-thread only, so plain
    // (non-atomic) state is safe.
    const uint32_t GATE_RVA[4] = { 0x420074, 0x42007c, 0x420084, 0x438197 };
    volatile uint8_t* g_gate[4] = { nullptr, nullptr, nullptr, nullptr };
    int     g_flipDepth = 0;
    uint8_t g_gateSaved[4] = { 0, 0, 0, 0 };

    volatile LONG g_flipOpens = 0; // diagnostic: number of flip windows opened
    // Returns true iff the flip was opened (so the caller pairs Close only on a real
    // Open -- no depth underflow when neutralization is unarmed). The depth counter is
    // incremented only AFTER all four writes succeed, so a fault leaves depth unchanged
    // (the detour skips Close). g_gate points at acclient's own writable globals (armed
    // at install), so these accesses do not fault in practice; the SEH is belt-and-braces.
    bool FlipGatesOpen() {
        if (!g_gate[0] || !g_gate[1] || !g_gate[2] || !g_gate[3]) return false; // all armed together
        if (g_flipDepth == 0) {
            // Transactional, in two phases so a fault never restores from a half-built
            // snapshot. Phase 1 reads all four gates into a COMPLETE local snapshot before
            // any write; a fault here means nothing was modified, so there is nothing to
            // restore. Phase 2 writes all four to 1; a fault here rolls every gate back from
            // the full local snapshot (the rollback is itself SEH-guarded so a faulting
            // pointer cannot escape). Only on full success is the snapshot promoted to
            // g_gateSaved for FlipGatesClose to restore.
            uint8_t snap[4] = { 0, 0, 0, 0 };
            __try {
                for (int k = 0; k < 4; ++k) snap[k] = *g_gate[k];
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                return false;
            }
            __try {
                for (int k = 0; k < 4; ++k) *g_gate[k] = 1;
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                __try {
                    for (int k = 0; k < 4; ++k) *g_gate[k] = snap[k];
                } __except (EXCEPTION_EXECUTE_HANDLER) {}
                return false;
            }
            for (int k = 0; k < 4; ++k) g_gateSaved[k] = snap[k];
            InterlockedIncrement(&g_flipOpens);
        }
        ++g_flipDepth;
        return true;
    }
    void FlipGatesClose() {
        if (g_flipDepth == 0) return;           // defensive: never underflow
        if (--g_flipDepth == 0) {
            for (int k = 0; k < 4; ++k) if (g_gate[k]) *g_gate[k] = g_gateSaved[k];
        }
    }

    // Original trampolines, one per entry (cdecl, void -- see the ABI note above).
    typedef void(__cdecl* Fn2)(uint32_t, void*);
    typedef void(__cdecl* Fn5)(uint32_t, void*, float, float, float);
    typedef void(__cdecl* Fn3f)(uint32_t, void*, float);
    typedef void(__cdecl* Fn4)(uint32_t, void*, void*, float);
    typedef void(__cdecl* Fn2did)(uint32_t, float);       // (DID, vol)

    Fn2    g_orig0 = nullptr;   // PlaySoundA
    Fn5    g_orig1 = nullptr;   // PlaySoundA__1
    Fn3f   g_orig2 = nullptr;   // PlaySoundA__2
    Fn2    g_orig3 = nullptr;   // PlaySoundA__3
    Fn4    g_orig4 = nullptr;   // PlayAmbientSound
    Fn3f   g_orig5 = nullptr;   // PlayAmbientSoundFromCenter
    Fn2    g_orig6 = nullptr;   // PlaySoundFromCenter (SoundType, CSoundTable*)
    Fn2did g_orig7 = nullptr;   // PlaySoundFromCenter__1

    // ---- PR-D dispatch: SoundBuf::Play @ 0x553970 ----
    // int __thiscall SoundBuf::Play(this /*ecx*/, int pan, int gain) (sound.md sec 3 +
    // SoundBuf::Play). This is the sole admitted-play chokepoint: after the
    // client's own probability/table/attenuation decisions, an admitted play reaches here
    // and drives DirectSound. The detour reads the play's fields, joins the innermost PR-B
    // capture context, and appends an AcSoundEvent to a local ring the render tick drains
    // into shared AcSoundEvents. PUBLISH-ONLY: it ALWAYS calls the original (audible) --
    // suppression is PR-F. Managed as the NINTH hook (index 8) in the same reconcile set,
    // so it shares the g_inFlight teardown fence + the single-mutator quiescence proof.
    const uint32_t DISPATCH_RVA = 0x153970;
    const uint32_t SB_M_PBUF = 0x04, SB_M_3D = 0x18, SB_M_GID = 0x1C; // SoundBuf field offsets

    // The 16-voice arbitration ring (sound.md sec 2): cursor 0x8703b8, array 0x870520
    // (16 x 16-byte SoundBufRef; stored priority at +0x04). The funnel writes the slot then
    // calls Play, so at dispatch the most-recent slot is (cursor - 1) & 0xf. Degenerate under
    // suppression (PR-F), meaningful here. DAT_00820070 is the integer volume floor (sound.md sec 3).
    const uint32_t RING_CURSOR_RVA = 0x4703b8, RING_ARRAY_RVA = 0x470520, GAIN_FLOOR_RVA = 0x420070;
    const uint32_t RING_COUNT = 16, RING_STRIDE = 16, RING_PRIORITY_OFF = 0x04;
    volatile uint32_t* g_ringCursor = nullptr;
    const uint8_t*     g_ringArray  = nullptr;
    volatile int32_t*  g_gainFloor  = nullptr;

    typedef int(__fastcall* SbPlayFn)(void* self, void* edx, int pan, int gain);
    SbPlayFn g_origDispatch = nullptr;

    // Local capture ring (bounded). The render tick drains it into shared AcSoundEvents;
    // under a burst wider than the drain interval the oldest is dropped and counted, and the
    // drain folds that into AcSoundEvents.dropped.
    CRITICAL_SECTION g_dcs;
    bool     g_dcsInit = false;
    const uint32_t DCAP = 256;
    AcSoundEvent g_dbuf[DCAP];
    uint32_t g_dhead = 0, g_dcount = 0;
    volatile LONG g_capDropped   = 0;  // local-ring overflow since last drain
    volatile LONG g_dispatchHits = 0;  // diagnostic: dispatches captured (m_pBuf != NULL)

    // g_created: trampolines exist (any MH_CreateHook succeeded) -- stays true until they
    //   are actually freed, so retained hooks after a failed install are still quiesced
    //   and removed at teardown rather than delegated blindly to MH_Uninitialize.
    // g_installed: all nine created AND enabled (fully live). What PR-F keys readiness on.
    bool  g_created = false;
    bool  g_installed = false;
    // The managed hook set: 8 context entries (indices 0..7) + the PR-D dispatch (index 8),
    // then the #7255 scene-ambience gate hooks (indices 9..11), created only when the launch
    // opted in (scene_ambience_policy.h). The loops below skip a null address, so a client
    // without the opt-in reconciles exactly the nine it always had.
    const int N_BASE = 9;
    const int N_MANAGED = N_BASE + AC_AMBIENT_GATE_HOOK_COUNT;
    void* g_addr[N_MANAGED] = { nullptr };

    // Single-mutator reconcile: the eject thread sets g_desiredDisabled; ONLY the render
    // thread performs the MH_* op (in AcBridge_SoundHooksTick), converging g_actualState
    // toward it. So there is never an eject-vs-render MinHook race, and the disable always
    // runs on the render thread inside EndScene (provably not in a sound detour ->
    // quiescence proven). A failed op leaves ST_FAILED, which differs from the desired
    // state, so the render RETRIES on the next tick until it converges.
    volatile LONG g_desiredDisabled = 0;               // 0 = want enabled, 1 = want disabled
    volatile LONG g_actualState = AC_SOUND_HOOKS_ENABLED; // AcSoundHookState

    // Render thread only. Disable/enable all nine, checking each result (the already-in-
    // state error counts as success). Returns true iff every hook reached the target.
    bool DisableAllChecked() {
        bool ok = true;
        for (int i = 0; i < N_MANAGED; ++i) {
            if (!g_addr[i]) continue;
            MH_STATUS s = MH_DisableHook(g_addr[i]);
            if (s != MH_OK && s != MH_ERROR_DISABLED) ok = false;
        }
        return ok;
    }
    // The optional scene-ambience group (indices N_BASE..) is reconciled on its own: if any of
    // the three fails to enable, all three are disabled and left out of every later enable
    // (removed with the rest at teardown), so an optional hook never fails the base nine. A
    // disable that fails is retried every render tick (AcBridge_SoundHooksTick) until all
    // three are off, whatever the base hooks' state.
    bool g_ambientDropped = false;
    bool g_ambientDisablePending = false;
    bool DisableAmbientGroupChecked() {
        bool ok = true;
        for (int i = N_BASE; i < N_MANAGED; ++i) {
            if (!g_addr[i]) continue;
            MH_STATUS s = MH_DisableHook(g_addr[i]);
            if (s != MH_OK && s != MH_ERROR_DISABLED) ok = false;
        }
        return ok;
    }
    void RetryAmbientGroupDisable() {
        if (!g_ambientDisablePending) {
            return;
        }
        if (DisableAmbientGroupChecked()) {
            g_ambientDisablePending = false;
            AcBridge_DiagLog("[sound] scene ambience: all three ambient gate hooks now disabled");
        }
    }
    void EnableAmbientGroupOrDrop() {
        if (g_ambientDropped) {
            return;
        }
        bool ambientOk = true;
        for (int i = N_BASE; i < N_MANAGED; ++i) {
            if (!g_addr[i]) continue;
            MH_STATUS s = MH_EnableHook(g_addr[i]);
            if (s != MH_OK && s != MH_ERROR_ENABLED) ambientOk = false;
        }
        if (ambientOk) {
            return;
        }
        g_ambientDropped = true;
        g_ambientDisablePending = !DisableAmbientGroupChecked();
        AcBridge_DiagLog(g_ambientDisablePending
            ? "[sound] SCENE AMBIENCE NOT INSTALLED: an ambient gate hook failed to enable and one "
              "failed to disable; retrying the disable every tick, base sound hooks unaffected"
            : "[sound] SCENE AMBIENCE NOT INSTALLED: an ambient gate hook failed to enable; "
              "all three disabled, base sound hooks unaffected");
    }
    bool EnableAllChecked() {
        bool ok = true;
        for (int i = 0; i < N_BASE; ++i) {
            if (!g_addr[i]) continue;
            MH_STATUS s = MH_EnableHook(g_addr[i]);
            if (s != MH_OK && s != MH_ERROR_ENABLED) ok = false;
        }
        EnableAmbientGroupOrDrop();
        return ok;
    }

    // --- diagnostics (bridge-internal, not shared memory) ---
    volatile LONG g_entryHits[8] = { 0 };
    volatile LONG g_totalEntries = 0;
    volatile LONG g_maxDepth = 0;
    volatile LONG g_nestedHits = 0;
    volatile LONG g_overflowHits = 0;
    volatile LONG g_inFlight = 0;      // detours currently executing (teardown fence)
    volatile LONG g_lastTid = 0;
    volatile LONG g_correlation = 0;   // monotonic correlation-id source
    DWORD g_lastDbg = 0;               // OutputDebugString throttle

    // --- per-thread context stack (TLS) ---
    const uint32_t STACK_MAX = 8;      // no nesting observed; a small bound is ample
    __declspec(thread) AcSoundContext t_stack[STACK_MAX];
    __declspec(thread) uint32_t       t_depth = 0;

    // Defensive read of the emitting object's id (obj may be null or transiently bad).
    uint32_t ReadObjId(void* obj) {
        uint32_t id = 0;
        __try {
            if (obj) id = *reinterpret_cast<uint32_t*>(
                reinterpret_cast<uintptr_t>(obj) + PHYSOBJ_ID);
        } __except (EXCEPTION_EXECUTE_HANDLER) { id = 0; }
        return id;
    }

    void PushContext(const AcSoundContext& ctx) {
        if (t_depth < STACK_MAX) {
            t_stack[t_depth] = ctx;
        } else {
            InterlockedIncrement(&g_overflowHits); // cannot store; depth still tracked
        }
        ++t_depth;
        if (t_depth > 1) InterlockedIncrement(&g_nestedHits);
        // Track the max depth ever seen (single-thread path, so a simple CAS loop).
        LONG d = (LONG)t_depth, seen;
        while ((seen = g_maxDepth) < d &&
               InterlockedCompareExchange(&g_maxDepth, d, seen) != seen) { /* retry */ }
    }

    void PopContext() {
        if (t_depth > 0) --t_depth;
    }

    // Bump the per-entry + total diagnostic counters and record the entry thread.
    void RecordEntry(uint32_t idx) {
        InterlockedIncrement(&g_entryHits[idx]);
        InterlockedIncrement(&g_totalEntries);
        InterlockedExchange(&g_lastTid, (LONG)GetCurrentThreadId());
    }

    uint32_t NextCorrelation() {
        return (uint32_t)InterlockedIncrement(&g_correlation);
    }

    // Throttled diagnostic line (captured via OutputDebugStringA for live verify).
    //
    // #531: this fires from the sound detours on the render thread, inside the client's own
    // sound path -- including the stance-change sound SetCombatMode plays. OutputDebugStringA
    // raises DBG_PRINTEXCEPTION_C (0x40010006). Normally benign (no debugger -> OS-continued),
    // but when a frida NativeCallback (cast.js's EndScene pump) is on the render-thread stack
    // during that sound -- e.g. the nested present SetCombatMode triggers (issue #453) -- frida's
    // exceptor intercepts the debug-print exception and aborts the in-flight native work. The
    // throttle (g_lastDbg) resets to 0 on each fresh DLL load, so the first sound after a
    // rebuild reliably hits it. This is the same "no OutputDebugString on the render thread"
    // rule sound_egress already follows. Gate it behind an opt-in env var so normal runs never
    // raise it; the diagnostic counters are still maintained.
    void MaybeLogDiag() {
        static int s_enabled = -1;
        if (s_enabled < 0) {
            char b[8];
            DWORD n = GetEnvironmentVariableA("AC_BRIDGE_SOUND_DIAG", b, sizeof(b));
            s_enabled = (n > 0 && n < sizeof(b) && b[0] == '1') ? 1 : 0;
        }
        if (!s_enabled) return;
        DWORD now = GetTickCount();
        if (now - g_lastDbg < 5000) return;
        g_lastDbg = now;
        char buf[320];
        wsprintfA(buf,
            "[acbridge][sound] entries=%ld flips=%ld disp=%ld cap-drop=%ld depth-max=%ld "
            "nested=%ld overflow=%ld tid=%ld hits[%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld]\n",
            g_totalEntries, g_flipOpens, g_dispatchHits, g_capDropped, g_maxDepth,
            g_nestedHits, g_overflowHits, g_lastTid,
            g_entryHits[0], g_entryHits[1], g_entryHits[2], g_entryHits[3],
            g_entryHits[4], g_entryHits[5], g_entryHits[6], g_entryHits[7]);
        AcBridge_DiagLog(buf);
    }

    // ---- the eight detours ----
    //
    // Every detour has the SAME shape: increment the in-flight fence, then run the whole
    // body (build context, push, call original) inside ONE __try/__finally whose
    // __finally pops the context (guarded by `pushed`, since an exception can precede the
    // push) and decrements the fence. This keeps g_inFlight and t_depth balanced even if
    // any setup call or the original faults. The body holds only POD locals (no C++
    // unwind objects), so mixing SEH here is legal.

    void __cdecl Hooked0(uint32_t did, void* obj) {               // PlaySoundA(DID, obj)
        InterlockedIncrement(&g_inFlight);
        bool pushed = false, flipped = false;
        __try {
            AcSoundContext ctx = {};
            ctx.frame_index = AcBridge_CurrentFrameIndex();
            ctx.object_id   = ReadObjId(obj);
            ctx.correlation = NextCorrelation();
            ctx.entry_flags = AC_SOUND_NONE;
            RecordEntry(0); PushContext(ctx); pushed = true; MaybeLogDiag(); flipped = FlipGatesOpen();
            g_orig0(did, obj);
        } __finally { if (flipped) FlipGatesClose(); if (pushed) PopContext(); InterlockedDecrement(&g_inFlight); }
    }

    void __cdecl Hooked1(uint32_t did, void* obj, float pri, float prob, float vol) { // PlaySoundA__1
        InterlockedIncrement(&g_inFlight);
        bool pushed = false, flipped = false;
        __try {
            AcSoundContext ctx = {};
            ctx.frame_index = AcBridge_CurrentFrameIndex();
            ctx.object_id   = ReadObjId(obj);
            ctx.correlation = NextCorrelation();
            ctx.entry_flags = AC_SOUND_NONE;
            ctx.priority    = pri;   // caller's asked priority (NOT forwarded to the funnel)
            ctx.volume      = vol;
            (void)prob;
            RecordEntry(1); PushContext(ctx); pushed = true; MaybeLogDiag(); flipped = FlipGatesOpen();
            g_orig1(did, obj, pri, prob, vol);
        } __finally { if (flipped) FlipGatesClose(); if (pushed) PopContext(); InterlockedDecrement(&g_inFlight); }
    }

    void __cdecl Hooked2(uint32_t type, void* obj, float vol) {   // PlaySoundA__2(SoundType, obj, vol)
        InterlockedIncrement(&g_inFlight);
        bool pushed = false, flipped = false;
        __try {
            AcSoundContext ctx = {};
            ctx.frame_index = AcBridge_CurrentFrameIndex();
            ctx.object_id   = ReadObjId(obj);
            ctx.sound_type  = type;
            ctx.correlation = NextCorrelation();
            ctx.entry_flags = AC_SOUND_TYPED;
            ctx.volume      = vol;
            RecordEntry(2); PushContext(ctx); pushed = true; MaybeLogDiag(); flipped = FlipGatesOpen();
            g_orig2(type, obj, vol);
        } __finally { if (flipped) FlipGatesClose(); if (pushed) PopContext(); InterlockedDecrement(&g_inFlight); }
    }

    void __cdecl Hooked3(uint32_t type, void* obj) {              // PlaySoundA__3(SoundType, obj)
        InterlockedIncrement(&g_inFlight);
        bool pushed = false, flipped = false;
        __try {
            AcSoundContext ctx = {};
            ctx.frame_index = AcBridge_CurrentFrameIndex();
            ctx.object_id   = ReadObjId(obj);
            ctx.sound_type  = type;
            ctx.correlation = NextCorrelation();
            ctx.entry_flags = AC_SOUND_TYPED;
            RecordEntry(3); PushContext(ctx); pushed = true; MaybeLogDiag(); flipped = FlipGatesOpen();
            g_orig3(type, obj);
        } __finally { if (flipped) FlipGatesClose(); if (pushed) PopContext(); InterlockedDecrement(&g_inFlight); }
    }

    void __cdecl Hooked4(uint32_t type, void* table, void* pos, float vol) { // PlayAmbientSound
        InterlockedIncrement(&g_inFlight);
        bool pushed = false, flipped = false;
        __try {
            AcSoundContext ctx = {};
            ctx.frame_index = AcBridge_CurrentFrameIndex();
            ctx.object_id   = 0;     // ambient has no emitting CPhysicsObj
            ctx.sound_type  = type;
            ctx.correlation = NextCorrelation();
            ctx.entry_flags = AC_SOUND_AMBIENT | AC_SOUND_TYPED;
            ctx.volume      = vol;
            RecordEntry(4); PushContext(ctx); pushed = true; MaybeLogDiag(); flipped = FlipGatesOpen();
            g_orig4(type, table, pos, vol);
        } __finally { if (flipped) FlipGatesClose(); if (pushed) PopContext(); InterlockedDecrement(&g_inFlight); }
    }

    void __cdecl Hooked5(uint32_t type, void* table, float vol) { // PlayAmbientSoundFromCenter
        InterlockedIncrement(&g_inFlight);
        bool pushed = false, flipped = false;
        __try {
            AcSoundContext ctx = {};
            ctx.frame_index = AcBridge_CurrentFrameIndex();
            ctx.object_id   = 0;
            ctx.sound_type  = type;
            ctx.correlation = NextCorrelation();
            ctx.entry_flags = AC_SOUND_AMBIENT | AC_SOUND_TYPED | AC_SOUND_FROM_CENTER;
            ctx.volume      = vol;
            RecordEntry(5); PushContext(ctx); pushed = true; MaybeLogDiag(); flipped = FlipGatesOpen();
            g_orig5(type, table, vol);
        } __finally { if (flipped) FlipGatesClose(); if (pushed) PopContext(); InterlockedDecrement(&g_inFlight); }
    }

    void __cdecl Hooked6(uint32_t type, void* table) {            // PlaySoundFromCenter(SoundType, table)
        InterlockedIncrement(&g_inFlight);
        bool pushed = false, flipped = false;
        __try {
            AcSoundContext ctx = {};
            ctx.frame_index = AcBridge_CurrentFrameIndex();
            ctx.object_id   = 0;
            ctx.sound_type  = type;
            ctx.correlation = NextCorrelation();
            ctx.entry_flags = AC_SOUND_INTERFACE | AC_SOUND_TYPED | AC_SOUND_FROM_CENTER;
            RecordEntry(6); PushContext(ctx); pushed = true; MaybeLogDiag(); flipped = FlipGatesOpen();
            g_orig6(type, table);
        } __finally { if (flipped) FlipGatesClose(); if (pushed) PopContext(); InterlockedDecrement(&g_inFlight); }
    }

    void __cdecl Hooked7(uint32_t did, float vol) {               // PlaySoundFromCenter__1(DID, vol)
        InterlockedIncrement(&g_inFlight);
        bool pushed = false, flipped = false;
        __try {
            AcSoundContext ctx = {};
            ctx.frame_index = AcBridge_CurrentFrameIndex();
            ctx.object_id   = 0;
            ctx.correlation = NextCorrelation();
            ctx.entry_flags = AC_SOUND_INTERFACE | AC_SOUND_FROM_CENTER;
            ctx.volume      = vol;
            RecordEntry(7); PushContext(ctx); pushed = true; MaybeLogDiag(); flipped = FlipGatesOpen();
            g_orig7(did, vol);
        } __finally { if (flipped) FlipGatesClose(); if (pushed) PopContext(); InterlockedDecrement(&g_inFlight); }
    }

    // ---- the dispatch detour (PR-D) ----

    static int32_t ClampPan(int pan) { return pan < -15 ? -15 : (pan > 15 ? 15 : pan); }

    // Read the just-written voice-ring slot's STORED priority (SoundBufRef.data_.priority_),
    // defensively -- a bad read leaves (slot 0, priority 0). Same render thread as the funnel.
    void ReadRingSlot(uint32_t* slotOut, float* priOut) {
        *slotOut = 0; *priOut = 0.0f;
        if (!g_ringCursor || !g_ringArray) return;
        __try {
            uint32_t cursor = *g_ringCursor;
            uint32_t slot = (cursor - 1u) & (RING_COUNT - 1u);
            *slotOut = slot;
            *priOut = *reinterpret_cast<const float*>(
                g_ringArray + (size_t)slot * RING_STRIDE + RING_PRIORITY_OFF);
        } __except (EXCEPTION_EXECUTE_HANDLER) { *slotOut = 0; *priOut = 0.0f; }
    }

    // Build an AcSoundEvent for an admitted play and append it to the local ring. Internally
    // SEH-guarded so it NEVER propagates -- the detour must always go on to call the original.
    // Sets *outBuf to the play's IDirectSoundBuffer (m_pBuf) when it is a real (publishable)
    // play, else null -- the caller uses it to note the retained voice (PR-F) only when audible.
    void CaptureDispatch(void* self, int pan, int gain, void** outBuf) {
        if (outBuf) *outBuf = nullptr;
        __try {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(self);
            void* mpBuf = *reinterpret_cast<void* const*>(p + SB_M_PBUF);
            if (!mpBuf) return; // failed duplicate: sentinel gid + null buffer, not an audible play
            if (outBuf) *outBuf = mpBuf;
              AcBridge_EgressNoteBuffer(mpBuf); // PR-E: resolve the egress sentinel target (set-once)
              // Arm immediately on this render thread, before the current SoundBuf::Play
              // continues to its COM call. Waiting for the next EndScene would leave the
              // first direct play after target resolution unclassified. EgressTick is the
              // same bounded vtable reconcile used by EndScene and is idempotent once armed.
              AcBridge_EgressTick();
            int      m3D = *reinterpret_cast<const int*>(p + SB_M_3D);
            uint32_t gid = *reinterpret_cast<const uint32_t*>(p + SB_M_GID);

            AcSoundEvent ev = {};
            uint32_t flags = 0;
            // Join the innermost live capture context pushed by the entry hook (PR-B),
            // same render thread. No context == a play that reached the dispatch without a
            // known entry: a backstop (defect), still published so it is visible.
            const AcSoundContext* ctx = AcBridge_CurrentSoundContext();
            uint32_t depth = AcBridge_CurrentSoundContextDepth();
            if (ctx) {
                ev.frame_index = ctx->frame_index;
                ev.object_id   = ctx->object_id;
                ev.sound_type  = ctx->sound_type;
                ev.volume      = ctx->volume;
                ev.priority    = ctx->priority;
                ev.correlation = ctx->correlation;
                flags |= ctx->entry_flags;
            } else {
                ev.frame_index = AcBridge_CurrentFrameIndex();
                flags |= AC_SOUND_BACKSTOP;
            }
            if (depth > 1) flags |= AC_SOUND_NESTED;
            if (m3D != 0)  flags |= AC_SOUND_3D;

            ev.sound_id = gid;
            // client_pan/client_gain: the exact integers passed to SetPan/SetVolume (sound.md sec 3),
            // i.e. pan*100 / gain*100 in DirectSound hundredths-of-a-dB. SetPan is skipped for
            // pan==0 or a 3D buffer, so client_pan is meaningless then (0 + AC_SOUND_3D flags it).
            ev.client_pan = (m3D != 0 || pan == 0) ? 0 : ClampPan(pan) * 100;
            int floor = g_gainFloor ? *g_gainFloor : gain;
            int flooredGain = gain < floor ? floor : gain;
            ev.client_gain = flooredGain * 100;

            uint32_t slot; float ringPri;
            ReadRingSlot(&slot, &ringPri);
            ev.ring_slot     = slot;
            ev.ring_priority = ringPri;
            ev.flags         = flags;

            InterlockedIncrement(&g_dispatchHits);
            if (g_dcsInit) {
                EnterCriticalSection(&g_dcs);
                if (g_dcount < DCAP) {
                    g_dbuf[(g_dhead + g_dcount) % DCAP] = ev;
                    ++g_dcount;
                } else { // full: drop oldest, count it (drain folds into AcSoundEvents.dropped)
                    g_dbuf[g_dhead] = ev;
                    g_dhead = (g_dhead + 1) % DCAP;
                    InterlockedIncrement(&g_capDropped);
                }
                LeaveCriticalSection(&g_dcs);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }

    // int __fastcall stands in for __thiscall (this in ECX; EDX is unused by thiscall but
    // MinHook's trampoline preserves it). Mirrors playscript_hook.cpp's thiscall idiom.
    int __fastcall HookedDispatch(void* self, void* edx, int pan, int gain) {
        InterlockedIncrement(&g_inFlight);
        // Default to SoundBuf::Play's success value (1). Under REPLAY suppression (PR-F)
        // we return it WITHOUT calling the original, so no admitted play reaches DirectSound
        // -- the client believes the play succeeded (the funnel discards the value anyway)
        // but nothing is audible. Publication still happens (CaptureDispatch), so Unreal
        // renders the decision. P5F EMITTING clears the flag -> publish and play directly.
        int r = 1;
        __try {
            void* pbuf = nullptr;
            CaptureDispatch(self, pan, gain, &pbuf);       // never propagates (internal SEH)
            if (!AcBridge_AudioSuppressed()) {
                // About to play audibly -> note the buffer so the stall watchdog can silence it
                // even if the render freezes before the next tick's registry refresh (PR-F).
                if (pbuf) AcBridge_AudioNoteAudibleBuffer(pbuf);
                r = g_origDispatch(self, edx, pan, gain);  // audible: initial/P5F direct path
            }
        } __finally { InterlockedDecrement(&g_inFlight); }
        return r;
    }

    // ---- #7255 scene-ambience gate hooks (scene_ambience_policy.h) ----
    // The ambient manager's three thiscall readers of the ambient gate, hooked only on a
    // client launched for a scene take. Each opens the gates across its own synchronous call
    // with the same depth-counted flip the entries use, so the play it reaches is admitted and
    // the gate is back to the player's value before the call returns (a preference Save can
    // never see it changed). All three return void; __fastcall stands in for __thiscall.
    typedef void(__fastcall* AmbientAddSoundFn)(void* self, void* edx, void* desc, void* pos);
    typedef void(__fastcall* AmbientSelfFn)(void* self, void* edx);
    AmbientAddSoundFn g_origAmbientAddSound = nullptr;
    AmbientSelfFn     g_origAmbientUseTime = nullptr;
    AmbientSelfFn     g_origAmbientUpdatePlayQueue = nullptr;
    volatile LONG g_ambientGateCalls = 0; // diagnostic: gate-hook calls since install

    void __fastcall HookedAmbientAddSound(void* self, void* edx, void* desc, void* pos) {
        InterlockedIncrement(&g_inFlight);
        InterlockedIncrement(&g_ambientGateCalls);
        __try {
            const bool opened = FlipGatesOpen();
            __try { g_origAmbientAddSound(self, edx, desc, pos); }
            __finally { if (opened) FlipGatesClose(); }
        } __finally { InterlockedDecrement(&g_inFlight); }
    }
    void __fastcall HookedAmbientUseTime(void* self, void* edx) {
        InterlockedIncrement(&g_inFlight);
        InterlockedIncrement(&g_ambientGateCalls);
        __try {
            const bool opened = FlipGatesOpen();
            __try { g_origAmbientUseTime(self, edx); }
            __finally { if (opened) FlipGatesClose(); }
        } __finally { InterlockedDecrement(&g_inFlight); }
    }
    void __fastcall HookedAmbientUpdatePlayQueue(void* self, void* edx) {
        InterlockedIncrement(&g_inFlight);
        InterlockedIncrement(&g_ambientGateCalls);
        __try {
            const bool opened = FlipGatesOpen();
            __try { g_origAmbientUpdatePlayQueue(self, edx); }
            __finally { if (opened) FlipGatesClose(); }
        } __finally { InterlockedDecrement(&g_inFlight); }
    }

    void* const DETOUR[N_MANAGED] = {
        (void*)&Hooked0, (void*)&Hooked1, (void*)&Hooked2, (void*)&Hooked3,
        (void*)&Hooked4, (void*)&Hooked5, (void*)&Hooked6, (void*)&Hooked7,
        (void*)&HookedDispatch,
        (void*)&HookedAmbientAddSound, (void*)&HookedAmbientUseTime,
        (void*)&HookedAmbientUpdatePlayQueue,
    };
    void** const ORIG[N_MANAGED] = {
        (void**)&g_orig0, (void**)&g_orig1, (void**)&g_orig2, (void**)&g_orig3,
        (void**)&g_orig4, (void**)&g_orig5, (void**)&g_orig6, (void**)&g_orig7,
        (void**)&g_origDispatch,
        (void**)&g_origAmbientAddSound, (void**)&g_origAmbientUseTime,
        (void**)&g_origAmbientUpdatePlayQueue,
    };

    void RemoveAll() {
        for (int i = 0; i < N_MANAGED; ++i) {
            if (g_addr[i]) { MH_RemoveHook(g_addr[i]); g_addr[i] = nullptr; }
        }
    }

    // The launch asked for scene ambience (AC_BRIDGE_SCENE_AMBIENCE=1 in this process's
    // environment, set per launch by launch_client scene_ambience=true).
    bool SceneAmbienceRequested() {
        char value[8] = { 0 };
        const DWORD length = GetEnvironmentVariableA(AC_BRIDGE_SCENE_AMBIENCE_ENV, value, sizeof(value));
        return length < sizeof(value) && AcSceneAmbience_Requested(value, length);
    }

    // Create the three gate hooks (not enabled: the render tick enables every created hook)
    // or none of them. Called only after the base nine were created. A prologue that is not
    // this build's, or a MinHook failure, installs none and says so loudly in the bridge log;
    // the base hooks are unaffected either way.
    void CreateSceneAmbienceHooks(uintptr_t base) {
        g_ambientDropped = false;
        g_ambientDisablePending = false;
        if (!SceneAmbienceRequested()) {
            return;
        }
        for (int k = 0; k < AC_AMBIENT_GATE_HOOK_COUNT; ++k) {
            const AcAmbientGateHookPoint& point = AC_AMBIENT_GATE_HOOKS[k];
            bool matches = false;
            __try {
                matches = AcSceneAmbience_PrologueMatches(
                    reinterpret_cast<const uint8_t*>(base + point.rva), point);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                matches = false;
            }
            if (!matches) {
                AcBridge_DiagLogf("[sound] SCENE AMBIENCE NOT INSTALLED: %s at rva 0x%x is not this "
                                  "build's code; no ambient gate hook installed", point.name, point.rva);
                return;
            }
        }
        for (int k = 0; k < AC_AMBIENT_GATE_HOOK_COUNT; ++k) {
            const int i = N_BASE + k;
            void* addr = reinterpret_cast<void*>(base + AC_AMBIENT_GATE_HOOKS[k].rva);
            if (MH_CreateHook(addr, DETOUR[i], ORIG[i]) != MH_OK) {
                for (int j = N_BASE; j < i; ++j) {
                    MH_RemoveHook(g_addr[j]);
                    g_addr[j] = nullptr;
                }
                AcBridge_DiagLogf("[sound] SCENE AMBIENCE NOT INSTALLED: MH_CreateHook failed at %s; "
                                  "no ambient gate hook installed", AC_AMBIENT_GATE_HOOKS[k].name);
                return;
            }
            g_addr[i] = addr;
        }
        AcBridge_DiagLog("[sound] scene ambience: ambient gate hooks created (scene take launch)");
    }
}

bool AcBridge_InstallSoundContextHooks() {
    if (g_installed) return true;
    HMODULE base = AcClientModule();
    if (!base) return false;
    // Arm the per-call gate flip (byte pointers to the four gate globals).
    for (int k = 0; k < 4; ++k)
        g_gate[k] = reinterpret_cast<volatile uint8_t*>(
            reinterpret_cast<uintptr_t>(base) + GATE_RVA[k]);
    // Arm the PR-D dispatch's read-only globals (voice ring + volume floor) and its local
    // capture ring. Init the CS once (survives reload; nothing frees it until process exit).
    g_ringCursor = reinterpret_cast<volatile uint32_t*>(
        reinterpret_cast<uintptr_t>(base) + RING_CURSOR_RVA);
    g_ringArray  = reinterpret_cast<const uint8_t*>(
        reinterpret_cast<uintptr_t>(base) + RING_ARRAY_RVA);
    g_gainFloor  = reinterpret_cast<volatile int32_t*>(
        reinterpret_cast<uintptr_t>(base) + GAIN_FLOOR_RVA);
    if (!g_dcsInit) { InitializeCriticalSection(&g_dcs); g_dcsInit = true; }
    EnterCriticalSection(&g_dcs); g_dhead = g_dcount = 0; LeaveCriticalSection(&g_dcs);
    InterlockedExchange(&g_capDropped, 0);
    // CREATE-ONLY here (trampolines allocated, NOT enabled), then let the render thread
    // perform the ENABLE via AcBridge_SoundHooksTick -- so the render thread is the SOLE
    // caller of MH_Enable/DisableHook for these hooks in every path. Publish "created but
    // disabled" and desired=enabled BEFORE g_created goes true, so the first tick that
    // sees g_created reconciles the enable (and never mistakes the initial state for
    // already-enabled).
    g_actualState = AC_SOUND_HOOKS_DISABLED;
    g_desiredDisabled = 0; // want enabled
    for (int i = 0; i < N_BASE; ++i) {
        // Indices 0..7 are the context entries (RVA[i]); index 8 is the dispatch.
        uint32_t rva = (i < 8) ? RVA[i] : DISPATCH_RVA;
        void* addr = reinterpret_cast<void*>(
            reinterpret_cast<uintptr_t>(base) + rva);
        if (MH_CreateHook(addr, DETOUR[i], ORIG[i]) != MH_OK) {
            RemoveAll(); // g_created still false -> none created is left; nothing enabled
            g_actualState = AC_SOUND_HOOKS_ENABLED; // reset to the neutral idle state
            return false;
        }
        g_addr[i] = addr;
    }
    CreateSceneAmbienceHooks(reinterpret_cast<uintptr_t>(base));
    g_created = true; // now the render tick will EnableAllChecked toward desired=enabled
    if (AcBridge_WaitSoundState(AC_SOUND_HOOKS_ENABLED, 2000) != AC_SOUND_HOOKS_ENABLED) {
        // The render thread could not enable them (MH_EnableHook failing). Quiesce and
        // free if it reports DISABLED, else RETAIN for the teardown reconcile.
        AcBridge_RequestSoundDisable();
        if (AcBridge_WaitSoundState(AC_SOUND_HOOKS_DISABLED, 2000) == AC_SOUND_HOOKS_DISABLED) {
            RemoveAll(); g_created = false;
        }
        g_installed = false;
        return false;
    }
    g_installed = true;
    return true;
}

// RENDER THREAD ONLY (from HookedEndScene, every tick). Reconciles the hooks toward the
// desired state with a CHECKED op, publishing AC_SOUND_HOOKS_DISABLED/ENABLED or _FAILED.
// A _FAILED state differs from the desired state, so the next tick RETRIES until it
// converges. Because this runs inside EndScene, a disable here proves quiescence. It is
// the ONLY caller of MH_Enable/DisableHook for these hooks, so nothing races it.
void AcBridge_SoundHooksTick() {
    if (!g_created) return;
    RetryAmbientGroupDisable();
    LONG want = g_desiredDisabled;
    LONG cur  = g_actualState;
    if (want == 1 && cur != AC_SOUND_HOOKS_DISABLED)
        InterlockedExchange(&g_actualState, DisableAllChecked() ? AC_SOUND_HOOKS_DISABLED : AC_SOUND_HOOKS_FAILED);
    else if (want == 0 && cur != AC_SOUND_HOOKS_ENABLED)
        InterlockedExchange(&g_actualState, EnableAllChecked() ? AC_SOUND_HOOKS_ENABLED : AC_SOUND_HOOKS_FAILED);
}

// Eject/inject thread: set the desired state. Only sets a flag -- the render thread does
// the MH_* op on its next tick, so a RequestSoundEnable during an in-progress disable
// simply changes the target the render converges to (no eject-thread MinHook op, hence
// no race). When NOTHING was created there is no render thread to converge the state, so
// publish the terminal state directly -- otherwise a WaitSoundState would spin to timeout
// on every unload of a create-failed (or never-installed) audio subsystem.
void AcBridge_RequestSoundDisable() {
    if (!g_created) { InterlockedExchange(&g_actualState, AC_SOUND_HOOKS_DISABLED); return; }
    InterlockedExchange(&g_desiredDisabled, 1);
}
void AcBridge_RequestSoundEnable() {
    if (!g_created) { InterlockedExchange(&g_actualState, AC_SOUND_HOOKS_ENABLED); return; }
    InterlockedExchange(&g_desiredDisabled, 0);
}

// Eject/inject thread: poll the achieved state until it equals `target` or timeout.
// Returns the achieved AcSoundHookState (the caller compares to target). No MH_* op.
int AcBridge_WaitSoundState(int target, uint32_t timeout_ms) {
    const uint32_t step = 2;
    uint32_t waited = 0;
    for (;;) {
        LONG s = g_actualState;
        if (s == target || waited >= timeout_ms) return (int)s;
        Sleep(step);
        waited += step;
    }
}

// Eject thread: free the nine trampolines (8 entries + the dispatch). Precondition
// (guaranteed by the present teardown): the reconcile reported DISABLED and the EndScene
// drain fence passed, so the render thread is not reconciling and not in a detour. No-op
// if nothing was created.
bool AcBridge_RemoveSoundContextHooks() {
    if (!g_created) return true;
    RemoveAll();
    g_created = false;
    g_installed = false;
    g_desiredDisabled = 0;
    g_actualState = AC_SOUND_HOOKS_ENABLED;
    // Drop any captured-but-undrained events; the hooks are gone, so nothing will drain them.
    if (g_dcsInit) {
        EnterCriticalSection(&g_dcs);
        g_dhead = g_dcount = 0;
        LeaveCriticalSection(&g_dcs);
        InterlockedExchange(&g_capDropped, 0);
    }
    return true;
}

bool AcBridge_SoundContextHooksInstalled() { return g_installed; }

const AcSoundContext* AcBridge_CurrentSoundContext() {
    if (t_depth == 0 || t_depth > STACK_MAX) return nullptr; // empty or overflowed
    return &t_stack[t_depth - 1];
}

uint32_t AcBridge_CurrentSoundContextDepth() { return t_depth; }

void AcBridge_GetSoundHookDiag(AcSoundHookDiag* out) {
    if (!out) return;
    for (int i = 0; i < 8; ++i) out->entry_hits[i] = (uint32_t)g_entryHits[i];
    out->total_entries = (uint32_t)g_totalEntries;
    out->max_depth     = (uint32_t)g_maxDepth;
    out->nested_hits   = (uint32_t)g_nestedHits;
    out->overflow_hits = (uint32_t)g_overflowHits;
    out->in_flight     = (uint32_t)g_inFlight;
    out->last_tid      = (uint32_t)g_lastTid;
}

// Bridge install (dllmain), before any producer starts. Re-baseline the shared sound-event
// ring with the 3-step RESET-FIRST ordering the protocol pins (the shared region survives a
// DLL reload with a stale nonzero epoch, so epoch=0 must invalidate it BEFORE seq/counters
// reset, and the new nonzero epoch publishes last). `epoch` is the per-install bridge epoch.
void AcBridge_ResetSoundEvents(AcSoundEvents* ring, uint32_t epoch) {
    if (!ring) return;
    ring->epoch = 0;                 // 1. invalidate the stale epoch first
    MemoryBarrier();
    ring->seq = 0;                   // 2. reset seq + the counters under epoch 0
    ring->dropped = 0;
    ring->backstop_count = 0;
    ring->nested_count = 0;
    ring->_pad = 0;
    MemoryBarrier();
    ring->epoch = epoch ? epoch : 1u; // 3. publish the new nonzero epoch last (0 is reserved)
}

// RENDER THREAD ONLY (present tick). Drain the local capture ring into shared AcSoundEvents:
// store the slot, MemoryBarrier, then bump seq (release order on x86; readers consume
// [last_seen, seq) and resync on lap). backstop/nested are cumulative; local-ring overflow
// folds into `dropped`. The bridge is the sole writer of this ring.
void AcBridge_PublishSoundEvents(AcSoundEvents* ring) {
    if (!g_dcsInit || !ring) return;
    EnterCriticalSection(&g_dcs);
    for (uint32_t i = 0; i < g_dcount; ++i) {
        const AcSoundEvent& ev = g_dbuf[(g_dhead + i) % DCAP];
        ring->events[ring->seq % AC_BRIDGE_MAX_SOUND_EVENTS] = ev;
        MemoryBarrier();
        ++ring->seq;
        if (ev.flags & AC_SOUND_BACKSTOP) ++ring->backstop_count;
        if (ev.flags & AC_SOUND_NESTED)   ++ring->nested_count;
    }
    g_dhead = g_dcount = 0;
    LONG dropped = InterlockedExchange(&g_capDropped, 0);
    if (dropped) ring->dropped += (uint32_t)dropped;
    LeaveCriticalSection(&g_dcs);
}

// RENDER THREAD ONLY (PR-F). Snapshot the live voice ring's DirectSound buffers for the
// retained-voice registry (sound_control.cpp). Reads all 16 SoundPlayingData slots at
// g_ringArray -- each slot's `buffer` (SoundBuf*) and, if non-null, its m_pBuf
// (IDirectSoundBuffer*) -- and writes up to `maxN` DISTINCT non-null buffers to out[].
// Sets *complete to true iff ALL 16 slots were scanned without a fault (a partial scan must
// NOT be treated as a complete drain). Same render thread as the funnel that mutates the
// ring, so the read is race-free; SEH-guarded so a transiently bad slot is non-fatal
// (leaving *complete false). Returns the count.
uint32_t AcBridge_SnapshotVoiceBuffers(void** out, uint32_t maxN, bool* complete) {
    if (complete) *complete = false;
    if (!out || !g_ringArray) return 0;
    uint32_t cnt = 0;
    __try {
        for (uint32_t s = 0; s < RING_COUNT && cnt < maxN; ++s) {
            const uint8_t* slot = g_ringArray + (size_t)s * RING_STRIDE;
            void* sb = *reinterpret_cast<void* const*>(slot);            // SoundPlayingData.buffer
            if (!sb) continue;
            void* pbuf = *reinterpret_cast<void* const*>(                // SoundBuf.m_pBuf
                reinterpret_cast<const uint8_t*>(sb) + SB_M_PBUF);
            if (!pbuf) continue;
            bool dup = false;
            for (uint32_t k = 0; k < cnt; ++k) if (out[k] == pbuf) { dup = true; break; }
            if (!dup) out[cnt++] = pbuf;
        }
        if (complete) *complete = true; // reached only if every slot read without faulting
    } __except (EXCEPTION_EXECUTE_HANDLER) { /* partial scan -> *complete stays false */ }
    return cnt;
}
