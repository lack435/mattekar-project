// housing_capture.h -- ADR 0038 retained owned/no-house property snapshot.
#pragma once

#include <windows.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_HousingInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_HousingShutdown();
bool AcBridge_InstallHousingHook();
void AcBridge_RemoveHousingHook();
void AcBridge_UpdateHousing(
    AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame);
