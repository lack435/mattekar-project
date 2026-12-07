// device_rebuild.h -- rebuild the client's Direct3D 9 device when Reset can never bring it back
// (re/offsets/display-reset.md, "Rebuilding the device").
//
// Every RDP connect or disconnect gives the session a new display adapter; a device made on the
// old one stays D3DERR_DEVICELOST for good, and retail can only Reset it, so the client never
// renders again (Original View and capture stay dead until a restart). Once that is the sure
// answer (device_rebuild_policy.h), the bridge runs retail's own reset sequence with Reset
// replaced by a new device: a fresh IDirect3D9 (the render manager's goes stale with the adapter),
// CreateDevice with the old device's creation parameters, then retail's release, reacquire and
// restore. Meshes are ID3DXMesh objects that keep their own device, so each one is cloned onto
// the current device the first time D3DPolyRender draws it afterwards.
#pragma once

#include <windows.h>

// Install the mesh migration hook at attach; it does nothing until a rebuild. False (prologue
// drift, MinHook refusal) leaves rebuilding off: a rebuilt device would draw no meshes.
bool AcBridge_InstallDeviceRebuild();
// Remove it under the eject park. Refuses (false) while a call is in flight or when a thread
// other than the render thread was ever seen in it.
bool AcBridge_RemoveDeviceRebuild(DWORD renderThreadId);
// From the display reset guard, each time retail's IsResetPossible answers "lost" (render thread,
// inside Render::CheckForLostDevice). Rebuilds when due; true when the device was replaced (if
// retail's resource reacquisition then failed, the device is marked lost again for retail's reset).
// Retail's dialogs raised during the rebuild are held (dialog_log.h), so a refused attempt is a log
// line and a retry, never a modal Game Error (#4934); without the dialog logger it does not rebuild.
bool AcBridge_DeviceRebuildOnLost(void* Renderer);
// Each time retail's IsResetPossible answers "resettable": the loss is Reset's to cure.
void AcBridge_DeviceRebuildOnResettable();
