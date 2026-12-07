#pragma once

#include "ac_bridge_protocol.h"

// Gather the retail gmRadarUI semantic contact model into a pointer-free frame.
// Called only from the client's EndScene/render thread, before the shared-frame
// publish window. On any invalid/faulted source, Out remains zero/INVALID.
void AcBridge_CaptureRadar(AcRadarFrame* Out);
