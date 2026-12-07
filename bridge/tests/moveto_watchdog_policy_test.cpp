#include <cassert>
#include <cstdint>

#include "ac_bridge_protocol.h"
#include "moveto_watchdog_policy.h"

static AcMoveToObservation Walking(uint32_t ObjectId, uint32_t FailProgressCount, double StalledSeconds) {
    AcMoveToObservation Observation{};
    Observation.bValid = true;
    Observation.MovementType = 6u;  // MoveToObject
    Observation.ObjectId = ObjectId;
    Observation.NodeType = AC_MOVE_TO_NODE_MOVE_TO_POSITION;
    Observation.FailProgressCount = FailProgressCount;
    Observation.StalledSeconds = StalledSeconds;
    Observation.StillSeconds = StalledSeconds;  // pressed against the obstacle the whole time
    return Observation;
}

int main() {
    const uint32_t door = 0x78C04032u;
    const uint32_t master = 0x800056B7u;

    // Cancel only a walking move-to the client itself found making no progress, once the stall time has passed.
    assert(AcMoveTo_ShouldCancel(Walking(door, 40u, 3.0)));
    assert(!AcMoveTo_ShouldCancel(Walking(door, 40u, 2.9)));
    assert(!AcMoveTo_ShouldCancel(Walking(door, 0u, 9.0)));  // progressing: the count resets on progress
    AcMoveToObservation Turning = Walking(door, 40u, 9.0);
    Turning.NodeType = 9u;  // the final TurnToHeading makes no distance progress by design
    assert(!AcMoveTo_ShouldCancel(Turning));
    AcMoveToObservation Idle = Walking(door, 40u, 9.0);
    Idle.MovementType = 0u;
    assert(!AcMoveTo_ShouldCancel(Idle));
    AcMoveToObservation Unread = Walking(door, 40u, 9.0);
    Unread.bValid = false;
    assert(!AcMoveTo_ShouldCancel(Unread));
    // A chase of a target that keeps pace fails the client's progress check too, but the player is running.
    AcMoveToObservation Chase = Walking(master, 400u, 9.0);
    Chase.StillSeconds = 0.4;
    assert(!AcMoveTo_ShouldCancel(Chase));

    // Stillness: measured from where the move-to found the player, restarted by real movement, a new landblock
    // or the end of the move-to; drift within half a metre (sliding along a wall) still counts as standing.
    AcMoveToStill Still{};
    const float Start[3] = {14.29f, -33.04f, 0.005f};
    const float Drift[3] = {14.31f, -33.03f, 0.005f};
    const float Moved[3] = {15.10f, -33.04f, 0.005f};
    const uint32_t cell = 0x8C0401ADu;
    assert(AcMoveTo_UpdateStill(Still, true, cell, Start, 100.0) == 0.0);
    assert(AcMoveTo_UpdateStill(Still, true, cell, Drift, 103.5) == 3.5);
    assert(AcMoveTo_UpdateStill(Still, true, cell, Moved, 104.0) == 0.0);
    assert(AcMoveTo_UpdateStill(Still, true, cell, Moved, 105.0) == 1.0);
    assert(AcMoveTo_UpdateStill(Still, true, 0x8C0501ADu, Moved, 106.0) == 0.0);  // another landblock
    assert(AcMoveTo_UpdateStill(Still, false, cell, Moved, 107.0) == 0.0);
    assert(AcMoveTo_UpdateStill(Still, true, 0x8C0501ADu, Moved, 108.0) == 0.0);   // a new move-to starts over

    // A move-to in flight is published with its target, stall and count.
    AcPlayerMoveTo State{};
    State = AcMoveTo_Advance(State, Walking(master, 5u, 1.25), false);
    assert(State.flags == (AC_PLAYER_MOVE_TO_VALID | AC_PLAYER_MOVE_TO_ACTIVE));
    assert(State.movement_type == 6u && State.object_id == master);
    assert(State.stalled_ms == 1250u && State.still_ms == 1250u && State.fail_progress_count == 5u);
    assert(State.end_generation == 0u);

    // The bridge's cancel ends it as BLOCKED in the same frame, and the next idle frame records nothing more.
    State = AcMoveTo_Advance(State, Walking(master, 90u, 3.5), true);
    assert(State.flags == AC_PLAYER_MOVE_TO_VALID);
    assert(State.end_generation == 1u && State.end_reason == AC_PLAYER_MOVE_TO_END_BLOCKED);
    assert(State.end_object_id == master && State.end_movement_type == 6u);
    assert(State.object_id == 0u && State.stalled_ms == 0u && State.fail_progress_count == 0u);
    State = AcMoveTo_Advance(State, Idle, false);
    assert(State.end_generation == 1u && State.flags == AC_PLAYER_MOVE_TO_VALID);

    // One the client ends itself (arrival, a key, a teleport) is ENDED.
    State = AcMoveTo_Advance(State, Walking(door, 0u, 0.1), false);
    State = AcMoveTo_Advance(State, Idle, false);
    assert(State.end_generation == 2u && State.end_reason == AC_PLAYER_MOVE_TO_END_ENDED);
    assert(State.end_object_id == door);

    // A move-to toward another target that takes over ends the first as REPLACED.
    State = AcMoveTo_Advance(State, Walking(door, 0u, 0.1), false);
    State = AcMoveTo_Advance(State, Walking(master, 0u, 0.1), false);
    assert(State.end_generation == 3u && State.end_reason == AC_PLAYER_MOVE_TO_END_REPLACED);
    assert(State.end_object_id == door && State.object_id == master);

    // A failed read holds the move-to in flight as last seen (only VALID drops) and records no end.
    State = AcMoveTo_Advance(State, AcMoveToObservation{}, false);
    assert(State.flags == AC_PLAYER_MOVE_TO_ACTIVE);
    assert(State.end_generation == 3u && State.object_id == master);
    State = AcMoveTo_Advance(State, Walking(master, 0u, 0.2), false);
    assert(State.flags == (AC_PLAYER_MOVE_TO_VALID | AC_PLAYER_MOVE_TO_ACTIVE) && State.end_generation == 3u);

    // Leaving the world (no player object) ends a move-to in flight.
    AcMoveToObservation Absent{};
    Absent.bPlayerAbsent = true;
    State = AcMoveTo_Advance(State, Absent, false);
    assert(State.flags == AC_PLAYER_MOVE_TO_NONE);
    assert(State.end_generation == 4u && State.end_reason == AC_PLAYER_MOVE_TO_END_ENDED);
    assert(State.end_object_id == master);

    // The generation never wraps to 0 (0 means no move-to has ended yet).
    State.end_generation = 0xFFFFFFFFu;
    State = AcMoveTo_Advance(State, Walking(door, 0u, 0.1), false);
    State = AcMoveTo_Advance(State, Idle, false);
    assert(State.end_generation == 1u);

    // The stall clock saturates and never goes negative.
    assert(AcMoveTo_StalledMs(-1.0) == 0u);
    assert(AcMoveTo_StalledMs(5000000.0) == 0xFFFFFFFFu);
    return 0;
}
