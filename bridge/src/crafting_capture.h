#pragma once

#include <windows.h>
#include "ac_bridge_protocol.h"

// ADR 0040: passive UST session capture plus one ordered salvage mutation.
void AcBridge_CraftingInitialize(AcBridgeShared* shared, HANDLE inputMutex);
void AcBridge_CraftingShutdown();
bool AcBridge_InstallCraftingHooks();
bool AcBridge_RemoveCraftingHooks(DWORD renderThreadId);
void AcBridge_TickCrafting(AcBridgeShared* shared);
