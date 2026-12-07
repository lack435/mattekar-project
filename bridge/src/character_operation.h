// character_operation.h -- serialized ADR 0018 ordinary advancement runtime.
#pragma once

#include <windows.h>

#include "ac_bridge_protocol.h"

void AcBridge_CharacterOperationsInitialize(
    AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_CharacterOperationsShutdown();
void AcBridge_TickCharacterOperations(
    AcBridgeShared* shared, uint32_t player_iid);
