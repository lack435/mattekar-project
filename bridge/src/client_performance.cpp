// client_performance.cpp -- persistence-safe hidden retail landscape reduction.

#include <windows.h>
#include "client_module.h"
#include <stdint.h>
#include <stdio.h>

#include "MinHook.h"
#include "client_performance.h"
#include "client_performance_policy.h"
#include "window_hide.h"
#include "unload_diag.h"
#include "diag_log.h"

namespace {
    // 2015 retail acclient.exe, fixed image base. Every executable target is
    // signature-checked before MinHook touches it.
    const uint32_t SET_MID_RADIUS_RVA = 0x531C0u; // SmartBox::set_mid_radius @ 0x4531C0
    const uint32_t SMARTBOX_GLOBAL_RVA = 0x43DA58u; // SmartBox* @ 0x83DA58
    const uint32_t LANDSCAPE_PREF_RVA = 0x41FFB4u; // Render.LandscapeDrawDistance
    const uint32_t TEXTURE_PREF_RVA = 0x41FFA8u; // Render.LandscapeTextureDetail (read only)
    const uint32_t TEXTURE_QUALITY_RVA = 0x446774u; // derived TexMerge quality, not persisted
    const uint32_t REGION_GLOBAL_RVA = 0x44247Cu; // CRegion* @ 0x84247C
    const uint32_t MIN_TEXTURE_SIZE_RVA = 0x41F928u;
    const uint32_t MAKE_TERRAIN_SURFACE_RVA = 0x105410u; // TexMerge::MakeNewSurface
    const uint32_t USE_TEXTURE_MAP_RVA = 0x137090u; // CSurface::UseTextureMap
    const uint32_t RELEASE_SURFACE_RVA = 0x136C10u; // CSurface::releaseCustomSurface

    const size_t SMARTBOX_VIEWER_CELL_OFFSET = 0x0Cu; // viewer(Position)@+8 -> objcell_id
    const size_t SMARTBOX_CELL_MANAGER_OFFSET = 0xA4u;
    const size_t SMARTBOX_LSCAPE_OFFSET = 0xB0u;
    const size_t CELLMANAGER_BLOCKING_OFFSET = 0x18u;
    const size_t LSCAPE_RADIUS_OFFSET = 0x00u;
    const size_t LSCAPE_WIDTH_OFFSET = 0x04u;
    const size_t LSCAPE_BLOCKS_OFFSET = 0x08u;

    const uint8_t SET_MID_RADIUS_SIG[] = {
        0x53, 0x56, 0x8B, 0xF1, 0x8B, 0x8E, 0xA4, 0x00, 0x00, 0x00
    };
    const uint8_t MAKE_TERRAIN_SURFACE_SIG[] = {
        0x55, 0x8B, 0xE9, 0x8B, 0x0D, 0x74, 0x67, 0x84, 0x00
    };
    const uint8_t USE_TEXTURE_MAP_SIG[] = {
        0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x20, 0x85, 0xC0
    };
    const uint8_t RELEASE_SURFACE_SIG[] = {
        0x8B, 0x4C, 0x24, 0x04, 0x8B, 0x01, 0xFF, 0x60, 0x14
    };

    using MakeTerrainSurfaceFn = void*(__thiscall*)(void*, uint32_t, uint32_t);
    using UseTextureMapFn = int(__thiscall*)(void*, void*, uint32_t);
    using ReleaseSurfaceFn = void(__cdecl*)(void*);
    MakeTerrainSurfaceFn g_MakeTerrainSurface = nullptr;
    UseTextureMapFn g_UseTextureMap = nullptr;
    ReleaseSurfaceFn g_ReleaseSurface = nullptr;
    volatile LONG g_LowTexturesApplied = 0;
    bool g_bTextureRefreshPending = false;
    uintptr_t g_TextureCacheIdentity = 0u;
    uintptr_t g_TextureArrayIdentity = 0u;
    uint32_t g_TextureArrayCount = 0u;
    uint32_t g_NextTextureIndex = 0u;
    uint32_t g_TextureRestoreQuality = UINT32_MAX;
    LARGE_INTEGER g_PerformanceFrequency{};

    struct FTerrainTextureCache {
        uint8_t* LandSurfaces = nullptr;
        void* TextureMerger = nullptr;
        void** Surfaces = nullptr;
        uint32_t Count = 0u;
        uint32_t BaseSize = 0u;
        uint32_t MinimumSize = 0u;
    };

