// retail_camera.h -- the v142 retail camera override (#2892 P3; re/offsets/camera.md "Viewer pose
// override", prototyped in re/tools/frida/viewer_override_probe.js).
//
// Every frame the client's SmartBox::update_viewer hands the chase camera's swept pose to
// SmartBox::set_viewer, which writes SmartBox.viewer and moves the render camera, sky and sound
// listener to it. While UE asks for an override, the bridge's set_viewer detour hands it UE's
// pose instead on those per-frame calls (also_sought == 0; teleports and resets pass through),
// and the tick writes SmartBox.m_fGameFOV so the retail projection's vertical FOV matches.
// Letting go restores the client's FOV and stops swapping; the client's own chase camera then
// eases back from wherever the override left it.
#pragma once

#include <windows.h>

#include "ac_bridge_protocol.h"

// Install the set_viewer detour at attach. False (prologue drift, MinHook refusal) hooks nothing;
// a request then reports AC_RETAIL_CAMERA_STATE_UNAVAILABLE.
bool AcBridge_InstallRetailCameraHook();
// Remove it under the eject park. Refuses (false) while a call is in flight or when a thread
// other than the render thread was ever seen in it.
bool AcBridge_RemoveRetailCameraHook(DWORD RenderThreadId);

// Main thread, between frames (HookedFrameSleep): read UE's request, decide, build the pose the
// next set_viewer call takes, write or restore the FOV, publish the status.
void AcBridge_RetailCameraTick(AcBridgeShared* Shared, bool bInWorld);
// Let go now: stop swapping and put the client's FOV back (idempotent). The eject release.
void AcBridge_RestoreRetailCamera();
