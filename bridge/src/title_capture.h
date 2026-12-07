// title_capture.h -- ADR 0036 retained title table and selection mailbox.
#pragma once

#include <windows.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_TitleInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_TitleShutdown();
void AcBridge_UpdateTitles(
    AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame);
void AcBridge_TickTitleOperations(AcBridgeShared* shared, uint32_t player_iid);

