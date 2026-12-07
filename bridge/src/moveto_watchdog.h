// moveto_watchdog.h -- v151 (#3449): the local player's move-to, published for readers, and the stall cancel retail
// never makes (re/offsets/move-to.md).
#pragma once

#include "ac_bridge_protocol.h"

void AcBridge_MoveToInitialize(AcBridgeShared* shared);
void AcBridge_MoveToShutdown();
// Between frames (Device::DoFrameSleep): read the player's MoveToManager, cancel a stalled move-to, publish.
void AcBridge_TickMoveTo(AcBridgeShared* shared);
