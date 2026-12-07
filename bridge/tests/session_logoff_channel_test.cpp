#include "session_logoff_channel.h"

int main() {
    SessionLogoffChannel channel;
    // Attach latch: whatever counter is already in shared memory must not log anyone off.
    if (channel.Consume(7, true)) return 1;
    if (channel.Consume(7, true)) return 2;  // heartbeat repeat, no change
    if (!channel.Consume(8, true)) return 3; // the edge is the request
    if (channel.Consume(8, true)) return 4;  // exactly once per change
    // Disabled/stale gate CONSUMES the edge rather than deferring it: a chord pressed while
    // UE input was off must not fire late, the frame input comes back.
    if (channel.Consume(9, false)) return 5;
    if (channel.Consume(9, true)) return 6;
    if (!channel.Consume(10, true)) return 7;
    // Wrapped counter: any change is an edge, including a decrease after a u32 wrap.
    if (!channel.Consume(9, true)) return 8;
    // Relogin: Reset re-latches so the logoff that ended the last session cannot replay
    // onto the character that logs in next.
    channel.Reset();
    if (channel.Consume(11, true)) return 9;
    if (!channel.Consume(12, true)) return 10;
    return 0;
}