    typedef int(__thiscall* SetMidRadiusFn)(void* smartbox, int radius);
    SetMidRadiusFn g_originalSetMidRadius = nullptr;
    void* g_setMidRadiusTarget = nullptr;
    uintptr_t g_clientBase = 0u;

    volatile LONG g_hookEnabled = 0;
    volatile LONG g_clampActive = 0;
    volatile LONG g_lowRadiusApplied = 0;
    volatile LONG g_originalRadiusReady = 1;
    volatile LONG g_hookDepth = 0;
    volatile LONG g_hookThreadId = 0;
    volatile LONG g_hookThreadMismatch = 0;

    volatile LONG g_restoreGeneration = 0;
    volatile LONG g_restoreRequest = 0;
    volatile LONG g_restoreAck = 0;

    uint32_t g_restoredRadius = 0u;
    uint32_t g_settledFrames = 0u;
    bool g_restoringOriginal = false;

    // Restore-rendezvous diagnostics (#1414): what the controller tick last did with
    // a pending unload restore, so a refused eject can name the sub-state instead of
    // "did not ack". Written on the FrameSleep thread, read by the eject thread.
    enum RefreshStall : LONG {
        STALL_NONE = 0,
        STALL_CACHE_UNREADABLE = 1,
        STALL_BUDGET = 2,
        STALL_SURFACE_UNREADABLE = 3,
        STALL_UPGRADE_FAILED = 4,
    };
    volatile LONG g_lastRefreshStall = STALL_NONE;
    volatile LONG g_lastRefreshStallIndex = -1;
    volatile LONG g_restoreServiceTicks = 0;
    volatile LONG g_restoreLastStep = 0; // 0 none, 1 texture policy false, 2 radius false, 3 acked
    // Snapshot of the refresh cursor PUBLISHED by the controller tick (Interlocked), so
    // the eject thread's diagnostic never reads the plain refresh globals the FrameSleep
    // thread is mutating. Each field is atomic and all three are written by one tick.
    volatile LONG g_diagRefreshPending = 0;
    volatile LONG g_diagNextIndex = 0;
    volatile LONG g_diagArrayCount = 0;

    void PublishRestoreDiagSnapshot() {
        InterlockedExchange(&g_diagRefreshPending, g_bTextureRefreshPending ? 1 : 0);
        InterlockedExchange(&g_diagNextIndex, static_cast<LONG>(g_NextTextureIndex));
        InterlockedExchange(&g_diagArrayCount, static_cast<LONG>(g_TextureArrayCount));
    }

    void* ReadSmartBox() {
        if (!g_clientBase) return nullptr;
        __try {
            return *reinterpret_cast<void**>(g_clientBase + SMARTBOX_GLOBAL_RVA);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return nullptr;
        }
    }

