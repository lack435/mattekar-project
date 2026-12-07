#pragma once

#include "ac_bridge_protocol.h"

// Consume one v115 world-name request (world tooltip WT-2, #2199) and answer it with the client's
// own NAME_APPROPRIATE name for the iid (ACCWeenieObject::GetObjectName) in shared->world_name_ack.
// Call once per tick from the client's main thread (the DoFrameSleep tick).
void AcBridge_ApplyWorldNameQuery(AcBridgeShared* shared);
