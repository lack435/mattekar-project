#pragma once
#include "ac_bridge_protocol.h"

// v154 (#3698): run UE's queued retail input actions through the client's own input dispatch, on the client
// thread (MainThreadTick).
void AcBridge_ApplyRetailActions(AcBridgeShared* shared);
