// social_capture.h -- ADR 0034 client-authored Social snapshots.
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_SocialInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_SocialShutdown();
void AcBridge_UpdateSocial(
    AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame);
void AcBridge_TickSocialOperations(
    AcBridgeShared* shared, uint32_t player_iid);
bool AcBridge_InstallSocialHooks();
bool AcBridge_RemoveSocialHooks();
