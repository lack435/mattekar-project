#pragma once

// Fast portal (v167 AcInput.ue_fast_portal; ADR 0012): while UE asks for it during a teleport the bridge
// holds, end the client's fixed portal-space timers at once. A MinHook detour on gmSmartBoxUI::UseTime
// (RVA 0x0D7A90, the client's portal-space state machine) moves a timed phase's start back before the
// original runs (AcFastPortalPhaseStart, load_gate_policy.h); the client's own load wait and the ack gate
// are untouched. Installed after AcBridge_InstallPresentHook has initialized MinHook.

// Best-effort: false when the prologue does not match or MinHook fails (teleports then keep retail timing).
bool AcBridge_InstallPortalFastHook();
bool AcBridge_RemovePortalFastHook();

// Render thread, each publish tick: whether the next UseTime calls should end the timed phases.
void AcBridge_SetPortalFast(bool enabled);
