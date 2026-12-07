// playscript_hook.cpp -- capture scripted-effect plays (protocol v20).
//
// The client fires every transient particle effect -- spell cast flash, projectile
// trail, impact burst, torch flicker -- by playing a PhysicsScript (0x33 DID) on a
// CPhysicsObj. Both public entry points funnel through one internal:
//   * CPhysicsObj::play_script(IDClass)       RVA 0x111800 (thin wrapper)
//   * CPhysicsObj::play_script(PScriptType,f) RVA 0x113D60 (script-table resolve)
//   * CPhysicsObj::play_script_internal       RVA 0x1117A0 (hook target)
// Live-verified 2026-07-06 with re/tools/frida/ac_playscript_probe.py: town torches
// re-fire 0x330006DA on 0x7....... iids through this exact address; thiscall with
// the script DID as the single stack arg; object id at this+8 (HashBaseData N_ID,
// same offset the object walk uses).
//
// Capture side (game thread) appends to a small local ring under a critical
// section; the publish tick (render thread) drains it into the shared
// AcScriptEvents ring, store-then-bump-seq per the protocol's sync contract.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include "MinHook.h"
#include "playscript_hook.h"
#include "present_hook.h"

namespace {
    const uint32_t PLAYSCRIPT_INTERNAL_RVA = 0x1117A0; // CPhysicsObj::play_script_internal
    const uint32_t PHYSOBJ_ID = 8;                     // CPhysicsObj id (HashBaseData N_ID)

    CRITICAL_SECTION g_cs;
    bool  g_csInit = false;
    void* g_fn = nullptr;

    // Local capture ring (bounded; drops oldest under burst -- fire-and-forget VFX).
    const uint32_t CAP = 256;
    AcScriptEvent g_buf[CAP];
    uint32_t g_head = 0, g_count = 0;
    volatile LONG g_activeDepth = 0;
    volatile LONG g_lastThreadId = 0;
    volatile LONG g_foreignThreadSeen = 0;
    volatile LONG g_unattributedThreadId = 0;

    typedef int(__fastcall* PlayScriptFn)(void* self, void* edx, uint32_t scriptId);
    PlayScriptFn g_orig = nullptr;

    void EnterDetour() {
        InterlockedIncrement(&g_activeDepth);
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        InterlockedExchange(&g_lastThreadId, tid);
        const DWORD renderTid = AcBridge_GetRenderThreadId();
        if (renderTid == 0u) {
            const LONG first = InterlockedCompareExchange(&g_unattributedThreadId, tid, 0);
            if (first != 0 && first != tid)
                InterlockedExchange(&g_foreignThreadSeen, 1);
        } else if (tid != static_cast<LONG>(renderTid)) {
            InterlockedExchange(&g_foreignThreadSeen, 1);
        }
    }

    void LeaveDetour() { InterlockedDecrement(&g_activeDepth); }

    int __fastcall HookedPlayScript(void* self, void* edx, uint32_t scriptId) {
        int result = 0;
        EnterDetour();
        __try {
            if ((scriptId >> 24) == 0x33) {
                uint32_t id = 0;
                __try {
                    id = *reinterpret_cast<uint32_t*>(
                        reinterpret_cast<uintptr_t>(self) + PHYSOBJ_ID);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    id = 0;
                }
                // Coarse gate: drop id=0 / low-range sentinels the probe observed on UI/ambient
                // objects. Deliberately LOOSER than "dynamic guids start at 0x50000000" -- world
                // fixtures (0x7......., e.g. torches) legitimately play scripts too, and anything
                // unmirrored is dropped reader-side by FindMirroredActor anyway.
                if (id >= 0x10000000) {
                    EnterCriticalSection(&g_cs);
                    g_buf[(g_head + g_count) % CAP] = { id, scriptId };
                    if (g_count < CAP) ++g_count; else g_head = (g_head + 1) % CAP;
                    LeaveCriticalSection(&g_cs);
                }
            }
            PlayScriptFn original = g_orig;
            if (original) result = original(self, edx, scriptId);
        } __finally {
            LeaveDetour();
        }
        return result;
    }
}

bool AcBridge_InstallPlayScriptHook() {
    HMODULE base = AcClientModule();
    if (!base) return false;
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    g_fn = reinterpret_cast<void*>(
        reinterpret_cast<uintptr_t>(base) + PLAYSCRIPT_INTERNAL_RVA);
    if (MH_CreateHook(g_fn, &HookedPlayScript,
                      reinterpret_cast<LPVOID*>(&g_orig)) != MH_OK) {
        g_fn = nullptr;
        return false;
    }
    if (MH_EnableHook(g_fn) != MH_OK) {
        MH_RemoveHook(g_fn);
        g_fn = nullptr;
        return false;
    }
    return true;
}

bool AcBridge_RemovePlayScriptHook(uint32_t renderThreadId) {
    if (!g_fn) return true;
    const LONG lastTid = InterlockedCompareExchange(&g_lastThreadId, 0, 0);
    const LONG unattributedTid = InterlockedCompareExchange(&g_unattributedThreadId, 0, 0);
    if (renderThreadId == 0u ||
        InterlockedCompareExchange(&g_activeDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_foreignThreadSeen, 0, 0) != 0 ||
        (unattributedTid != 0 && unattributedTid != static_cast<LONG>(renderThreadId)) ||
        (lastTid != 0 && lastTid != static_cast<LONG>(renderThreadId))) {
        return false;
    }
    const MH_STATUS removed = MH_RemoveHook(g_fn);
    if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) return false;
    g_fn = nullptr;
    g_orig = nullptr;
    if (g_csInit) {
        EnterCriticalSection(&g_cs);
        g_head = g_count = 0;
        LeaveCriticalSection(&g_cs);
    }
    return true;
}

void AcBridge_PublishScriptEvents(AcScriptEvents* ring) {
    if (!g_csInit || !ring) return;
    EnterCriticalSection(&g_cs);
    for (uint32_t i = 0; i < g_count; ++i) {
        const AcScriptEvent& ev = g_buf[(g_head + i) % CAP];
        // Store the slot first, THEN publish it with the seq bump (release order on
        // x86 stores; readers consume [last_seen, seq) and resync on lap).
        ring->events[ring->seq % AC_BRIDGE_MAX_SCRIPT_EVENTS] = ev;
        MemoryBarrier();
        ++ring->seq;
    }
    g_head = g_count = 0;
    LeaveCriticalSection(&g_cs);
}
