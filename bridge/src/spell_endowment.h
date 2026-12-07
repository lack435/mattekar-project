#pragma once

#include <windows.h>

#include "ac_bridge_protocol.h"

// v146 (#3209): the spell-bar endowment, a wielded caster's built-in spell on retail's spell bar
// (re/offsets/action-bar.md "Endowment"). Initialize takes the request channel over (a request written
// for an earlier bridge is never applied); Tick, on the EndScene thread after the action bar's capture,
// applies UE's request (SELECT: retail's click on the icon; CAST: ItemHolder::UseObject(item, 1, 1), as
// retail's Cast) and publishes the endowment, seqlocked and only on change.
void AcBridge_SpellEndowmentInitialize(AcBridgeShared* shared, HANDLE input_mutex);
void AcBridge_TickSpellEndowment(AcBridgeShared* shared, uint32_t player_iid);
