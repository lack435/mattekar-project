// d3dservice_hook.h -- intercept Decal's D3DService COM API and mirror world-anchored markers
// into the shared-memory AcMarkers channel (ADR 0008 B2). See d3dservice_hook.cpp.
#pragma once
#include "ac_bridge_protocol.h"

// Install on the client thread from the bridge's EndScene hook (needs COM up). Idempotent.
// CoCreates D3DService's CService to resolve the shared ID3DService/ID3DObj class vtables,
// then MinHooks the creator + ID3DObj setter methods; publishes into `markers`.
void AcBridge_InstallD3DServiceHook(AcMarkers* markers);

// Per-frame from the EndScene hook: completes any deferred ID3DObj setter-hook install (done
// outside a D3DService detour to avoid MinHook re-entrancy). Cheap no-op once installed.
void AcBridge_D3DServiceTick();

// Revert all hooks + release the throwaway service. Returns false without
// freeing live trampolines if detours do not quiesce; callers must refuse DLL
// unload and may retry. Call before global MinHook teardown.
bool AcBridge_RemoveD3DServiceHook();
