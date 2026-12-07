// preworld_capture.h -- ADR 0020 authoritative pre-world transport.
#pragma once

#include <windows.h>
#include "ac_bridge_protocol.h"

void AcBridge_PreWorldInitialize(AcBridgeShared* shared, HANDLE input_mutex);
bool AcBridge_InstallPreWorldHooks();
// allow_dispatch=false publishes the roster/catalog but REFUSES to call into the
// client. Pass false from any caller that cannot guarantee it is off the client's
// EndScene stack (#877). The refusal terminal depends on how far the operation got:
//   not yet dispatched      -> UNAVAILABLE   / NATIVE_NOT_READY (never started)
//   staged submit/confirm   -> INDETERMINATE / NATIVE_NOT_READY (stage 0 already
//                              ran, so client state is partially mutated)
void AcBridge_TickPreWorld(AcBridgeShared* shared, bool allow_dispatch);
void AcBridge_PreWorldShutdown();
