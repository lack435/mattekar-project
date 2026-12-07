#pragma once

#include <stdint.h>
#include <string.h>

#include "ac_bridge_protocol.h"

static inline uint64_t AcPreWorldDeletionJoin64(
        uint32_t lo, uint32_t hi) {
    return static_cast<uint64_t>(lo) |
           (static_cast<uint64_t>(hi) << 32);
}

static inline bool AcPreWorldDeletionNameValid(
        const char name[AC_PREWORLD_NAME_MAX]) {
    if (!name || name[0] == '\0') return false;
    for (uint32_t index = 0u;
         index < AC_PREWORLD_NAME_MAX; ++index) {
        const unsigned char value =
            static_cast<unsigned char>(name[index]);
        if (value == 0u) return true;
        if (value < 0x20u || value > 0x7Eu) return false;
    }
    return false;
}

static inline const AcPreWorldIdentity*
AcPreWorldDeletionFindIdentity(
        const AcPreWorldSnapshot& snapshot, uint32_t gid) {
    if (snapshot.header.identity_count >
            AC_PREWORLD_MAX_IDENTITIES) {
        return nullptr;
    }
    for (uint32_t index = 0u;
         index < snapshot.header.identity_count; ++index) {
        if (snapshot.identities[index].gid == gid) {
            return &snapshot.identities[index];
        }
    }
    return nullptr;
}

static inline uint32_t AcPreWorldDeletionValidateRequest(
        const AcPreWorldSnapshot& snapshot,
        const AcPreWorldOperationMailbox& mailbox,
        const AcPreWorldDeletionRequest& request) {
    if (request.schema != AC_PREWORLD_DELETION_REQUEST_SCHEMA ||
        request._reserved != 0u ||
        request.request_id_lo != mailbox.request_id_lo ||
        request.request_id_hi != mailbox.request_id_hi ||
        !AcPreWorldDeletionNameValid(request.confirmed_name)) {
        return AC_PREWORLD_ERROR_NAME_CONFIRMATION_MISMATCH;
    }
    const AcPreWorldIdentity* identity =
        AcPreWorldDeletionFindIdentity(snapshot, mailbox.target_gid);
    if (!identity ||
        (identity->flags & AC_PREWORLD_IDENTITY_VALID) == 0u) {
        return AC_PREWORLD_ERROR_INVALID_TARGET;
    }
    if ((identity->flags &
            AC_PREWORLD_IDENTITY_DELETE_ELIGIBLE) == 0u ||
        (identity->flags &
            (AC_PREWORLD_IDENTITY_SOFT_DELETED |
             AC_PREWORLD_IDENTITY_DELETED_SET)) != 0u ||
        identity->greyed_seconds != 0u) {
        return AC_PREWORLD_ERROR_NOT_ELIGIBLE;
    }
    if ((identity->flags &
            AC_PREWORLD_IDENTITY_DISPLAY_NAME_VALID) == 0u ||
        !AcPreWorldDeletionNameValid(identity->display_name) ||
        strcmp(identity->display_name,
               request.confirmed_name) != 0) {
        return AC_PREWORLD_ERROR_NAME_CONFIRMATION_MISMATCH;
    }
    return AC_PREWORLD_ERROR_NONE;
}

static inline uint32_t AcPreWorldDeletionValidateEnvelope(
        const AcPreWorldSnapshot& snapshot,
        uint32_t current_bridge_epoch,
        const AcPreWorldOperationMailbox& mailbox,
        const AcPreWorldDeletionRequest& request) {
    if (mailbox.bridge_epoch != current_bridge_epoch ||
        snapshot.header.bridge_epoch != current_bridge_epoch) {
        return AC_PREWORLD_ERROR_STALE_BRIDGE_EPOCH;
    }
    if (AcPreWorldDeletionJoin64(
            mailbox.expected_generation_lo,
            mailbox.expected_generation_hi) !=
        AcPreWorldDeletionJoin64(
            snapshot.header.generation_lo,
            snapshot.header.generation_hi)) {
        return AC_PREWORLD_ERROR_STALE_GENERATION;
    }
    if ((snapshot.header.flags &
            (AC_PREWORLD_SNAPSHOT_VALID |
             AC_PREWORLD_SNAPSHOT_COMPLETE |
             AC_PREWORLD_SNAPSHOT_STALE |
             AC_PREWORLD_SNAPSHOT_OVERFLOW |
             AC_PREWORLD_SNAPSHOT_MALFORMED)) !=
            (AC_PREWORLD_SNAPSHOT_VALID |
             AC_PREWORLD_SNAPSHOT_COMPLETE) ||
        snapshot.header.mode !=
            AC_PREWORLD_MODE_CHARACTER_LIST ||
        (snapshot.header.availability &
            AC_PREWORLD_AVAILABLE_DELETE) == 0u) {
        return AC_PREWORLD_ERROR_SNAPSHOT_UNAVAILABLE;
    }
    return AcPreWorldDeletionValidateRequest(
        snapshot, mailbox, request);
}

static inline bool AcPreWorldDeletionSucceeded(
        const AcPreWorldSnapshot& snapshot,
        uint64_t submitted_generation, uint32_t target_gid) {
    const uint64_t observed_generation =
        AcPreWorldDeletionJoin64(
            snapshot.header.generation_lo,
            snapshot.header.generation_hi);
    if (observed_generation <= submitted_generation ||
        (snapshot.header.flags &
            (AC_PREWORLD_SNAPSHOT_VALID |
             AC_PREWORLD_SNAPSHOT_COMPLETE |
             AC_PREWORLD_SNAPSHOT_STALE |
             AC_PREWORLD_SNAPSHOT_OVERFLOW |
             AC_PREWORLD_SNAPSHOT_MALFORMED)) !=
            (AC_PREWORLD_SNAPSHOT_VALID |
             AC_PREWORLD_SNAPSHOT_COMPLETE) ||
        snapshot.header.mode !=
            AC_PREWORLD_MODE_CHARACTER_LIST) {
        return false;
    }
    const AcPreWorldIdentity* identity =
        AcPreWorldDeletionFindIdentity(snapshot, target_gid);
    return identity != nullptr &&
        (identity->flags &
            (AC_PREWORLD_IDENTITY_VALID |
             AC_PREWORLD_IDENTITY_SOFT_DELETED)) ==
            (AC_PREWORLD_IDENTITY_VALID |
             AC_PREWORLD_IDENTITY_SOFT_DELETED) &&
        (identity->flags &
            (AC_PREWORLD_IDENTITY_ENTER_ELIGIBLE |
             AC_PREWORLD_IDENTITY_DELETE_ELIGIBLE)) == 0u &&
        identity->greyed_seconds != 0u;
}
