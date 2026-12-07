#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// Publish the retail VividTargetIndicator inputs for the current selection (protocol v97,
// re/offsets/selection-indicator.md). Called only from the client's EndScene/render thread.
// player_iid == 0 publishes INVALID; a faulted gather keeps the last published snapshot.
void AcBridge_UpdateSelectionIndicator(AcBridgeShared* shared, uint32_t player_iid);
