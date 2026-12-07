#include "spell_selection_channel.h"

int main() {
    SpellSelectionChannel channel;
    if (channel.Consume(4, 49u, true) != 0) return 1;
    if (channel.Consume(4, 49u, true) != 0) return 2;
    if (channel.Consume(5, 49u, true) != 49u) return 3;
    if (channel.Consume(5, 49u, true) != 0) return 4;
    if (channel.Consume(6, 0u, true) != 0) return 5;
    if (channel.Consume(7, 51u, false) != 0) return 6;
    if (channel.Consume(7, 51u, true) != 0) return 7;
    if (channel.Consume(8, 51u, true) != 51u) return 8;
    channel.Reset();
    if (channel.Consume(9, 496u, true) != 0) return 9;
    if (channel.Consume(10, 496u, true) != 496u) return 10;
    return 0;
}
