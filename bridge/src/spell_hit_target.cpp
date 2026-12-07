// spell_hit_target.cpp -- give your spell hit and kill lines the creature they landed on (v129, #2409),
// and record every handled play-script type for the v134 ring (#2345 S2; script_type_ring.h).
// The why and the pairing rule are in spell_hit_target.h.
//
//   SmartBox::HandlePlayScriptType 0x4520B0 (RVA 0x520B0) thiscall
//     (this; NetBlob* blob, uint32 object_id, PScriptType script, float speed) -> NetBlobProcessedStatus,
//     `ret 0x10` (re/offsets/chat.md "Spell hits and their projectiles"). ACE's GameMessageScript
//     (0xF755) lands here. Prologue `56 57 8B 7C 24 10 8B F1`, live-verified before hooking.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <string.h>

#include "MinHook.h"
#include "object_walk.h"
#include "script_type_ring.h"
#include "spell_hit_target.h"
#include "ui_events_hook.h"

namespace {
    const uint32_t HANDLE_PLAY_SCRIPT_TYPE_RVA = 0x520B0;
    const uint8_t HANDLE_PLAY_SCRIPT_TYPE_PROLOGUE[] = { 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x10, 0x8B, 0xF1 };

    using HandlePlayScriptTypeFn = uint32_t(__fastcall*)(void* self, void* edx, void* blob, uint32_t objectId,
                                                         int32_t scriptType, float speed);
    HandlePlayScriptTypeFn g_originalHandlePlayScriptType = nullptr;
    void* g_handlePlayScriptTypeTarget = nullptr;
    volatile LONG g_detourDepth = 0;
    // The thread seen in the detour (the client's main thread, which also runs EndScene), and whether
    // any other ever was: the parked removal trusts only the render thread (system text's rule).
    volatile LONG g_detourThreadId = 0;
    volatile LONG g_bForeignThreadSeen = 0;

    CRITICAL_SECTION g_pendingLock;
    bool g_bPendingLockReady = false;
    AcSpellHitTarget::PendingQueue g_pending;
    // Scratch for one explosion's candidates (client main thread, under g_pendingLock).
    AcSpellHitTarget::Candidate g_candidates[64];

