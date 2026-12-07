// present_hook.h -- D3D9 Present hook for the bridge. Runs our publish once per
// rendered frame (on the client's render thread).
#pragma once
#include "ac_bridge_protocol.h"

// Give the hook the mapped shared region to publish into (call before install).
void AcBridge_SetShared(AcBridgeShared* shared);

// Install the per-frame hook (inline-hooks IDirect3DDevice9::EndScene via
// MinHook). Returns true on success. Call once, off the loader lock.
bool AcBridge_InstallPresentHook();

// Tear down the hook: stop publishing, revert the inline patch, uninitialize
// MinHook. Call ONLY on a real FreeLibrary unload (DllMain reserved==NULL), not
// on process exit. After this, EndScene calls route to the original again.
// Returns false when a D3D wrapper did not quiesce; the DLL must remain loaded.
bool AcBridge_RemovePresentHook();

// Monotonic render-thread fence used by the overlay vtable teardown. After a
// slot restore, observing a newer serial proves the sole render thread crossed
// EndScene with the restored routing before wrapper resources/code are freed.
LONG AcBridge_GetPresentSerial();

// Real d3d9 EndScene entry currently owned by the MinHook. Overlay teardown
// uses it to repair a plugin's saved-original chain if that chain retained the
// bridge wrapper during a periodic vtable re-hook.
void* AcBridge_GetPresentTarget();

// #564: the address Device::DoFrameSleep is MinHooked at (the #531 off-EndScene
// set-combat-mode hook, whose full 8-byte prologue signature is validated before
// install), or nullptr when that hook is not installed/enabled. fps_unthrottle uses
// it to confirm that a jmp detour it observes at the DoFrameSleep prologue is OUR
// validated hook -- so it may trust the function identity and still apply its
// frame-cap patch -- rather than an unknown foreign detour it must refuse.
void* AcBridge_FrameSleepHookAddr();

// The thread id observed inside HookedEndScene. Leaf-hook teardown uses it as a
// standing affinity check while that thread is parked at the outermost tail.
DWORD AcBridge_GetRenderThreadId();
