// character_capture.h -- ADR 0018 client-authored character snapshot.
#pragma once

#include <windows.h>
#include "ac_bridge_protocol.h"
#include "character_operation_policy.h"

// Initialize the retained v47 character transport under the shared input
// mutex. Publishes character state unavailable for the new bridge epoch and
// reconciles any retained, non-replayable request.
void AcBridge_CharacterInitialize(AcBridgeShared* shared, HANDLE input_mutex);

// Install/remove the read-only reconciliation hook on the client's own
// simulation tick. MinHook must already be initialized.
bool AcBridge_InstallCharacterCaptureHook();
bool AcBridge_RemoveCharacterCaptureHook();

// Re-query the live client-authored character state and exact native cost
// inputs for one semantic ordinary-advancement request. This never dispatches.
bool AcBridge_QueryCharacterOperationObservation(
    uint32_t player_iid, uint32_t operation, uint32_t target_id,
    AcCharacterOperationObservation* out);
