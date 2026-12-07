#pragma once
#include <stdint.h>

// Execute a correlated favorite select+cast request. Selection is the authority:
// a rejected or stale favorite never reaches the raw cast lane.
template <typename SelectFn, typename CastFn>
bool DispatchFavoriteSpellCast(uint32_t spell_id, SelectFn select_spell, CastFn cast_spell) {
    if (spell_id == 0 || !select_spell(spell_id)) return false;
    cast_spell(spell_id);
    return true;
}
