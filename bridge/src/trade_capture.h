// trade_capture.h -- v144 (#3019): retail's secure trade (ClientTradeSystem), published for UE and driven
// by UE's requests through ClientTradeSystem's own calls (re/offsets/trade.md).
#pragma once

#include <windows.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_TradeInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_TradeShutdown();
// Between frames (Device::DoFrameSleep), as the barber: publish the session and apply UE's request.
void AcBridge_TickTrade(AcBridgeShared* shared);
// Checks the calls' prologues; false leaves trade in the client (VALID stays clear). No detours.
bool AcBridge_InstallTrade();
// Removes the trade event detours under the eject park. Refuses (false) while a call is in flight, when a
// thread other than the render thread was ever seen in one, or when MinHook refused a removal (some may be
// gone then: AcBridge_InstallTrade re-arms exactly those, as it skips a detour still in place).
bool AcBridge_RemoveTradeHooks(DWORD renderThreadId);
