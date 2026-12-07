// overlay_capture.h -- capture Decal's 2D overlay into the shmem overlay channel.
//
// ADR 0008 B1a. Ports the Frida-validated mechanism into the bridge: vtable-swap the
// REAL device's EndScene slot (== Decal's overlay detour) so we bracket Decal's overlay
// pass; on a throttled frame, bind a cleared transparent RT + redirect backbuffer-dst
// StretchRects onto it so every overlay element lands on our surface, call the detour,
// restore, then read the surface back into AcOverlay. NEVER creates a device (that would
// blank Decal's overlay -- see B0(a)); it uses the real device the bridge already holds.
#pragma once
#include <d3d9.h>
#include "ac_bridge_protocol.h"

// Install on the client's REAL device (from the bridge's EndScene hook). Idempotent.
void AcBridge_InstallOverlayCapture(IDirect3DDevice9* dev, AcOverlay* overlay);

// Re-assert our vtable swaps if a plugin (Decal) has re-hooked the slot and evicted us.
// Cheap (pointer compares); call every frame from the bridge's EndScene hook, which runs
// regardless of whether our wrapper is currently installed. Chains to whatever detour is
// in the slot now, so capture resumes without breaking Decal's own hook.
void AcBridge_ReassertOverlayHook();

// A window message reached the client's window proc. Mouse and keyboard input (UE's B1c
// forwarding over the overlay) keeps the overlay readback at its full rate for a while
// (overlay_capture_policy.h); anything else is ignored. Client main thread.
void AcBridge_OverlayNoteInput(uint32_t message);

// Legacy frame capture owns default-pool targets only while this Reset wrapper
// is installed. A failed overlay install therefore disables that capture path
// instead of risking a client Reset with unreleased resources.
bool AcBridge_OverlayResetGuardInstalled();

// The bridge rebuilt the client's device (device_rebuild.cpp): release every bridge object made on
// the old one, as the Reset wrapper does before a Reset, and follow the new device, moving the
// vtable wrappers to its vtable (each device has its own). Render thread. With Decal loaded the
// wrappers stay where Decal's routes are, and the Reset guard reports itself gone, so legacy
// capture stops allocating default-pool targets it could no longer release before a Reset.
void AcBridge_OverlayOnDeviceReplaced(IDirect3DDevice9* dev);

// Dev-only: composite the captured overlay back onto the client's own backbuffer so the
// dev-visible acclient window shows Decal live too (A/B against the UE mirror). Call from the
// bridge's EndScene MinHook, BEFORE the real EndScene (scene active, our capture RT bound).
// No-op unless a redirect happened this frame and the client window is visible (production
// hides it, so this costs nothing there).
void AcBridge_OverlayBlitBack(IDirect3DDevice9* dev);

// Development-only ADR 0022 P0 probe control. A nonzero duration starts a
// bounded lease (maximum 120 seconds) that lets Decal render directly into the
// real backbuffer while the full-frame probe owns the sole readback. The lease
// expires automatically if the probe disappears. Passing zero ends it.
extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_SetFullBackbufferProbe(DWORD duration_ms);

// Read one lease-scoped diagnostic counter: 0=suspended Decal passes,
// 1=overlay redirects, 2=overlay readbacks, 3=overlay blit-backs.
extern "C" __declspec(dllexport) DWORD WINAPI
AcBridge_GetFullBackbufferProbeStat(DWORD selector);

// Revert the vtable swaps + release our surfaces. MUST run before the DLL unloads (a
// dangling swapped slot crashes the next EndScene) and before MinHook teardown. Returns
// false if a wrapper call did not quiesce; in that case the DLL must remain loaded and the
// caller may retry after the stalled render call returns.
bool AcBridge_RemoveOverlayCapture();

// Fail-safe preflight for the supported unload handshake. A live plugin is
// accepted only when every overlapped route and the exact vtable helper layout
// match the live-certified contract; all other builds remain restart-only.
bool AcBridge_OverlayUnloadReady();
