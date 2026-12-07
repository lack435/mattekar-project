#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_PreWorldCreationInitialize(
    AcBridgeShared* shared, uintptr_t client_base, uint32_t bridge_epoch);
void AcBridge_TickPreWorldCreation();
void AcBridge_PreWorldCreationShutdown();
