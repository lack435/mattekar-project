// book_capture.h -- v159 (#3987): the book retail's book window (gmBookUI) holds, published for UE, and UE's page
// turn and close applied through the window's own calls (re/offsets/book.md).
#pragma once

#include <windows.h>
#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_BookInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_BookShutdown();
// Between frames (Device::DoFrameSleep), as the chess board: publish the book and apply UE's request.
void AcBridge_TickBook(AcBridgeShared* shared);
// Checks the calls' prologues and the window's SetVisible slot (no detour); false leaves the book in the client
// (VALID stays clear).
bool AcBridge_InstallBook();
