// render_bypass.h -- ADR 0044 sim-only client: skip the retail render span.
//
// Two MinHook detours on the client's frame loop, prologue-signature-checked:
//   SceneTool::StartFrame (RVA 0x3E6A0)  -- BeginScene + Clear; sets the device's in-scene flag
//   SmartBox::Draw        (RVA 0x55610)  -- the world traversal
// In SIM_ONLY both return without calling the original: SceneTool::EndFrame and
// RenderDeviceD3D::EndScene early-exit on the in-scene flag StartFrame would have set, so the
// legacy UI pass, EndScene and Flip go with it -- the client issues NO D3D9 scene work and the
// driver has nothing to wait on (the #1413 stall was a semaphore wait inside EndScene).
// In WORLD_SKIP (#1438, Decal loaded) only SmartBox::Draw returns early: StartFrame and
// EndFrame run, so the client's own EndScene still happens and Decal draws + the bridge
// captures inside it, on a frame with no world in it. Measured 2026-09-17 against a 16 fps
// packaged game: that near-empty frame clears the driver flush in a few ms where the full
// scene waited ~345 ms (ADR 0044 "Render modes"). #2856: that frame is drawn only when the
// overlay capture is due (~30 Hz); the other paced iterations skip StartFrame like SIM_ONLY.
//
// Neither detour's dynamic extent contains EndScene, so both are removable under the teardown's
// EndScene park exactly like the DoFrameSleep hook. The mode itself is decided once per
// DoFrameSleep tick by render_mode_policy.h; this module only applies it.
#pragma once

#include <windows.h>
#include <stdint.h>
#include "render_mode_policy.h"

// Create + enable both detours (all-or-none; a prologue drift patches nothing). Idempotent.
bool AcBridge_InstallRenderBypass();
// Remove both (call under the EndScene park). True when nothing is left hooked.
bool AcBridge_RemoveRenderBypass();
bool AcBridge_RenderBypassInstalled();

// Apply the policy's answer for the coming iteration. Returns the mode applied.
AcRenderMode AcBridge_RenderBypassApply(AcRenderMode mode);
bool AcBridge_RenderBypassSimOnly();
bool AcBridge_RenderBypassWorldSkip();

// Inputs the bridge owns.
void AcBridge_RenderBypassSetDevOptIn(bool on);   // AC_BRIDGE_SIM_ONLY=1 at init
bool AcBridge_RenderBypassDevOptIn();
void AcBridge_RenderBypassSetDecalFullRender(bool on); // #1438 opt-out: AC_BRIDGE_DECAL_FULL_RENDER=1 at init
bool AcBridge_RenderBypassDecalFullRender();
void AcBridge_RenderBypassSetTeardown(bool on);   // unload path: force RENDER first
bool AcBridge_RenderBypassDecalLoaded();          // Inject.dll present in the process

// Pace the loop in SIM_ONLY / WORLD_SKIP (call at the DoFrameSleep tick, after the publish work).
void AcBridge_RenderBypassPace();

// Diagnostics: iterations whose render span (or world draw) was skipped since load.
LONG AcBridge_RenderBypassSkippedFrames();
