// inscription_capture.h -- v161 (#4010): an item's inscription. The appraisal hook fills one AcItemInscriptionRecord
// beside each detail record (whether the item takes an inscription, who wrote it, whether this player may change it),
// and UE's inscription goes to the server through the client's own CM_Writing::Event_SetInscription, as retail's
// examine panel sends it (re/offsets/item-examine-panel.md "Inscription").
#pragma once

#include <windows.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_InscriptionInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_InscriptionShutdown();
// Checks the calls' prologues (no detour); false refuses every request UNAVAILABLE.
bool AcBridge_InstallInscription();
// Between frames, on the client's main thread: answer UE's request.
void AcBridge_TickInscription(AcBridgeShared* shared);
// From the SetAppraiseInfo hook, with the appraisal's profile (client main thread). Never faults out.
void AcBridge_FillItemInscription(uint32_t iid, void* profile, AcItemInscriptionRecord* record);
