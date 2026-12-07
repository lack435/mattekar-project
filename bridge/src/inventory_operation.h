#pragma once

#include <windows.h>
#include "ac_bridge_protocol.h"

// ADR 0017 P0/P2 serialized transport and production client-action seam.
void AcBridge_InventoryOperationsInitialize(AcBridgeShared* shared, HANDLE inputMutex);
void AcBridge_InventoryOperationsShutdown();
bool AcBridge_InstallInventoryOperationHooks();
// Remove the native-failure leaf explicitly before MH_Uninitialize. The caller
// parks the observed render thread first, closing MinHook's detour entry gap.
bool AcBridge_RemoveInventoryOperationHooks(DWORD renderThreadId);
void AcBridge_TickInventoryOperations(AcBridgeShared* shared);
// #2455: the client's latest server WeenieError (either handler) and the sequence its hooks bump
// with each one; a pending Social operation compares the sequence against its own baseline.
uint32_t AcBridge_ReadWeenieErrorSeq();
uint32_t AcBridge_ReadWeenieErrorCode();
