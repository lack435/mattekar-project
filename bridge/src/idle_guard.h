#pragma once
// Suppress the AC client's input-idle auto-logout (returns to character select
// after 20 minutes of no input). When idle nears the threshold, resets the input
// manager's last-input timestamp so the logout never fires; normal idle behavior
// below the threshold is left intact. Pure in-memory data write; no exe patch.
//
// Checked before mailbox entry is enabled and from the frame pump. An independent
// timer also checks while rendering stalls (minimize / D3D9 device-lost).
// See re/offsets/globals.md.

// Main-thread check, including pre-world, for a newly available input manager.
void AcBridge_IdleGuardTick();

// Start/stop the idle-guard timer thread. Start is called off the loader lock
// (from the bridge init thread); Stop is called during real FreeLibrary unload.
void AcBridge_StartIdleGuard();
void AcBridge_StopIdleGuard();
