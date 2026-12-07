// texmap_hook.cpp -- capture per-object runtime texture-map overrides.
//
// AC customizes a SHARED base model per instance by calling
// CPhysicsPart::SetTextureMap(old_tex, new_tex) from the server's ObjDesc -- e.g. a
// generic shop-sign board (setup 0x02000290) becomes "Fispur's Foodstuffs", or a
// base tunic gets a dyed clothing variant. The base setup_id is unchanged; only
// SurfaceTexture (0x05......) ids differ. We inline-hook SetTextureMap, record
// (object_id -> old_tex -> new_tex), and the publish path mirrors them so the UE
// side can rebind the matching material's texture. Without this, every instance of
// a shared setup renders identically (the generic base art).
//
// Live-verified on the 2015 build:
//   * CPhysicsPart::SetTextureMap @ VA 0x0050E900 (RVA 0x10E900; exe has no ASLR).
//     thiscall (ecx=part, stack: old_tex, new_tex) returning int.
//   * CPhysicsPart.physobj @ +224 -> CPhysicsObj; object id @ +8 (HashBaseData).
//   * A SetTextureMap hook across a portal round-trip caught Fispur's Foodstuffs
//     mapping its base 0x0500136F -> 0x05000EF2 (bread+garland texture 0x06005010).
// See re/offsets/ and re/chorizite/physics-objects.md (CPhysicsPart layout).

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <unordered_map>
#include <unordered_set>
#include "MinHook.h"
#include "texmap_hook.h"
#include "present_hook.h"

namespace {
    const uint32_t SETTEXMAP_RVA = 0x10E900; // CPhysicsPart::SetTextureMap (VA 0x50E900)
    const uint32_t PART_PHYSOBJ  = 224;      // CPhysicsPart.physobj (-> CPhysicsObj)
    const uint32_t PHYSOBJ_ID    = 8;        // CPhysicsObj id (HashBaseData N_ID)
    // CPartArray::DoObjDescChanges (VA 0x519D40): thiscall (ecx=CPartArray, stack: ObjDesc*),
    // returns int, RET 4. Every world-object appearance apply runs through it -- object creation
    // (CPhysicsObj::DoObjDescChanges) and the server's ObjDescEvent (SmartBox::UpdateVisualDesc ->
    // ACCObjectMaint::SetVisualDesc -> DoObjDescChangesFromDefault). It re-sets the gfx of every part
    // the ObjDesc swaps (rebuilding its surfaces) and replays the ObjDesc's whole texture-map list, so
    // what this hook recorded before it is history, not the object's state. A part the ObjDesc does
    // not swap keeps its surfaces; any remap still on it is published from the per-frame
    // composed-surface diff object_walk.cpp merges ahead of this set. Live-verified
    // (re/tools/frida/objdesc_apply_probe.js): an equip reached it for the player, owner +4 -> id +8
    // == 0x50000034, on the SetTextureMap thread.
    const uint32_t DO_OBJDESC_CHANGES_RVA = 0x119D40;
    const uint8_t  DO_OBJDESC_CHANGES_SIG[] = { 0x53, 0x56, 0x8B, 0x74, 0x24, 0x0C, 0x57, 0x8B, 0xF9 };
    const uint32_t PARTARRAY_OWNER = 4;      // CPartArray.owner (-> CPhysicsObj)

    CRITICAL_SECTION g_cs;
    bool  g_csInit = false;
    void* g_fn = nullptr;
    void* g_applyFn = nullptr;

    // object_id -> (old_tex -> new_tex). Keyed by object id (stable across part
    // reallocation; an object's recreation re-applies the same mapping, overwriting).
    std::unordered_map<uint32_t, std::unordered_map<uint32_t, uint32_t>> g_reg;
    volatile LONG g_activeDepth = 0;
    volatile LONG g_lastThreadId = 0;
    volatile LONG g_foreignThreadSeen = 0;
    volatile LONG g_unattributedThreadId = 0;

    typedef int(__fastcall* SetTexMapFn)(void* self, void* edx, uint32_t oldTex, uint32_t newTex);
    SetTexMapFn g_orig = nullptr;
    typedef int(__fastcall* DoObjDescChangesFn)(void* self, void* edx, void* objDesc);
    DoObjDescChangesFn g_applyOrig = nullptr;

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

