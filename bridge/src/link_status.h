// link_status.h -- ADR 0039 client-owned server-link telemetry.
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_LinkStatusInitialize(AcBridgeShared* shared);
void AcBridge_LinkStatusShutdown();
bool AcBridge_InstallLinkStatusHook();
void AcBridge_RemoveLinkStatusHook();
void AcBridge_UpdateLinkStatus(
    AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame);
