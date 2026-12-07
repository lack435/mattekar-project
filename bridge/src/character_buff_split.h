// character_buff_split.h -- each character stat's helpful/harmful split (v107, #1926).
#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

// Fill `out`'s flags, counts and records for the player whose CACQualities is at `qualities`,
// against the complete snapshot just gathered from it. Game thread only (the UseTime capture):
// it calls the client's own InqAttribute / InqAttribute2nd / InqSkill on a scratch copy of the
// qualities. SEH-guarded; a fault disables the split for the rest of the bridge session.
void AcBridge_ComputeBuffSplit(uintptr_t module_base, uintptr_t qualities,
                               const AcCharacterSnapshot& snapshot,
                               AcCharacterBuffSplit* out);

// Forget a fault-disable (a fresh bridge attach).
void AcBridge_ResetBuffSplit();
