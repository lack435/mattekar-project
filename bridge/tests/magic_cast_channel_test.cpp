#include "magic_cast_channel.h"

int main() {
    MagicCastChannel channel;
    // Attach latches the pre-existing counter -- a stale value must NOT replay a cast.
    if (channel.Consume(7, 0x0006u, true) != 0) return 1;   // stale latch
    if (channel.Consume(7, 0x0006u, true) != 0) return 2;   // heartbeat/frame repeat is inert
    if (channel.Consume(8, 0x0006u, true) != 0x0006u) return 3; // first real change dispatches
    if (channel.Consume(8, 0x0006u, true) != 0) return 4;   // exactly once per change
    if (channel.Consume(9, 0u, true) != 0) return 5;        // zero/malformed rejected
    if (channel.Consume(10, 0x1234u, true) != 0x1234u) return 6; // client validates nonzero ids
    if (channel.Consume(11, 0x0007u, false) != 0) return 7; // disabled: consume seq, don't cast
    if (channel.Consume(11, 0x0007u, true) != 0) return 8;  // same seq after disabled: no replay
    if (channel.Consume(12, 0x0007u, true) != 0x0007u) return 9; // next change casts
    channel.Reset();
    // Relog: the first post-reset observation re-latches, so a lingering counter is inert.
    if (channel.Consume(13, 0x001Cu, true) != 0) return 10; // relog latch
    if (channel.Consume(14, 0x001Cu, true) != 0x001Cu) return 11;
    return 0;
}
