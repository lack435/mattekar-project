// ac_bridge_writer_liveness.h -- portable predicate for the UE consumer's writer-liveness
// decision (#1442).
//
// The consumer maps the client's shared section and, when frame_index stops advancing, must
// decide whether the writer is GONE or merely STARVED. Under GPU contention (#1413) the
// client's single thread is blocked in EndScene for hundreds of ms per frame, so its publish
// cadence collapses while the process, section and data stay perfectly valid. Keying "gone" on
// frames-per-second treats a starved-but-healthy writer as dead, disconnects it, and respawns
// every mirrored actor on recovery. The honest signal is writer LIVENESS: is the SAME client
// process instance we were mirroring still alive?
//
// Identity is (pid, start token), not pid alone: the OS reuses pids, so the caller pairs the pid
// with a per-process-instance start token (its OS process creation time, liveness-gated to 0
// once the process exits). A stall is held only while that token is nonzero and unchanged.
#pragma once

#include <stdint.h>

// True when a stalled writer should be HELD rather than torn down: its pid is known and the
// process instance we were mirroring is still alive -- a nonzero current start token that
// matches the one captured when we began mirroring it. A token of 0 (process gone, or its
// times were unreadable) or a differing token (the pid was reused by another process) is a
// genuine loss, not a starve.
inline bool AcBridge_ShouldHoldStarvedWriter(bool writer_pid_known, uint64_t mirrored_start_token,
                                             uint64_t current_start_token)
{
    return writer_pid_known && current_start_token != 0u &&
           current_start_token == mirrored_start_token;
}
