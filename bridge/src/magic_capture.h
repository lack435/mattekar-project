// magic_capture.h -- ADR 0035 learned-spell and active-effect snapshot.
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

void AcBridge_UpdateMagic(
    AcBridgeShared* shared, uint32_t player_iid, uint64_t observed_frame);

// The client's own helpful bit for one spell (CSpellBase bitfield 0x04, the rule the Magic
// window uses). False when the spell is not in the client's table. Any thread that may read
// the spell table (the game thread in practice).
bool AcBridge_FindSpellHelpful(uintptr_t module_base, uint32_t spell_id, bool* out_helpful);

// Whether the local player (player_iid) has learned spell_id: 1 yes, 0 no, -1 the spellbook could
// not be read. A bounded, SEH-guarded walk of the player's CACQualities spellbook (the table the
// learned-spell capture reads). EndScene or game thread.
int AcBridge_IsSpellLearned(uintptr_t module_base, uint32_t player_iid, uint32_t spell_id);
