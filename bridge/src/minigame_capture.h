// minigame_capture.h -- v147 (#3225): retail's chess board (gmMiniGameUI and its GameBoardGrid), published for
// UE and driven by UE's requests through the window's own calls (re/offsets/minigame.md).
#pragma once

#include <windows.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_MiniGameInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_MiniGameShutdown();
// Between frames (Device::DoFrameSleep), as the trade: publish the session and apply UE's request.
void AcBridge_TickMiniGame(AcBridgeShared* shared);
// Checks the calls' prologues and installs the GameOver leaf detour; false leaves the board in the client
// (VALID stays clear).
bool AcBridge_InstallMiniGame();
// Removes the GameOver detour under the eject park. Refuses (false) while a call is in flight, when a thread
// other than the render thread was ever seen in one, or when MinHook refused the removal (AcBridge_InstallMiniGame
// re-arms it).
bool AcBridge_RemoveMiniGameHooks(DWORD renderThreadId);
