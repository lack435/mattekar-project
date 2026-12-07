// barber_capture.h -- v139 (#2903): retail's barber page (gmBarberUI), published for UE and driven by
// UE's requests through retail's own barber calls.
#pragma once

#include <windows.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_BarberInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_BarberShutdown();
// Between frames (Device::DoFrameSleep), before the pre-world tick: publish the session and apply
// UE's request through the page's own calls.
void AcBridge_TickBarber(AcBridgeShared* shared);
// The open page's gmCG3DView (its preview figure is at + 8), or 0 while no barber page is open; the
// creation capture publishes the page through the creation channels while it is.
uintptr_t AcBridge_BarberOpenView();
bool AcBridge_InstallBarberHooks();
bool AcBridge_RemoveBarberHooks();
