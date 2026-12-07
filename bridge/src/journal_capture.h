// journal_capture.h -- ADR 0037 retained Contracts snapshot.
#pragma once

#include <windows.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_JournalInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_JournalShutdown();
void AcBridge_UpdateJournal(
    AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame);
void AcBridge_TickJournalOperations(AcBridgeShared* shared, uint32_t player_iid);