    bool ReadPlayerRadius(uint32_t* outRadius) {
        if (!g_clientBase || !outRadius) return false;
        __try {
            const uint32_t value = *reinterpret_cast<uint32_t*>(
                g_clientBase + LANDSCAPE_PREF_RVA);
            if (!AcClientPerformance_IsValidRadius(value)) return false;
            *outRadius = value;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool ApplyRadius(uint32_t radius) {
        void* smartbox = ReadSmartBox();
        if (!smartbox || !g_originalSetMidRadius) return false;
        // The client function begins with CellManager::Reset, which releases the
        // old landscape before LScape::SetMidRadius installs the new square. Call
        // only from HookedFrameSleep, between scenes on the retail main thread.
        g_originalSetMidRadius(smartbox, static_cast<int>(radius));
        return true;
    }

    static bool ReadTerrainTextureCache(FTerrainTextureCache& OutCache) {
        __try {
            const uint8_t* Region = *reinterpret_cast<uint8_t**>(g_clientBase + REGION_GLOBAL_RVA);
            if (!Region) { return true; }
            const uint8_t* TerrainDescription = *reinterpret_cast<uint8_t* const*>(Region + 0x5Cu);
            if (!TerrainDescription) { return true; }
            OutCache.LandSurfaces = *reinterpret_cast<uint8_t* const*>(TerrainDescription);
            if (!OutCache.LandSurfaces) { return true; }
            OutCache.TextureMerger = *reinterpret_cast<void**>(OutCache.LandSurfaces + 0x04u);
            if (!OutCache.TextureMerger) { return true; } // PalShift region, not TexMerge.
            OutCache.Count = *reinterpret_cast<uint32_t*>(OutCache.LandSurfaces + 0x0Cu);
            OutCache.Surfaces = *reinterpret_cast<void***>(OutCache.LandSurfaces + 0x10u);
            OutCache.BaseSize = *static_cast<uint32_t*>(OutCache.TextureMerger);
            OutCache.MinimumSize = *reinterpret_cast<uint32_t*>(g_clientBase + MIN_TEXTURE_SIZE_RVA);
            return OutCache.Count <= 65536u && (OutCache.Count == 0u || OutCache.Surfaces) &&
                OutCache.BaseSize > 0u && OutCache.BaseSize <= 4096u &&
                OutCache.MinimumSize > 0u && OutCache.MinimumSize <= OutCache.BaseSize;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    static bool ReadTerrainTexture(void* Surface, void*& OutTexture,
        uint32_t& OutCode, uint32_t& OutWidth, uint32_t& OutHeight) {
        __try {
            const uint8_t* Bytes = static_cast<uint8_t*>(Surface);
            // Only custom TexMerge surfaces; never alter DAT-backed object materials.
            if (*reinterpret_cast<void* const*>(Bytes + 0x20u) ||
                *reinterpret_cast<const uint32_t*>(Bytes + 0x5Cu) != 3u) {
                return false;
            }
            OutCode = *reinterpret_cast<const uint32_t*>(Bytes + 0x28u);
            if ((OutCode >> 28) == 0u) { return false; }
            OutTexture = *reinterpret_cast<void* const*>(Bytes + 0x6Cu);
            const uint8_t* Image = OutTexture
                ? *reinterpret_cast<uint8_t**>(static_cast<uint8_t*>(OutTexture) + 0x64u) : nullptr;
            OutWidth = Image ? *reinterpret_cast<const uint32_t*>(Image + 0xA0u) : 0u;
            OutHeight = Image ? *reinterpret_cast<const uint32_t*>(Image + 0xA4u) : 0u;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    static bool UpgradeTerrainTexture(const FTerrainTextureCache& Cache,
        void* Surface, uint32_t Code, uint32_t DesiredExtent) {
        // Build into a temporary custom surface first. Unlike RestoreSurface,
        // this leaves the displayed texture intact if generation/allocation fails.
        // Do not swallow native exceptions here: these calls mutate allocation and
        // reference-count state, which cannot safely be rolled back after an AV.
        void* Replacement = g_MakeTerrainSurface(Cache.TextureMerger, Code, Code >> 28);
        if (!Replacement) { return false; }
        void* Texture = nullptr;
        uint32_t ReplacementCode = 0u;
        uint32_t Width = 0u;
        uint32_t Height = 0u;
        const bool bReady = ReadTerrainTexture(Replacement, Texture, ReplacementCode, Width, Height) &&
            Texture && Width >= DesiredExtent && Height >= DesiredExtent;
        const bool bApplied = bReady && g_UseTextureMap(Surface, Texture, 3u) != 0;
        // UseTextureMap acquires its own reference before the temporary is released.
        g_ReleaseSurface(Replacement);
        return bApplied;
    }

    static bool AdvanceTerrainTextureRefresh(uint32_t Quality, bool bFinishingUnload) {
        FTerrainTextureCache Cache{};
        if (!ReadTerrainTextureCache(Cache)) {
            InterlockedExchange(&g_lastRefreshStall, STALL_CACHE_UNREADABLE);
            return false;
        }
        if (g_TextureCacheIdentity != reinterpret_cast<uintptr_t>(Cache.LandSurfaces) ||
            g_TextureArrayIdentity != reinterpret_cast<uintptr_t>(Cache.Surfaces) ||
            g_TextureArrayCount != Cache.Count || g_TextureRestoreQuality != Quality) {
            g_TextureCacheIdentity = reinterpret_cast<uintptr_t>(Cache.LandSurfaces);
            g_TextureArrayIdentity = reinterpret_cast<uintptr_t>(Cache.Surfaces);
            g_TextureArrayCount = Cache.Count;
            g_TextureRestoreQuality = Quality;
            g_NextTextureIndex = 0u;
        }
        LARGE_INTEGER Started{};
        QueryPerformanceCounter(&Started);
        uint32_t Inspected = 0u;
        uint32_t Rebuilt = 0u;
        while (g_NextTextureIndex < Cache.Count) {
            LARGE_INTEGER Now{};
            QueryPerformanceCounter(&Now);
            const double ElapsedMs = 1000.0 * static_cast<double>(Now.QuadPart - Started.QuadPart) /
                static_cast<double>(g_PerformanceFrequency.QuadPart);
            if (!AcClientPerformance_CanAdvanceTextureRefresh(
                Inspected, Rebuilt, ElapsedMs, bFinishingUnload ? 1 : 0)) {
                InterlockedExchange(&g_lastRefreshStall, STALL_BUDGET);
                InterlockedExchange(&g_lastRefreshStallIndex, static_cast<LONG>(g_NextTextureIndex));
                return false;
            }
            // No queued surface pointers survive this between-frame tick. The
            // native landscape owns this array and may replace it during travel.
            void* Surface = Cache.Surfaces[g_NextTextureIndex];
            ++Inspected;
            if (Surface) {
                void* Texture = nullptr;
                uint32_t Code = 0u;
                uint32_t Width = 0u;
                uint32_t Height = 0u;
                if (!ReadTerrainTexture(Surface, Texture, Code, Width, Height)) {
                    InterlockedExchange(&g_lastRefreshStall, STALL_SURFACE_UNREADABLE);
                    InterlockedExchange(&g_lastRefreshStallIndex, static_cast<LONG>(g_NextTextureIndex));
                    return false;
                }
                const uint32_t DesiredExtent = AcClientPerformance_TextureExtent(
                    Cache.BaseSize, Cache.MinimumSize, Quality, Code);
                if (AcClientPerformance_ShouldUpgradeTexture(Width, Height, DesiredExtent)) {
                    if (!UpgradeTerrainTexture(Cache, Surface, Code, DesiredExtent)) {
                        InterlockedExchange(&g_lastRefreshStall, STALL_UPGRADE_FAILED);
                        InterlockedExchange(&g_lastRefreshStallIndex, static_cast<LONG>(g_NextTextureIndex));
                        return false;
                    }
                    ++Rebuilt;
                }
            }
            ++g_NextTextureIndex;
        }
        InterlockedExchange(&g_lastRefreshStall, STALL_NONE);
        return true;
    }

    bool ApplyTexturePolicy(bool bReduce, bool bInWorld, bool bFinishingUnload = false) {
        if (!bReduce && InterlockedCompareExchange(&g_LowTexturesApplied, 0, 0) == 0) {
            if (!g_bTextureRefreshPending) { return true; }
        }
        if (!g_clientBase || !g_MakeTerrainSurface) {
            return false;
        }
        uint32_t DesiredQuality = AC_CLIENT_PERFORMANCE_VERY_LOW_TEXTURE_QUALITY;
        __try {
            const uint32_t Preference = *reinterpret_cast<const uint32_t*>(
                g_clientBase + TEXTURE_PREF_RVA);
            if (!AcClientPerformance_IsValidTexturePreference(Preference)) {
                return false;
            }
            if (!bReduce) {
                DesiredQuality = AcClientPerformance_PlayerTextureQuality(Preference);
            }
            uint32_t* Quality = reinterpret_cast<uint32_t*>(
                g_clientBase + TEXTURE_QUALITY_RVA);
            // Claim restoration responsibility BEFORE changing any native state.
            // Original View must not capture a low-quality frame while its
            // request is waiting for this between-frame controller tick.
            InterlockedExchange(&g_LowTexturesApplied, 1);
            if (*Quality != DesiredQuality) {
                *Quality = DesiredQuality;
                g_bTextureRefreshPending = true;
                g_NextTextureIndex = 0u;
                AcBridge_DiagLog(bReduce
                                 ? "terrain generation set to Very Low; cached textures retained"
                                 : "terrain generation preference restored; progressive refresh pending");
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
        // A view change never purges graphics resources. Low affects future
        // cache misses only; retained sharper textures are useful on re-entry.
        // Original View can capture immediately after restoring the generation
        // setting, then sharpen existing low-resolution surfaces over later ticks.
        InterlockedExchange(&g_LowTexturesApplied, bReduce ? 1 : 0);
        if (bReduce) {
            g_bTextureRefreshPending = true;
            // A later restore always starts at zero. While restoring, new cache
            // entries already use the player's quality, even if storage is reused.
            g_NextTextureIndex = 0u;
        } else if (!bInWorld) {
            g_bTextureRefreshPending = false;
            g_NextTextureIndex = 0u;
        } else if (g_bTextureRefreshPending) {
            g_bTextureRefreshPending = !AdvanceTerrainTextureRefresh(DesiredQuality, bFinishingUnload);
            if (!g_bTextureRefreshPending) {
                AcBridge_DiagLog("progressive terrain texture refresh complete");
            }
        }
        // bFinishingUnload: the generation quality above is what outlives the DLL;
        // a still-pending progressive refresh does not withhold the unload ack
        // (AcClientPerformance_UnloadRestoreComplete). One bounded slice ran above
        // as best effort; whatever remains stays soft until a cache miss.
        return true;
    }

    bool LandscapeSettled(uint32_t expectedRadius) {
        void* smartbox = ReadSmartBox();
        if (!smartbox) return false;
        __try {
            uint8_t* box = static_cast<uint8_t*>(smartbox);
            uint8_t* lscape = *reinterpret_cast<uint8_t**>(
                box + SMARTBOX_LSCAPE_OFFSET);
            uint8_t* cells = *reinterpret_cast<uint8_t**>(
                box + SMARTBOX_CELL_MANAGER_OFFSET);
            if (!lscape || !cells) return false;
            const uint32_t radius = *reinterpret_cast<uint32_t*>(
                lscape + LSCAPE_RADIUS_OFFSET);
            const uint32_t width = *reinterpret_cast<uint32_t*>(
                lscape + LSCAPE_WIDTH_OFFSET);
            const uintptr_t blocks = reinterpret_cast<uintptr_t>(
                *reinterpret_cast<void**>(lscape + LSCAPE_BLOCKS_OFFSET));
            const int blocking = *(cells + CELLMANAGER_BLOCKING_OFFSET) != 0u;
            // Sampled live, not from the last publish: a stale interior cell across a
            // portal outdoors would otherwise waive the land-block check.
            const uint32_t viewerCell = *reinterpret_cast<uint32_t*>(
                box + SMARTBOX_VIEWER_CELL_OFFSET);
            return AcClientPerformance_LandscapeShapeSettled(
                radius, width, blocks, blocking, expectedRadius,
                AcClientPerformance_IsEnvCell(viewerCell)) != 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    bool RestorePlayerRadius(bool waitForSettlement) {
        InterlockedExchange(&g_clampActive, 0);
        uint32_t playerRadius = 0u;
        if (!ReadPlayerRadius(&playerRadius)) {
            AcBridge_DiagLog("client landscape preference unreadable; restore withheld");
            return false;
        }
        g_restoredRadius = playerRadius;
        if (LandscapeSettled(g_restoredRadius)) {
            // Already at the player's radius (a Very Low preference equals the clamp).
            // SetMidRadius would only run CellManager::Reset, which can snap the retail
            // camera into the player and ease it back out on the first Original View frames.
            InterlockedExchange(&g_lowRadiusApplied, 0);
            g_settledFrames = 0u;
            g_restoringOriginal = false;
            InterlockedExchange(&g_originalRadiusReady, 1);
            return true;
        }
        if (!ApplyRadius(g_restoredRadius)) return false;
        InterlockedExchange(&g_lowRadiusApplied, 0);
        g_settledFrames = 0u;
        g_restoringOriginal = waitForSettlement;
        InterlockedExchange(&g_originalRadiusReady, waitForSettlement ? 0 : 1);
        AcBridge_DiagLog(waitForSettlement
                         ? "Original View: restoring retail landscape radius"
                         : "client landscape radius restored");
        return true;
    }

    bool ServiceRestoreRequest(bool bInWorld) {
        const LONG restore = InterlockedCompareExchange(&g_restoreRequest, 0, 0);
        if (restore == 0) return false;
        InterlockedIncrement(&g_restoreServiceTicks);
        InterlockedExchange(&g_clampActive, 0);
        // Restores the derived generation quality (the state that outlives the DLL)
        // and runs one bounded best-effort refresh slice. False only when the
        // preference could not be read or written, never for pending refresh work.
        const bool generationRestored = ApplyTexturePolicy(false, bInWorld, true);
        PublishRestoreDiagSnapshot();
        if (!generationRestored) {
            InterlockedExchange(&g_restoreLastStep, 1);
            return true;
        }
        if (InterlockedCompareExchange(&g_lowRadiusApplied, 0, 0) != 0 &&
            !RestorePlayerRadius(false)) {
            InterlockedExchange(&g_restoreLastStep, 2);
            return true;
        }
        if (!AcClientPerformance_UnloadRestoreComplete(
                generationRestored ? 1 : 0,
                InterlockedCompareExchange(&g_lowRadiusApplied, 0, 0) != 0 ? 1 : 0,
                g_bTextureRefreshPending ? 1 : 0)) {
            InterlockedExchange(&g_restoreLastStep, 2);
            return true;
        }
        InterlockedExchange(&g_clampActive, 0);
        InterlockedExchange(&g_originalRadiusReady, 1);
        InterlockedExchange(&g_restoreLastStep, 3);
        InterlockedExchange(&g_restoreAck, restore);
        // Keep the request latched until teardown finishes or rolls back. Clearing
        // it here would let the next FrameSleep tick reclamp before the eject
        // thread observes the ack and nulls g_shared.
        return true;
    }

    int __fastcall HookedSetMidRadius(void* smartbox, void*, int radius) {
        const LONG tid = static_cast<LONG>(GetCurrentThreadId());
        const LONG observed = InterlockedCompareExchange(&g_hookThreadId, tid, 0);
        if (observed != 0 && observed != tid)
            InterlockedExchange(&g_hookThreadMismatch, 1);
        InterlockedIncrement(&g_hookDepth);
        const int effective = InterlockedCompareExchange(&g_clampActive, 0, 0) != 0
            ? static_cast<int>(AC_CLIENT_PERFORMANCE_VERY_LOW_RADIUS) : radius;
        const int result = g_originalSetMidRadius
            ? g_originalSetMidRadius(smartbox, effective) : 0;
        InterlockedDecrement(&g_hookDepth);
        return result;
    }
}

bool AcBridge_InstallClientPerformanceHook() {
    if (g_setMidRadiusTarget) {
        if (InterlockedCompareExchange(&g_hookEnabled, 0, 0) != 0) return true;
        const MH_STATUS enabled = MH_EnableHook(g_setMidRadiusTarget);
        const bool ok = enabled == MH_OK || enabled == MH_ERROR_ENABLED;
        InterlockedExchange(&g_hookEnabled, ok ? 1 : 0);
        return ok;
    }

    HMODULE client = AcClientModule();
    if (!client) return false;
    g_clientBase = reinterpret_cast<uintptr_t>(client);
    uint8_t* target = reinterpret_cast<uint8_t*>(client) + SET_MID_RADIUS_RVA;
    __try {
        for (size_t i = 0; i < sizeof(SET_MID_RADIUS_SIG); ++i)
            if (target[i] != SET_MID_RADIUS_SIG[i]) return false;
        const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(client);
        for (size_t Index = 0; Index < sizeof(MAKE_TERRAIN_SURFACE_SIG); ++Index) {
            if (Bytes[MAKE_TERRAIN_SURFACE_RVA + Index] != MAKE_TERRAIN_SURFACE_SIG[Index]) { return false; }
        }
        for (size_t Index = 0; Index < sizeof(USE_TEXTURE_MAP_SIG); ++Index) {
            if (Bytes[USE_TEXTURE_MAP_RVA + Index] != USE_TEXTURE_MAP_SIG[Index]) { return false; }
        }
        for (size_t Index = 0; Index < sizeof(RELEASE_SURFACE_SIG); ++Index) {
            if (Bytes[RELEASE_SURFACE_RVA + Index] != RELEASE_SURFACE_SIG[Index]) { return false; }
        }
        const uint32_t* Shifts = reinterpret_cast<const uint32_t*>(Bytes + 0x3C712Cu);
        if (Shifts[0] != 0u || Shifts[1] != 1u || Shifts[2] != 2u || Shifts[3] != 4u) { return false; }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!QueryPerformanceFrequency(&g_PerformanceFrequency) || g_PerformanceFrequency.QuadPart <= 0) {
        return false;
    }
    if (MH_CreateHook(target, reinterpret_cast<LPVOID>(&HookedSetMidRadius),
                      reinterpret_cast<LPVOID*>(&g_originalSetMidRadius)) != MH_OK)
        return false;
    if (MH_EnableHook(target) != MH_OK) {
        MH_RemoveHook(target);
        g_originalSetMidRadius = nullptr;
        return false;
    }
    g_setMidRadiusTarget = target;
    g_MakeTerrainSurface = reinterpret_cast<MakeTerrainSurfaceFn>(g_clientBase + MAKE_TERRAIN_SURFACE_RVA);
    g_UseTextureMap = reinterpret_cast<UseTextureMapFn>(g_clientBase + USE_TEXTURE_MAP_RVA);
    g_ReleaseSurface = reinterpret_cast<ReleaseSurfaceFn>(g_clientBase + RELEASE_SURFACE_RVA);
    InterlockedExchange(&g_hookEnabled, 1);
    return true;
}

bool AcBridge_RemoveClientPerformanceHook(DWORD renderThreadId) {
    if (!g_setMidRadiusTarget) return true;
    const LONG observed = InterlockedCompareExchange(&g_hookThreadId, 0, 0);
    if (InterlockedCompareExchange(&g_hookDepth, 0, 0) != 0 ||
        InterlockedCompareExchange(&g_hookThreadMismatch, 0, 0) != 0 ||
        (observed != 0 && static_cast<DWORD>(observed) != renderThreadId)) {
        AcBridge_NoteUnloadRefusal("client-performance set_mid_radius hook: active depth, "
                                   "thread mismatch, or caller not on the render thread");
        return false;
    }
    InterlockedExchange(&g_clampActive, 0);
    const MH_STATUS disabled = MH_DisableHook(g_setMidRadiusTarget);
    if (disabled != MH_OK && disabled != MH_ERROR_DISABLED) {
        AcBridge_NoteUnloadRefusal("client-performance set_mid_radius hook: MH_DisableHook failed");
        return false;
    }
    InterlockedExchange(&g_hookEnabled, 0);
    const MH_STATUS removed = MH_RemoveHook(g_setMidRadiusTarget);
    if (removed != MH_OK && removed != MH_ERROR_NOT_CREATED) {
        AcBridge_NoteUnloadRefusal("client-performance set_mid_radius hook: MH_RemoveHook failed");
        return false;
    }
    g_setMidRadiusTarget = nullptr;
    g_originalSetMidRadius = nullptr;
    g_MakeTerrainSurface = nullptr;
    g_UseTextureMap = nullptr;
    g_ReleaseSurface = nullptr;
    return true;
}

bool AcBridge_ClientPerformanceAvailable() {
    return InterlockedCompareExchange(&g_hookEnabled, 0, 0) != 0;
}

void AcBridge_ClientPerformanceTick(bool originalViewRequested, bool inWorld) {
    if (ServiceRestoreRequest(inWorld)) return;

    if (!AcBridge_ClientPerformanceAvailable()) return;
    // Before the first in-world publish, retain policy ownership across the
    // client's known one-shot window re-show; WindowHideTick re-hides it on that
    // same rising edge. Once in world, a deliberate dev re-show disables policy.
    const bool hideActive = inWorld
        ? AcBridge_WindowHideActive()
        : AcBridge_WindowHidePolicyOwned();
    const bool shouldIntercept = AcClientPerformance_ShouldIntercept(
        hideActive ? 1 : 0, originalViewRequested ? 1 : 0, 0) != 0;
    const bool shouldClamp = AcClientPerformance_ShouldClamp(
        hideActive ? 1 : 0, inWorld ? 1 : 0,
        originalViewRequested ? 1 : 0, 0) != 0;
    InterlockedExchange(&g_clampActive, shouldIntercept ? 1 : 0);
    ApplyTexturePolicy(AcClientPerformance_ShouldReduceTextures(
        inWorld ? 1 : 0, originalViewRequested ? 1 : 0, 0) != 0, inWorld);

    if (shouldClamp) {
        // Keep region/preference calls clamped even after the initial radius
        // transition; those calls can occur before the next FrameSleep tick.
        if (InterlockedCompareExchange(&g_lowRadiusApplied, 0, 0) == 0) {
            if (LandscapeSettled(AC_CLIENT_PERFORMANCE_VERY_LOW_RADIUS) ||
                ApplyRadius(AC_CLIENT_PERFORMANCE_VERY_LOW_RADIUS)) {
                InterlockedExchange(&g_lowRadiusApplied, 1);
                InterlockedExchange(&g_originalRadiusReady, 0);
                g_restoringOriginal = false;
                g_settledFrames = 0u;
                AcBridge_DiagLog("hidden client landscape radius clamped to Very Low (3)");
            } else {
                InterlockedExchange(&g_clampActive, 0);
            }
        }
        // An eject request may arrive while ApplyRadius is inside the client's
        // slow CellManager reset. The controller, never the request thread,
        // acknowledges after that transition is visible.
        ServiceRestoreRequest(inWorld);
        return;
    }

    if (hideActive && !inWorld) {
        // World teardown releases the landscape. Forget the applied marker so
        // the next in-world rising edge recognizes or installs radius 3 in the
        // fresh LScape. Keep the intercept armed unless Original View requested.
        InterlockedExchange(&g_lowRadiusApplied, 0);
        InterlockedExchange(&g_originalRadiusReady, 1);
        g_restoringOriginal = false;
        g_settledFrames = 0u;
        return;
    }
    if (!hideActive) {
        if (InterlockedCompareExchange(&g_lowRadiusApplied, 0, 0) != 0)
            RestorePlayerRadius(false);
        else
            InterlockedExchange(&g_originalRadiusReady, 1);
        return;
    }

    if (!originalViewRequested || !inWorld) return;
    if (InterlockedCompareExchange(&g_lowRadiusApplied, 0, 0) != 0 &&
        !g_restoringOriginal) {
        if (!RestorePlayerRadius(true)) return;
    }
    if (!g_restoringOriginal) {
        InterlockedExchange(&g_originalRadiusReady, 1);
        return;
    }

    if (LandscapeSettled(g_restoredRadius)) {
        if (++g_settledFrames >= AC_CLIENT_PERFORMANCE_SETTLE_FRAMES) {
            g_restoringOriginal = false;
            InterlockedExchange(&g_originalRadiusReady, 1);
            AcBridge_DiagLog("Original View: retail landscape radius ready");
        }
    } else {
        g_settledFrames = 0u;
    }
}

bool AcBridge_ClientPerformanceOriginalReady() {
    return InterlockedCompareExchange(&g_LowTexturesApplied, 0, 0) == 0 &&
        AcClientPerformance_CaptureReady(
        AcBridge_ClientPerformanceAvailable() ? 1 : 0,
        AcBridge_WindowHideActive() ? 1 : 0,
        InterlockedCompareExchange(&g_originalRadiusReady, 0, 0) != 0 ? 1 : 0) != 0;
}

uint32_t AcBridge_ClientPerformanceReadLandscapeRadius() {
    uint32_t radius = 0;
    ReadPlayerRadius(&radius);
    return radius;
}

LONG AcBridge_RequestClientPerformanceRestore(bool controllerTickHookEnabled) {
    LONG generation;
    do { generation = InterlockedIncrement(&g_restoreGeneration); }
    while (generation == 0);
    InterlockedExchange(&g_restoreServiceTicks, 0);
    InterlockedExchange(&g_restoreLastStep, 0);
    // Reset the published diagnostics too, so an attempt the controller never services
    // reports an empty cursor instead of the previous attempt's progress and stall.
    InterlockedExchange(&g_diagRefreshPending, 0);
    InterlockedExchange(&g_diagNextIndex, 0);
    InterlockedExchange(&g_diagArrayCount, 0);
    InterlockedExchange(&g_lastRefreshStall, STALL_NONE);
    InterlockedExchange(&g_lastRefreshStallIndex, -1);
    InterlockedExchange(&g_restoreAck, 0);
    InterlockedExchange(&g_restoreRequest, generation);
    if (AcClientPerformance_RequestThreadMayAckRestore(
            AcBridge_ClientPerformanceAvailable() ? 1 : 0,
            controllerTickHookEnabled ? 1 : 0)) {
        InterlockedExchange(&g_clampActive, 0);
        InterlockedExchange(&g_restoreAck, generation);
    }
    return generation;
}

bool AcBridge_WaitClientPerformanceRestore(LONG generation, DWORD timeoutMs) {
    const DWORD started = GetTickCount();
    while (GetTickCount() - started < timeoutMs) {
        if (InterlockedCompareExchange(&g_restoreAck, 0, 0) == generation)
            return true;
        Sleep(2);
    }
    return InterlockedCompareExchange(&g_restoreAck, 0, 0) == generation;
}

void AcBridge_CancelClientPerformanceRestore(LONG generation) {
    InterlockedCompareExchange(&g_restoreRequest, 0, generation);
}

void AcBridge_ClientPerformanceRestoreDiag(char* out, size_t cch) {
    if (!out || cch == 0) return;
    static const char* const kStall[] = {
        "none", "terrain cache unreadable", "per-tick budget", "surface unreadable/not TexMerge",
        "surface upgrade failed" };
    LONG stall = InterlockedCompareExchange(&g_lastRefreshStall, 0, 0);
    if (stall < 0 || stall > 4) stall = 0;
    const LONG step = InterlockedCompareExchange(&g_restoreLastStep, 0, 0);
    _snprintf_s(out, cch, _TRUNCATE,
        "ticks=%ld step=%s lowTex=%ld refreshPending=%d nextIndex=%lu/%lu stall=%s@%ld",
        InterlockedCompareExchange(&g_restoreServiceTicks, 0, 0),
        step == 0 ? "never-serviced" : step == 1 ? "texture-policy-incomplete"
            : step == 2 ? "radius-restore-failed" : "acked",
        InterlockedCompareExchange(&g_LowTexturesApplied, 0, 0),
        static_cast<int>(InterlockedCompareExchange(&g_diagRefreshPending, 0, 0)),
        static_cast<unsigned long>(InterlockedCompareExchange(&g_diagNextIndex, 0, 0)),
        static_cast<unsigned long>(InterlockedCompareExchange(&g_diagArrayCount, 0, 0)),
        kStall[stall],
        InterlockedCompareExchange(&g_lastRefreshStallIndex, 0, 0));
}
