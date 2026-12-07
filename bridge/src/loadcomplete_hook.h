#pragma once
#include "ac_bridge_protocol.h"

// ADR 0012 P1 -- intercept the client's load-complete ack (game action 0xA1,
// CM_Character::Event_LoginCompleteNotification @ RVA 0x2A22A0) after a teleport and
// WITHHOLD it until UE reports it has finished streaming the destination landblock
// (AcInput.ue_ready_*), or a wall-clock fail-safe fires. Also publishes AcTeleport so
// UE can show the portal-space hold and learn the destination. MinHook-based; installed
// after AcBridge_InstallPresentHook has initialized MinHook.

// Install/remove the inline hook on the ack leaf. Best-effort: returns false if the
// prologue looks wrong or MinHook fails (the bridge still runs, just without the gate).
bool AcBridge_InstallLoadCompleteHook();
bool AcBridge_RemoveLoadCompleteHook();

// Per-frame drive (render thread, from the EndScene publish tick): maintains the gate,
// captures the destination, polls UE readiness + the fail-safe, replays the ack, and
// publishes AcTeleport. No-op fast path when no teleport ack is pending.
void AcBridge_TickLoadComplete(AcBridgeShared* shared);

// Release any withheld ack from the RENDER thread (the only thread that may call the
// client's send path). Called from the present hook's render-thread teardown handshake so
// eject never sends the ack off-thread.
void AcBridge_ReleaseLoadCompleteHold();

// Drop gate state on a character change (logout -> char-select -> relogin) so a hold that
// was pending for a now-gone character never lingers. Called from the same relogin path as
// the input channels' ClearCharacterState. teleport_seq stays monotonic across the reset.
void AcBridge_ResetLoadGate();