    bool PrologueMatches(uintptr_t address) {
        __try {
            return memcmp(reinterpret_cast<const void*>(address), HANDLE_PLAY_SCRIPT_TYPE_PROLOGUE,
                          sizeof(HANDLE_PLAY_SCRIPT_TYPE_PROLOGUE)) == 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    // v134 (#2345 S2): every script the client handled, for the shared play-script-type ring. Under
    // g_pendingLock (the detour and the publish tick are both on the client's main thread).
    AcScriptTypeRing::Capture g_scriptTypes;

    AcSpellHitTarget::RecentExplosions g_recentExplosions;
    AcSpellHitTarget::LaunchedProjectiles g_launched;

    // The squared horizontal distance from a point to the nearest creature other than you (last walk).
    float NearestOtherCreatureSquaredUnguarded(const AcSpellHitTarget::Point& at) {
        float nearest = 1.0e12f;
        uint32_t objectCount = 0;
        const AcObject* objects = AcBridge_LastGatheredObjects(&objectCount);
        for (uint32_t index = 0; objects && index < objectCount; ++index) {
            if (!(objects[index].flags & AC_OBJ_IS_CREATURE) || (objects[index].flags & AC_OBJ_IS_PLAYER)) {
                continue;
            }
            const float squared = AcSpellHitTarget::HorizontalSquared(
                at, AcSpellHitTarget::WorldPoint(objects[index].cell_id, objects[index].origin));
            nearest = squared < nearest ? squared : nearest;
        }
        return nearest;
    }

    // You, from the last world walk.
    bool FindCasterUnguarded(AcSpellHitTarget::Point* OutAt) {
        uint32_t objectCount = 0;
        const AcObject* objects = AcBridge_LastGatheredObjects(&objectCount);
        for (uint32_t index = 0; objects && index < objectCount; ++index) {
            if (objects[index].flags & AC_OBJ_IS_PLAYER) {
                *OutAt = AcSpellHitTarget::WorldPoint(objects[index].cell_id, objects[index].origin);
                return true;
            }
        }
        return false;
    }

    // A projectile's Launch: note it as yours when it was made beside you. The object is read live (it
    // is newer than the last walk); a Launch replayed after its object arrived is read again.
    void OnLaunch(uint32_t projectileId) {
        uint32_t cell = 0;
        AcVec3 origin{};
        if (!AcBridge_ReadObjectPosition(projectileId, &cell, &origin)) {
            return;
        }
        const AcSpellHitTarget::Point launch = AcSpellHitTarget::WorldPoint(cell, origin);
        AcSpellHitTarget::Point caster;
        bool bHaveCaster = false;
        float nearestOtherSquared = 0.0f;
        __try {
            bHaveCaster = FindCasterUnguarded(&caster);
            nearestOtherSquared = NearestOtherCreatureSquaredUnguarded(launch);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            bHaveCaster = false;
        }
        if (!bHaveCaster || !AcSpellHitTarget::IsOwnLaunch(launch, caster, nearestOtherSquared)) {
            return;
        }
        EnterCriticalSection(&g_pendingLock);
        g_launched.Add(projectileId, GetTickCount());
        LeaveCriticalSection(&g_pendingLock);
    }

    // Where the projectile stands now (read live: the walk saw a fast bolt a frame back, far enough
    // to land beside the wrong one of a packed group), led on along the line from you (LeadPoint).
    bool FindProjectileUnguarded(uint32_t projectileId, AcSpellHitTarget::Point* OutAt) {
        uint32_t cell = 0;
        AcVec3 origin{};
        if (!AcBridge_ReadObjectPosition(projectileId, &cell, &origin)) {
            return false;
        }
        *OutAt = AcSpellHitTarget::WorldPoint(cell, origin);
        AcSpellHitTarget::Point caster;
        if (FindCasterUnguarded(&caster)) {
            *OutAt = AcSpellHitTarget::LeadPoint(*OutAt, caster);
        }
        return true;
    }

    // The named creatures within reach of an explosion, into g_candidates.
    uint32_t GatherAroundUnguarded(const AcSpellHitTarget::Point& explosion) {
        uint32_t count = 0;
        uint32_t objectCount = 0;
        const AcObject* objects = AcBridge_LastGatheredObjects(&objectCount);
        const uint32_t capacity = sizeof(g_candidates) / sizeof(g_candidates[0]);
        for (uint32_t index = 0; objects && index < objectCount && count < capacity; ++index) {
            const AcObject& object = objects[index];
            if (!(object.flags & AC_OBJ_IS_CREATURE) || (object.flags & AC_OBJ_IS_PLAYER)) {
                continue;
            }
            const AcSpellHitTarget::Point at = AcSpellHitTarget::WorldPoint(object.cell_id, object.origin);
            if (!AcSpellHitTarget::IsWithinReach(explosion, at)) {
                continue;
            }
            AcSpellHitTarget::Candidate& candidate = g_candidates[count];
            candidate = AcSpellHitTarget::Candidate{};
            if (AcBridge_ReadWeenieName(object.object_id, 0u, nullptr, candidate.Name, AC_UI_NAME_MAX)
                != AC_WEENIE_READ_OK || !candidate.Name[0]) {
                continue;
            }
            candidate.Iid = object.object_id;
            candidate.At = at;
            ++count;
        }
        return count;
    }

    // Guarded so a fault (an object table torn by a reload) resolves nothing and never leaves the
    // pending lock held: the waiting line then publishes by name when due.
    bool FindProjectile(uint32_t projectileId, AcSpellHitTarget::Point* OutAt) {
        __try {
            return FindProjectileUnguarded(projectileId, OutAt);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    uint32_t GatherAround(const AcSpellHitTarget::Point& explosion) {
        __try {
            return GatherAroundUnguarded(explosion);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return 0;
        }
    }

    void OnExplode(uint32_t projectileId) {
        if (!g_bPendingLockReady) {
            return;
        }
        EnterCriticalSection(&g_pendingLock);
        AcSpellHitTarget::Point explosion;
        // Only your own projectile names your line's creature.
        if (g_launched.Take(projectileId, GetTickCount()) && FindProjectile(projectileId, &explosion)) {
            AcUiEvent resolved{};
            const uint32_t candidateCount = g_pending.Count() != 0 ? GatherAround(explosion) : 0u;
            if (candidateCount != 0 &&
                AcSpellHitTarget::ResolveExplosion(g_pending, explosion, g_candidates, candidateCount, &resolved)) {
                AcBridge_PushUiEvent(&resolved);
            } else {
                g_recentExplosions.Add(explosion, GetTickCount());
            }
        }
        LeaveCriticalSection(&g_pendingLock);
    }

    // A line that lands after its projectile's Explode: the nearest young unclaimed explosion with a
    // creature of its name in reach. Under g_pendingLock.
    bool ResolveFromRecent(AcUiEvent* record, uint32_t nowMs) {
        uint32_t bestSlot = 0;
        uint32_t bestIid = 0;
        float bestSquared = 0.0f;
        for (uint32_t slot = 0; slot < AcSpellHitTarget::RecentExplosions::CAPACITY; ++slot) {
            if (!g_recentExplosions.IsLive(slot, nowMs)) {
                continue;
            }
            const AcSpellHitTarget::Point& explosion = g_recentExplosions.At(slot);
            const uint32_t candidateCount = GatherAround(explosion);
            float squared = 0.0f;
            const uint32_t iid = AcSpellHitTarget::NearestFor(*record, explosion, g_candidates, candidateCount, &squared);
            if (iid != 0 && (bestIid == 0 || squared < bestSquared)) {
                bestSlot = slot;
                bestIid = iid;
                bestSquared = squared;
            }
        }
        if (bestIid == 0) {
            return false;
        }
        g_recentExplosions.Take(bestSlot);
        record->u.combat.other_iid = bestIid;
        return true;
    }

    uint32_t __fastcall HookedHandlePlayScriptType(void* self, void* edx, void* blob, uint32_t objectId,
                                                   int32_t scriptType, float speed) {
        InterlockedIncrement(&g_detourDepth);
        const LONG thread = static_cast<LONG>(GetCurrentThreadId());
        const LONG seen = InterlockedCompareExchange(&g_detourThreadId, thread, 0);
        if (seen != 0 && seen != thread) {
            InterlockedExchange(&g_bForeignThreadSeen, 1);
        }
        // The line comes first and its projectile's Explode right after, so the object is resolved
        // before the client plays (and may later destroy) it.
        if (g_bPendingLockReady) {
            if (scriptType == AcSpellHitTarget::PLAY_SCRIPT_LAUNCH) {
                OnLaunch(objectId);
            } else if (scriptType == AcSpellHitTarget::PLAY_SCRIPT_EXPLODE) {
                OnExplode(objectId);
            }
        }
        const uint32_t result = g_originalHandlePlayScriptType(self, edx, blob, objectId, scriptType, speed);
        // v134: what the client handled, after it did; a QUEUED return comes through again once its
        // object exists, and only that call is recorded.
        if (g_bPendingLockReady && AcScriptTypeRing::ShouldRecord(result, objectId)) {
            AcScriptTypeEvent event{};
            event.object_id = objectId;
            event.script_type = static_cast<uint32_t>(scriptType);
            event.speed = speed;
            event.client_ms = GetTickCount();
            EnterCriticalSection(&g_pendingLock);
            g_scriptTypes.Add(event);
            LeaveCriticalSection(&g_pendingLock);
        }
        InterlockedDecrement(&g_detourDepth);
        return result;
    }
}

bool AcBridge_InstallSpellHitTargetHook() {
    if (g_handlePlayScriptTypeTarget) {
        return true;
    }
    HMODULE module = AcClientModule();
    if (!module) {
        return false;
    }
    if (!g_bPendingLockReady) {
        InitializeCriticalSection(&g_pendingLock);
        g_bPendingLockReady = true;
    }
    const uintptr_t address = reinterpret_cast<uintptr_t>(module) + HANDLE_PLAY_SCRIPT_TYPE_RVA;
    // A stale address would run on every script the server plays, so a mismatch hooks nothing: spell
    // lines then publish by name, as before v129.
    if (!PrologueMatches(address)) {
        OutputDebugStringA("acbridge: HandlePlayScriptType prologue mismatch; spell hits not resolved\n");
        return false;
    }
    void* target = reinterpret_cast<void*>(address);
    if (MH_CreateHook(target, reinterpret_cast<LPVOID>(&HookedHandlePlayScriptType),
                      reinterpret_cast<LPVOID*>(&g_originalHandlePlayScriptType)) != MH_OK) {
        return false;
    }
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        return false;
    }
    g_handlePlayScriptTypeTarget = target;
    return true;
}

bool AcBridge_IsSpellHitTargetHookInstalled() {
    return g_handlePlayScriptTypeTarget != nullptr;
}

bool AcBridge_RemoveSpellHitTargetHook(uint32_t renderThreadId) {
    if (g_handlePlayScriptTypeTarget) {
        // Under the park the render thread sleeps inside EndScene, so it is outside this detour; any
        // other thread could be mid-entry, unseen by the depth count, so one ever seen refuses.
        const LONG seen = InterlockedCompareExchange(&g_detourThreadId, 0, 0);
        if (renderThreadId == 0u || InterlockedCompareExchange(&g_detourDepth, 0, 0) != 0 ||
            InterlockedCompareExchange(&g_bForeignThreadSeen, 0, 0) != 0 ||
            (seen != 0 && seen != static_cast<LONG>(renderThreadId))) {
            return false;
        }
        const MH_STATUS removed = MH_RemoveHook(g_handlePlayScriptTypeTarget);
        if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) {
            return false;
        }
        g_handlePlayScriptTypeTarget = nullptr;
    }
    AcBridge_FlushSpellHits(true);
    if (g_bPendingLockReady) {
        EnterCriticalSection(&g_pendingLock);
        g_scriptTypes.Clear();
        LeaveCriticalSection(&g_pendingLock);
    }
    return true;
}

void AcBridge_PublishScriptTypeEvents(AcScriptTypeEvents* ring) {
    if (!ring || !g_bPendingLockReady) {
        return;
    }
    EnterCriticalSection(&g_pendingLock);
    g_scriptTypes.PublishInto(*ring, []() { MemoryBarrier(); });
    LeaveCriticalSection(&g_pendingLock);
}

void AcBridge_QueueSpellHit(const AcUiEvent& record) {
    if (!g_handlePlayScriptTypeTarget || !g_bPendingLockReady) {
        AcBridge_PushUiEvent(&record);
        return;
    }
    EnterCriticalSection(&g_pendingLock);
    const uint32_t nowMs = GetTickCount();
    AcUiEvent resolved = record;
    if (ResolveFromRecent(&resolved, nowMs) || !g_pending.Add(record, nowMs)) {
        AcBridge_PushUiEvent(&resolved);
    }
    LeaveCriticalSection(&g_pendingLock);
}

void AcBridge_FlushSpellHits(bool bAll) {
    if (!g_bPendingLockReady) {
        return;
    }
    EnterCriticalSection(&g_pendingLock);
    const uint32_t nowMs = GetTickCount();
    uint32_t index = 0;
    while (index < g_pending.Count()) {
        if (bAll || g_pending.IsDue(index, nowMs)) {
            AcBridge_PushUiEvent(&g_pending.At(index));
            g_pending.RemoveAt(index);
        } else {
            ++index;
        }
    }
    LeaveCriticalSection(&g_pendingLock);
}
