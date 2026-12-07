#pragma once

#include <windows.h>
#include <stdint.h>

// Install/remove the verified SmartBox::set_mid_radius hook. MinHook must already
// be initialized. Removal runs under the existing outermost EndScene park.
bool AcBridge_InstallClientPerformanceHook();
bool AcBridge_RemoveClientPerformanceHook(DWORD render_thread_id);
bool AcBridge_ClientPerformanceAvailable();

// Main-thread, between-frame state machine. Original View requests restore the
// player's untouched live radius before capture is admitted; ordinary hidden
// Mattekar presentation clamps the effective radius to retail Very Low. All
// bridge-backed in-world presentation also reduces effective landscape texture
// quality for new textures outside Original View, including the visible development
// client. Original View admits the existing image immediately, then upgrades soft
// terrain textures in bounded slices. View changes never flush graphics resources.
void AcBridge_ClientPerformanceTick(bool original_view_requested, bool in_world);
bool AcBridge_ClientPerformanceOriginalReady();
uint32_t AcBridge_ClientPerformanceReadLandscapeRadius();

// Eject-thread restoration rendezvous. Request returns a fresh generation; wait is
// bounded and succeeds only after the FrameSleep thread restored retail behavior.
LONG AcBridge_RequestClientPerformanceRestore(bool controller_tick_hook_enabled);
bool AcBridge_WaitClientPerformanceRestore(LONG generation, DWORD timeout_ms);
void AcBridge_CancelClientPerformanceRestore(LONG generation);

// #1414: one-line description of the restore rendezvous state (ticks serviced, the
// step the controller last stopped at, texture refresh progress as last published by
// the controller tick). For the eject refusal reason only; never a control input.
void AcBridge_ClientPerformanceRestoreDiag(char* out, size_t cch);
