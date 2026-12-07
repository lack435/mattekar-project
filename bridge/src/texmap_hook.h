// texmap_hook.h -- capture the client's per-object runtime texture-map overrides
// (CPhysicsPart::SetTextureMap) so UE can re-texture the matching material.
#pragma once
#include "ac_bridge_protocol.h"

// Install / remove the inline hook on CPhysicsPart::SetTextureMap. These assume
// MinHook is ALREADY initialized (the present hook owns MH_Initialize/Uninitialize),
// so call them between AcBridge_InstallPresentHook and AcBridge_RemovePresentHook.
// InstallTexMapHook returns true on success; failure is non-fatal (the bridge just
// publishes no overrides).
bool AcBridge_InstallTexMapHook();
// renderThreadId is the directly-observed EndScene thread. Removal is intended
// to run while that thread is parked at the outermost EndScene tail and refuses
// if this leaf has ever been observed on another thread or is still active.
bool AcBridge_RemoveTexMapHook(uint32_t renderThreadId);

// Fill `out` with the texture overrides for the given set of live object ids, and
// prune the internal registry of any ids not in that set (bounds memory, drops
// despawned objects). Returns the number written; sets *truncated to 1 if `cap`
// was hit. Safe to call from the publish path (takes its own lock; no faultable
// game-memory reads).
uint32_t AcBridge_GatherOverrides(const uint32_t* liveIds, uint32_t liveCount,
                                  AcTextureOverride* out, uint32_t cap, int* truncated);
