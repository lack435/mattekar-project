#pragma once

#include "ac_bridge_protocol.h"

// Gather and publish the client-authored action bar and power meter (v35; jump in v89).
// Called only from the EndScene/render-thread frame pump. The producer gathers
// into private POD scratch under SEH, then seqlock-publishes only on change.
// `in_world == false` publishes an INVALID snapshot to clear stale UI state.
void AcBridge_UpdateActionBar(AcBridgeShared* shared, bool in_world);

// Validate `spell_id` against the active retail favorite tab and call the client's
// SpellCastSubMenu::SetSelected on the EndScene thread. Returns true only when the
// client selection field reflects the requested id after the call.
bool AcBridge_SelectFavoriteSpell(uint32_t spell_id);

// v146 (#3209): the spell bar shown now (magic stance): retail's gmSpellcastingUI and its open tab. EndScene
// thread only; false (and zeros) when the bar is not shown or does not read cleanly.
bool AcBridge_FindSpellBar(uintptr_t* out_spell_ui, uint32_t* out_open_tab);

// v146 (#3209): spell_id's metadata as the bar publishes a favorite's (name, description, icon, level;
// cached), with no cooldown. EndScene thread only; false (spell_id alone set) when the client's spell
// table does not read it.
bool AcBridge_ReadSpellMetadata(uint32_t spell_id, AcActionBarSpell* out);

// v112 (ADR 0035 P1, #2191): consume one UE spell-favorite request and answer it in
// shared->spell_favorite_ack. PLACE calls the client's gmSpellcastingUI::AddSpellShortcut on the open
// tab (insert, move or append, as retail's drop does); REMOVE calls SpellCastSubMenu::
// RemoveSpellFromMenu. EndScene thread only, just before AcBridge_UpdateActionBar, so the edited
// list is captured the same frame. A prologue mismatch or a fault turns the feature off for the
// session (every later request answers UNAVAILABLE).
void AcBridge_TickSpellFavoriteOperations(AcBridgeShared* shared, uint32_t player_iid);
