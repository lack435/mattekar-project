#include "favorite_spell_cast_channel.h"

int main() {
    uint32_t selected = 0;
    uint32_t cast = 0;
    auto reject = [&](uint32_t id) { selected = id; return false; };
    auto accept = [&](uint32_t id) { selected = id; return true; };
    auto dispatch = [&](uint32_t id) { cast = id; };

    if (DispatchFavoriteSpellCast(0, accept, dispatch)) return 1;
    if (selected != 0 || cast != 0) return 2;
    if (DispatchFavoriteSpellCast(49, reject, dispatch)) return 3;
    if (selected != 49 || cast != 0) return 4;
    if (!DispatchFavoriteSpellCast(51, accept, dispatch)) return 5;
    if (selected != 51 || cast != 51) return 6;
    return 0;
}
