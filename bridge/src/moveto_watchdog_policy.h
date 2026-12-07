// moveto_watchdog_policy.h -- the pure rules of the v151 player move-to (#3449), kept apart from the client reads
// so a policy test runs them without a client (re/offsets/move-to.md).
#pragma once

#include <stdint.h>

#include "ac_bridge_protocol.h"

// MoveToManager's pending node that walks toward the target (retail MovementTypes MoveToPosition). The other node
// a move-to queues is the final turn (TurnToHeading, 9), which makes no distance progress and is never cancelled.
static const uint32_t AC_MOVE_TO_NODE_MOVE_TO_POSITION = 7u;
// How far the player may drift (pushing along a wall, a collision nudge) and still count as standing in place.
static const float AC_MOVE_TO_STILL_METERS = 0.5f;

// One frame's read of the player's MoveToManager.
struct AcMoveToObservation {
    bool bValid = false;              // the player and its MoveToManager were read
    bool bPlayerAbsent = false;       // no player object (out of world): a confirmed end, unlike a failed read
    uint32_t MovementType = 0u;       // 0 when no move-to is in flight
    uint32_t ObjectId = 0u;           // sought_object_id
    uint32_t NodeType = 0u;           // the head pending node's type, 0 with none
    uint32_t FailProgressCount = 0u;  // frames the client found no progress since the last progress
    double StalledSeconds = 0.0;      // Timer::cur_time - previous_distance_time
    double StillSeconds = 0.0;        // how long the player has stayed within AC_MOVE_TO_STILL_METERS (AcMoveTo_UpdateStill)
};

// Where the player stood when the bridge last saw it move, and when (Timer::cur_time).
struct AcMoveToStill {
    bool bAnchored = false;
    uint32_t Cell = 0u;
    float Origin[3] = {};
    double Since = 0.0;
};

// How long the player has stood within AC_MOVE_TO_STILL_METERS during the move-to in flight. Origins are
// landblock-local, so a new landblock (or no move-to) starts over from here.
inline double AcMoveTo_UpdateStill(AcMoveToStill& Still, bool bActive, uint32_t Cell, const float (&Origin)[3],
                                   double Now) {
    if (!bActive) {
        Still.bAnchored = false;
        return 0.0;
    }
    const float Dx = Origin[0] - Still.Origin[0];
    const float Dy = Origin[1] - Still.Origin[1];
    const float Dz = Origin[2] - Still.Origin[2];
    if (!Still.bAnchored || (Cell >> 16) != (Still.Cell >> 16) ||
        Dx * Dx + Dy * Dy + Dz * Dz > AC_MOVE_TO_STILL_METERS * AC_MOVE_TO_STILL_METERS) {
        Still.bAnchored = true;
        Still.Cell = Cell;
        Still.Origin[0] = Origin[0];
        Still.Origin[1] = Origin[1];
        Still.Origin[2] = Origin[2];
        Still.Since = Now;
        return 0.0;
    }
    return Now - Still.Since;
}

// Retail's progress check (MoveToManager::CheckProgressMade) counts the frames that make no progress but never
// stops the move. Cancel one that is walking, that the client itself has found making no progress for the stall
// time, while the player has stood in place for as long. A chase of a target that keeps pace also fails the
// client's check, but the player is running, so it is never cancelled.
inline bool AcMoveTo_ShouldCancel(const AcMoveToObservation& Observation) {
    const double StallSeconds = static_cast<double>(AC_PLAYER_MOVE_TO_STALL_MS) / 1000.0;
    return Observation.bValid && Observation.MovementType != 0u &&
        Observation.NodeType == AC_MOVE_TO_NODE_MOVE_TO_POSITION && Observation.FailProgressCount > 0u &&
        Observation.StalledSeconds >= StallSeconds && Observation.StillSeconds >= StallSeconds;
}

inline uint32_t AcMoveTo_StalledMs(double StalledSeconds) {
    if (!(StalledSeconds > 0.0)) {
        return 0u;
    }
    if (StalledSeconds >= 4294967.0) {
        return 0xFFFFFFFFu;
    }
    return static_cast<uint32_t>(StalledSeconds * 1000.0);
}

inline void AcMoveTo_RecordEnd(AcPlayerMoveTo& State, uint32_t Reason) {
    State.end_reason = Reason;
    State.end_object_id = State.object_id;
    State.end_movement_type = State.movement_type;
    State.end_generation = State.end_generation + 1u == 0u ? 1u : State.end_generation + 1u;
}

// Folds one frame into the published state. Previous is the last published value; bCancelled says the bridge
// cancelled the move-to it observed in Observation this frame (the move-to is gone afterwards).
inline AcPlayerMoveTo AcMoveTo_Advance(const AcPlayerMoveTo& Previous, const AcMoveToObservation& Observation,
                                       bool bCancelled) {
    AcPlayerMoveTo State = Previous;
    if (!Observation.bValid && !Observation.bPlayerAbsent) {
        // A read that failed says nothing about the move-to: hold it as last seen and record no end.
        State.flags = Previous.flags & ~static_cast<uint32_t>(AC_PLAYER_MOVE_TO_VALID);
        return State;
    }
    const bool bWasActive = (Previous.flags & AC_PLAYER_MOVE_TO_ACTIVE) != 0u;
    const bool bActive = Observation.bValid && Observation.MovementType != 0u;
    if (bWasActive && bActive &&
        (Observation.MovementType != Previous.movement_type || Observation.ObjectId != Previous.object_id)) {
        AcMoveTo_RecordEnd(State, AC_PLAYER_MOVE_TO_END_REPLACED);
    }
    if (bActive) {
        State.movement_type = Observation.MovementType;
        State.object_id = Observation.ObjectId;
        if (bCancelled) {
            AcMoveTo_RecordEnd(State, AC_PLAYER_MOVE_TO_END_BLOCKED);
        }
    } else if (bWasActive) {
        AcMoveTo_RecordEnd(State, AC_PLAYER_MOVE_TO_END_ENDED);
    }
    const bool bStillActive = bActive && !bCancelled;
    State.flags = (Observation.bValid ? AC_PLAYER_MOVE_TO_VALID : 0u) | (bStillActive ? AC_PLAYER_MOVE_TO_ACTIVE : 0u);
    if (!bStillActive) {
        State.movement_type = 0u;
        State.object_id = 0u;
    }
    State.stalled_ms = bStillActive ? AcMoveTo_StalledMs(Observation.StalledSeconds) : 0u;
    State.still_ms = bStillActive ? AcMoveTo_StalledMs(Observation.StillSeconds) : 0u;
    State.fail_progress_count = bStillActive ? Observation.FailProgressCount : 0u;
    return State;
}
