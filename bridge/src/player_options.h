// player_options.h -- ADR 0021 P4 client-authored gameplay options.
#pragma once

#include <windows.h>

#include "ac_bridge_protocol.h"

void AcBridge_PlayerOptionsInitialize(
    AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_PlayerOptionsShutdown();
void AcBridge_UpdatePlayerOptions(
    AcBridgeShared* shared, uint32_t player_iid);
void AcBridge_TickPlayerOptionOperations(
    AcBridgeShared* shared, uint32_t player_iid);
