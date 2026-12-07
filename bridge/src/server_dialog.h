// server_dialog.h -- v138 (#2902): the server's popups and yes/no questions for UE.
#pragma once

#include <windows.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_ServerDialogInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_ServerDialogShutdown();
// Game thread, each frame: take UE's answer and send it; close every question once out of world.
void AcBridge_TickServerDialogs(AcBridgeShared* shared, uint32_t player_iid);
// The server withdrew a confirmation (ConfirmationDone; context 0 = every one of the type). Called
// from the social capture's abort-notice detour, which owns that hook.
void AcBridge_ServerDialogConfirmationEnded(uint32_t confirmation_type, uint32_t context);
bool AcBridge_InstallServerDialogHooks();
bool AcBridge_RemoveServerDialogHooks();
