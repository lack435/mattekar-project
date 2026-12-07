#include "ac_bridge_writer_liveness.h"

int main() {
    // A per-process-instance start token (the client's OS process creation time). Distinct
    // values stand for distinct process instances, even at the same pid (reuse).
    const uint64_t kTokenA = 0x01D9ABCD12340000ull;
    const uint64_t kTokenB = 0x01D9ABCD99990000ull; // a DIFFERENT process at the same pid

    // A known pid whose process instance is unchanged (same nonzero token) is starved: hold.
    if (!AcBridge_ShouldHoldStarvedWriter(/*pid_known=*/true, kTokenA, kTokenA)) return 1;
    // Token 0 means the process has exited (or its times are unreadable): a genuine loss.
    if (AcBridge_ShouldHoldStarvedWriter(true, kTokenA, 0ull)) return 2;
    // A differing current token means the pid was reused by another process: not our writer.
    if (AcBridge_ShouldHoldStarvedWriter(true, kTokenA, kTokenB)) return 3;
    // An unreadable pid is uncertain: do not hold (fall through to teardown).
    if (AcBridge_ShouldHoldStarvedWriter(false, kTokenA, kTokenA)) return 4;
    // A zero mirrored token (nothing recorded) never holds, even against a live current token.
    if (AcBridge_ShouldHoldStarvedWriter(true, 0ull, kTokenA)) return 5;
    return 0;
}
