#pragma once

#include <stdint.h>

enum AcPreWorldPublicationAction {
    AC_PREWORLD_PUBLICATION_NONE = 0,
    AC_PREWORLD_PUBLICATION_STALE = 1,
    AC_PREWORLD_PUBLICATION_FRESH = 2,
};

struct AcPreWorldPublicationPolicy {
    uint64_t candidate_hash;
    uint32_t same_candidate_ticks;
    uint32_t unstable_ticks;
    uint32_t last_stale_reason;
    bool last_publication_stale;
};

static inline AcPreWorldPublicationAction
AcPreWorldPublicationNoteUnstable(
        AcPreWorldPublicationPolicy& policy,
        uint32_t stale_reason) {
    if (policy.unstable_ticks != UINT32_MAX) {
        ++policy.unstable_ticks;
    }
    if (policy.unstable_ticks < 30u) {
        return AC_PREWORLD_PUBLICATION_NONE;
    }
    const bool reason_changed =
        stale_reason != policy.last_stale_reason;
    if (policy.last_publication_stale &&
        !reason_changed &&
        (policy.unstable_ticks % 300u) != 0u) {
        return AC_PREWORLD_PUBLICATION_NONE;
    }
    policy.last_publication_stale = true;
    policy.last_stale_reason = stale_reason;
    return AC_PREWORLD_PUBLICATION_STALE;
}

static inline AcPreWorldPublicationAction
AcPreWorldPublicationStep(
        AcPreWorldPublicationPolicy& policy,
        bool valid,
        uint64_t candidate_hash,
        bool content_changed,
        uint32_t stale_reason) {
    if (!valid) {
        policy.candidate_hash = 0u;
        policy.same_candidate_ticks = 0u;
        return AcPreWorldPublicationNoteUnstable(
            policy, stale_reason);
    }

    if (candidate_hash == policy.candidate_hash) {
        ++policy.same_candidate_ticks;
    } else {
        policy.candidate_hash = candidate_hash;
        policy.same_candidate_ticks = 1u;
    }
    if (policy.same_candidate_ticks < 2u) {
        return AcPreWorldPublicationNoteUnstable(
            policy, stale_reason);
    }
    policy.unstable_ticks = 0u;
    if (!content_changed && !policy.last_publication_stale) {
        return AC_PREWORLD_PUBLICATION_NONE;
    }
    policy.last_publication_stale = false;
    policy.last_stale_reason = 0u;
    return AC_PREWORLD_PUBLICATION_FRESH;
}
