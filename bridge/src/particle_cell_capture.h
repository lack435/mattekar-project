#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

// Passive EndScene read, before PublishBegin. No native calls or pointers cross IPC.
void AcBridge_GatherParticleCells(uintptr_t base, uint32_t epoch, bool ready,
    bool inWorld, AcParticleCellFrame* out);
