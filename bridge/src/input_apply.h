// input_apply.h -- apply the UE-written AcInput to the client each frame by calling
// the client's own movement API (ACCmdInterp::SetMotion). Render-thread only (call
// from the EndScene hook); guarded so a bad call can't crash the client.
#pragma once
#include "ac_bridge_protocol.h"

// Read shared->input and drive the character: edge-triggered SetMotion(cmd, on/off)
// for forward/back/run/turn/strafe. No-ops (and releases any motion we started) when
// AC_INPUT_ENABLED is clear or UE's seq heartbeat goes stale. Safe to call every
// frame; only issues a SetMotion call when the desired motion set actually changes.
void AcBridge_ApplyInput(AcBridgeShared* shared);

// Set the retail selection on the client thread. Caller guards the client invocation.
void AcBridge_SelectObject(uintptr_t base, uint32_t iid);

// Turn off every motion we currently have active (render thread only).
void AcBridge_ReleaseAllInput();

// ADR 0043 (protocol v90): consume at most one MCP-published in-world action from
// the action mailbox and echo its result. Render-thread only (call from the EndScene
// hook, right after AcBridge_ApplyInput). Runs INDEPENDENTLY of the UE input gate so
// headless MCP-driven agents can act with only the injected bridge -- no Frida. `dev`
// is the client's real D3D9 device (for CAPTURE_FRAME); null just refuses a capture.
struct IDirect3DDevice9;
// ADR 0044: one owner per operation. The DoFrameSleep tick dispatches every operation except
// CAPTURE_FRAME (ALL_BUT_CAPTURE, dev may be null); a pending capture is left UNCONSUMED there,
// reported by AcBridge_ActionCapturePending() so the render-mode policy forces RENDER, and the
// next EndScene -- the only place with a live device -- dispatches it (CAPTURE_ONLY).
enum AcActionDispatchMode {
    AC_ACTION_DISPATCH_ALL_BUT_CAPTURE = 0,
    AC_ACTION_DISPATCH_CAPTURE_ONLY    = 1
};
void AcBridge_ApplyActionMailbox(AcBridgeShared* shared, IDirect3DDevice9* dev,
                                 AcActionDispatchMode mode = AC_ACTION_DISPATCH_ALL_BUT_CAPTURE);
bool AcBridge_ActionCapturePending();

// #531: apply a pending MCP set-combat-mode request NATIVELY on the render tick (so the
// client's SetCombatMode runs without a frida NativeFunction exceptor armed -- a frida-driven
// SetCombatMode aborts on a benign first-chance exception in its path). Call every frame from
// the DoFrameSleep hook (HookedFrameSleep in present_hook.cpp) -- deliberately OFF the EndScene
// stack, since cast.js's frida EndScene pump arms the exceptor around anything run under EndScene;
// do NOT move this call back under the EndScene hook. UNCONDITIONAL of the UE input gate; no-ops
// until in-world / a request arrives. Posted from any thread via AcBridge_RequestSetCombatMode.
void AcBridge_SetCombatModeTick();
