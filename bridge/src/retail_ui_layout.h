// retail_ui_layout.h -- v182 (#5387): retail's UI layout state for Original View's retail UI host.
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_RetailUiLayoutInitialize(AcBridgeShared* shared);
void AcBridge_RetailUiLayoutShutdown();
// On the client's frame thread: apply UE's window request, then publish the layout (the world name and the gameplay
// windows' saved boxes) when it changed.
void AcBridge_TickRetailUiLayout(AcBridgeShared* shared, uint32_t player_iid, uint32_t frame);
// Snapshot the five existing chat logs after publishing this tick's UI events.
void AcBridge_TickRetailChatHistory(AcBridgeShared& shared);
