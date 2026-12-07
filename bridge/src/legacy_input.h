#pragma once

#include "ac_bridge_protocol.h"

void AcBridge_LegacyInputInitialize(AcBridgeShared* shared);
bool AcBridge_InstallLegacyInputHooks();
void AcBridge_LegacyInputTick();
void AcBridge_LegacyInputReleaseAll();
bool AcBridge_ShutdownLegacyInputHooks();
