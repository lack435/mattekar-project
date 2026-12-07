#include "animation_emote_channel.h"

int main() {
    AnimationEmoteChannel channel;
    if (channel.Consume(7, AC_ANIMATION_EMOTE_NOD, true) != 0) return 1; // stale latch
    if (channel.Consume(7, AC_ANIMATION_EMOTE_NOD, true) != 0) return 2; // heartbeat repeat
    if (channel.Consume(8, AC_ANIMATION_EMOTE_NOD, true) != AC_ANIMATION_EMOTE_NOD) return 3;
    if (channel.Consume(8, AC_ANIMATION_EMOTE_NOD, true) != 0) return 4; // exactly once
    if (channel.Consume(9, 0xDEADBEEFu, true) != 0) return 5; // unknown
    if (channel.Consume(10, 0x430000EDu, true) != 0) return 6; // holdable state
    if (channel.Consume(11, AC_ANIMATION_EMOTE_CHEER, false) != 0) return 7; // disabled consumes
    if (channel.Consume(11, AC_ANIMATION_EMOTE_CHEER, true) != 0) return 8;
    channel.Reset();
    if (channel.Consume(12, AC_ANIMATION_EMOTE_LAUGH, true) != 0) return 9; // relog latch
    if (channel.Consume(13, AC_ANIMATION_EMOTE_LAUGH, true) != AC_ANIMATION_EMOTE_LAUGH) return 10;
    return 0;
}
