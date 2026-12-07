#pragma once

#include <windows.h>

#include "ac_bridge_protocol.h"

void AcBridge_SpellbookInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_SpellbookShutdown();
void AcBridge_TickSpellbook(AcBridgeShared* shared, uint32_t player_iid);