    // Resolve the owning object id from a CPhysicsPart (faultable -> guarded).
    // Returns 0 if the part isn't linked to its object yet or the read faults.
    uint32_t OwnerId(void* part) {
        __try {
            uintptr_t physobj = *reinterpret_cast<uint32_t*>(
                reinterpret_cast<uintptr_t>(part) + PART_PHYSOBJ);
            if (!physobj) return 0;
            return *reinterpret_cast<uint32_t*>(physobj + PHYSOBJ_ID);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
    }

    int __fastcall HookedSetTextureMap(void* self, void* edx, uint32_t oldTex, uint32_t newTex) {
        int result = 0;
        bool registryLocked = false;
        EnterDetour();
        __try {
            // Only mirror SurfaceTexture (0x05) swaps that ACTUALLY change the texture.
            // The client re-applies the full texture list on (re)creation, including many
            // identity maps (old == new) that carry no customization -- skip those so the
            // published override set is just the real per-instance re-skins.
            if (oldTex != newTex && (oldTex >> 24) == 0x05 && (newTex >> 24) == 0x05) {
                uint32_t id = OwnerId(self);
                if (id >= 0x10000000) { // a real object GUID (not 0 / not a sentinel)
                    EnterCriticalSection(&g_cs);
                    registryLocked = true;
                    g_reg[id][oldTex] = newTex;
                    registryLocked = false;
                    LeaveCriticalSection(&g_cs);
                }
            }
            SetTexMapFn original = g_orig;
            if (original) result = original(self, edx, oldTex, newTex);
        } __finally {
            if (registryLocked) LeaveCriticalSection(&g_cs);
            LeaveDetour();
        }
        return result;
    }

    // The owning object id of a CPartArray (faultable -> guarded); 0 when unlinked or unreadable.
    uint32_t PartArrayOwnerId(void* partArray) {
        __try {
            uintptr_t physobj = *reinterpret_cast<uint32_t*>(
                reinterpret_cast<uintptr_t>(partArray) + PARTARRAY_OWNER);
            if (!physobj) return 0;
            return *reinterpret_cast<uint32_t*>(physobj + PHYSOBJ_ID);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
    }

    // An appearance apply starts the object's texture remaps from scratch: drop what was recorded
    // for it, and the SetTextureMap calls inside the apply record the current set. Without this a
    // remap the new ObjDesc no longer carries (armor taken off) stayed published, and the mirror
    // kept drawing the armor's textures on the bare parts.
    int __fastcall HookedDoObjDescChanges(void* self, void* edx, void* objDesc) {
        int result = 0;
        bool registryLocked = false;
        EnterDetour();
        __try {
            const uint32_t id = PartArrayOwnerId(self);
            if (id >= 0x10000000) {
                EnterCriticalSection(&g_cs);
                registryLocked = true;
                g_reg.erase(id);
                registryLocked = false;
                LeaveCriticalSection(&g_cs);
            }
            DoObjDescChangesFn original = g_applyOrig;
            if (original) result = original(self, edx, objDesc);
        } __finally {
            if (registryLocked) LeaveCriticalSection(&g_cs);
            LeaveDetour();
        }
        return result;
    }

    bool PrologueMatches(const uint8_t* target, const uint8_t* sig, size_t size) {
        __try {
            for (size_t i = 0; i < size; ++i) {
                if (target[i] != sig[i]) return false;
            }
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    // Best effort: without it the registry keeps the old behaviour (stale remaps until despawn).
    void InstallApplyResetHook(HMODULE base) {
        uint8_t* target = reinterpret_cast<uint8_t*>(base) + DO_OBJDESC_CHANGES_RVA;
        if (!PrologueMatches(target, DO_OBJDESC_CHANGES_SIG, sizeof(DO_OBJDESC_CHANGES_SIG))) {
            return; // prologue drifted -> hook nothing
        }
        if (MH_CreateHook(target, reinterpret_cast<LPVOID>(&HookedDoObjDescChanges),
                          reinterpret_cast<LPVOID*>(&g_applyOrig)) != MH_OK) {
            g_applyOrig = nullptr;
            return;
        }
        if (MH_EnableHook(target) != MH_OK) {
            MH_RemoveHook(target);
            g_applyOrig = nullptr;
            return;
        }
        g_applyFn = target;
    }
}

bool AcBridge_InstallTexMapHook() {
    HMODULE base = AcClientModule();
    if (!base) return false;
    if (!g_csInit) { InitializeCriticalSection(&g_cs); g_csInit = true; }
    g_fn = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(base) + SETTEXMAP_RVA);
    if (MH_CreateHook(g_fn, &HookedSetTextureMap,
                      reinterpret_cast<LPVOID*>(&g_orig)) != MH_OK) {
        g_fn = nullptr;
        return false;
    }
    if (MH_EnableHook(g_fn) != MH_OK) {
        MH_RemoveHook(g_fn);
        g_fn = nullptr;
        return false;
    }
    InstallApplyResetHook(base);
    return true;
}

bool AcBridge_RemoveTexMapHook(uint32_t renderThreadId) {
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
    // Both detours share the depth and thread accounting above, so the gate covers the apply
    // hook too. Remove it first: it calls into SetTextureMap, never the other way round.
    if (g_applyFn) {
        const MH_STATUS applyRemoved = MH_RemoveHook(g_applyFn);
        if (applyRemoved != MH_OK && applyRemoved != MH_ERROR_NOT_CREATED) return false;
        g_applyFn = nullptr;
        g_applyOrig = nullptr;
    }
    const MH_STATUS removed = MH_RemoveHook(g_fn);
    if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) {
        // A refused removal leaves this leaf installed and the unload table does not re-arm it,
        // so put the apply hook back rather than run on without the reset.
        if (HMODULE base = AcClientModule()) InstallApplyResetHook(base);
        return false;
    }
    g_fn = nullptr;
    g_orig = nullptr;
    if (g_csInit) {
        EnterCriticalSection(&g_cs);
        g_reg.clear();
        LeaveCriticalSection(&g_cs);
    }
    return true;
}

uint32_t AcBridge_GatherOverrides(const uint32_t* liveIds, uint32_t liveCount,
                                  AcTextureOverride* out, uint32_t cap, int* truncated) {
    if (truncated) *truncated = 0;
    if (!g_csInit || !out || cap == 0) return 0;

    uint32_t n = 0;
    EnterCriticalSection(&g_cs);
    std::unordered_set<uint32_t> live(liveIds, liveIds + liveCount);
    for (auto it = g_reg.begin(); it != g_reg.end(); ) {
        if (live.find(it->first) == live.end()) { it = g_reg.erase(it); continue; } // prune despawned
        for (const auto& kv : it->second) {
            if (n >= cap) { if (truncated) *truncated = 1; break; }
            out[n].object_id = it->first;
            out[n].old_tex   = kv.first;
            out[n].new_tex   = kv.second;
            ++n;
        }
        if (truncated && *truncated) break; // cap hit; resume pruning next frame
        ++it;
    }
    LeaveCriticalSection(&g_cs);
    return n;
}
