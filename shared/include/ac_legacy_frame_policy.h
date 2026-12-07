// ac_legacy_frame_policy.h -- portable ADR 0022 descriptor/slot validation.
#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

enum AcLegacyDescriptorValidation {
    AC_LEGACY_VALIDATE_OK = 0,
    AC_LEGACY_VALIDATE_VERSION = 1,
    AC_LEGACY_VALIDATE_FLAGS = 2,
    AC_LEGACY_VALIDATE_IDENTITY = 3,
    AC_LEGACY_VALIDATE_SEQUENCE = 4,
    AC_LEGACY_VALIDATE_DIMENSIONS = 5,
    AC_LEGACY_VALIDATE_FORMAT = 6,
    AC_LEGACY_VALIDATE_SLOT = 7,
};

#define AC_LEGACY_ENTRY_DEADLINE_MS 100u
// Allow hidden-client radius restoration and the first rendered/read-back frame,
// below the 3 s writer-stall guard. Terrain texture upgrades no longer gate entry.
#define AC_LEGACY_HIDDEN_CLIENT_RESTORE_DEADLINE_MS 2000u
#define AC_LEGACY_SOFT_STALE_MS 350u
#define AC_LEGACY_HARD_STALE_MS 980u
#define AC_LEGACY_PORTAL_HARD_STALE_MS 5000u
#define AC_LEGACY_CAPTURE_INTERVAL_MS 33u
#define AC_LEGACY_ACTIVE_CAPTURE_INTERVAL_MS 10u
#define AC_LEGACY_CAPTURE_BACKOFF_AFTER 3u
#define AC_LEGACY_CAPTURE_MAX_BACKOFF_MS 1000u
#define AC_LEGACY_PERFORMANCE_SAMPLE_CAPACITY 256u

typedef struct AcLegacyCapturePipelineState {
    int32_t pending_target;
    uint32_t pending_capture_tick_ms;
    uint32_t request_seq;
} AcLegacyCapturePipelineState;

static inline void AcLegacy_CapturePipelineReset(
        AcLegacyCapturePipelineState* state) {
    if (!state) return;
    state->pending_target = -1;
    state->pending_capture_tick_ms = 0u;
    state->request_seq = 0u;
}

/* Observing a different request invalidates any staged pixels immediately,
 * even when the next capture attempt is cadence-delayed. */
static inline int AcLegacy_CaptureObserveRequest(
        AcLegacyCapturePipelineState* state, uint32_t request_seq) {
    if (!state || state->request_seq == request_seq) return 0;
    state->request_seq = request_seq;
    state->pending_target = -1;
    state->pending_capture_tick_ms = 0u;
    return 1;
}

static inline uint32_t AcLegacy_Percentile95Index(uint32_t count) {
    if (count == 0u) return 0u;
    const uint32_t rank = (count * 95u + 99u) / 100u;
    return rank > 0u ? rank - 1u : 0u;
}

enum AcLegacyFrameFreshness {
    AC_LEGACY_FRESH = 0,
    AC_LEGACY_SOFT_STALE = 1,
    AC_LEGACY_HARD_STALE = 2,
};

static inline int AcLegacy_FrameSequenceAdvanced(uint32_t value,
                                                 uint32_t baseline) {
    return value != 0u && (int32_t)(value - baseline) > 0;
}

/* Why the consumer's WaitingForFreshFrame -> Original acceptance is (not) taken.
 * These mirror, in order, the descriptor-driven clauses of
 * UAcLegacyViewDomain::AcceptFreshFrame so a stuck-window snapshot can name the
 * exact predicate that rejected. The internal guards AcceptFreshFrame also has
 * (certification-frozen, null scratch/subsystem) are consumer state, not the
 * descriptor, so they are reported separately rather than folded in here. */
enum AcLegacyFreshFrameReason {
    AC_LEGACY_FRESH_ACCEPT = 0,             /* every clause passes */
    AC_LEGACY_FRESH_NO_DESCRIPTOR = 1,      /* null descriptor */
    AC_LEGACY_FRESH_NOT_PRESENT = 2,        /* AC_LEGACY_FRAME_PRESENT clear */
    AC_LEGACY_FRESH_REQUEST_MISMATCH = 3,   /* request_seq != the entry's request */
    AC_LEGACY_FRESH_SEQUENCE_NOT_ADVANCED = 4, /* frame_sequence <= entry baseline */
    AC_LEGACY_FRESH_ALREADY_ACCEPTED = 5,   /* frame_sequence already consumed */
};

/* Classify one descriptor against the entry's request/baseline the same way
 * AcceptFreshFrame does. Returns AC_LEGACY_FRESH_ACCEPT only when the consumer
 * would take the frame. Pure and side-effect free -- safe for the read-only
 * diagnostic and the acceptance path alike. */
static inline enum AcLegacyFreshFrameReason AcLegacy_ClassifyFreshFrame(
        const AcLegacyFrameDescriptor* d, uint32_t expected_request,
        uint32_t baseline_sequence, uint32_t accepted_sequence) {
    if (!d) return AC_LEGACY_FRESH_NO_DESCRIPTOR;
    if ((d->flags & AC_LEGACY_FRAME_PRESENT) == 0u)
        return AC_LEGACY_FRESH_NOT_PRESENT;
    if (d->request_seq != expected_request)
        return AC_LEGACY_FRESH_REQUEST_MISMATCH;
    if (!AcLegacy_FrameSequenceAdvanced(d->frame_sequence, baseline_sequence))
        return AC_LEGACY_FRESH_SEQUENCE_NOT_ADVANCED;
    if (d->frame_sequence == accepted_sequence)
        return AC_LEGACY_FRESH_ALREADY_ACCEPTED;
    return AC_LEGACY_FRESH_ACCEPT;
}

/* Stable ASCII token for a reason, for logs and the snapshot report. Never null. */
static inline const char* AcLegacy_FreshFrameReasonName(
        enum AcLegacyFreshFrameReason reason) {
    switch (reason) {
        case AC_LEGACY_FRESH_ACCEPT: return "accept";
        case AC_LEGACY_FRESH_NO_DESCRIPTOR: return "no_descriptor";
        case AC_LEGACY_FRESH_NOT_PRESENT: return "not_present";
        case AC_LEGACY_FRESH_REQUEST_MISMATCH: return "request_mismatch";
        case AC_LEGACY_FRESH_SEQUENCE_NOT_ADVANCED: return "sequence_not_advanced";
        case AC_LEGACY_FRESH_ALREADY_ACCEPTED: return "already_accepted";
    }
    return "unknown";
}

/* Dormant prewarm uses the bounded baseline cadence. Healthy active capture
 * may attempt more often to meet the player frame-rate gate. Persistent
 * failures on either path back off to one attempt per second rather than
 * retrying a synchronous GPU read every EndScene. */
static inline uint32_t AcLegacy_CaptureRetryDelayMs(uint32_t failures) {
    if (failures <= AC_LEGACY_CAPTURE_BACKOFF_AFTER) {
        return AC_LEGACY_CAPTURE_INTERVAL_MS;
    }
    uint32_t shift = failures - AC_LEGACY_CAPTURE_BACKOFF_AFTER;
    if (shift > 5u) shift = 5u;
    const uint32_t delay = AC_LEGACY_CAPTURE_INTERVAL_MS << shift;
    return delay < AC_LEGACY_CAPTURE_MAX_BACKOFF_MS
        ? delay : AC_LEGACY_CAPTURE_MAX_BACKOFF_MS;
}

static inline int AcLegacy_CaptureAttemptDue(uint32_t now_ms,
                                              uint32_t last_attempt_ms,
                                              uint32_t failures,
                                              int force) {
    if (last_attempt_ms == 0u) return 1;
    const uint32_t elapsed = now_ms - last_attempt_ms;
    return elapsed >= (force ? AC_LEGACY_CAPTURE_INTERVAL_MS
                             : AcLegacy_CaptureRetryDelayMs(failures));
}

static inline int AcLegacy_CaptureAttemptDueForMode(uint32_t now_ms,
                                                     uint32_t last_attempt_ms,
                                                     uint32_t failures,
                                                     int force,
                                                     int active) {
    if (last_attempt_ms == 0u) return 1;
    const uint32_t elapsed = now_ms - last_attempt_ms;
    const uint32_t delay = (active || force) && failures == 0u
        ? AC_LEGACY_ACTIVE_CAPTURE_INTERVAL_MS
        : AcLegacy_CaptureRetryDelayMs(failures);
    return elapsed >= delay;
}

/* ADR 0044 x ADR 0022: Reset recovery and prewarm advance only on an EndScene, a SIM_ONLY
 * client never calls EndScene, and UE refuses entry (so never raises the RAW request that
 * forces RENDER) until the producer is ready. Left alone, a device Reset or re-hide while
 * hidden leaves the producer RESETTING or PREWARMING forever. While a live consumer is
 * attached and the producer is not ready, ask for a rendered iteration exactly when the next
 * dormant attempt is due: recovery costs one rendered frame per attempt (~16 frames over
 * ~0.5 s), and a persistently failing readback backs off to one rendered frame per second. */
static inline int AcLegacy_RecoveryRenderDue(int consumer_ready, int resetting,
                                             uint32_t prewarms, uint32_t now_ms,
                                             uint32_t last_attempt_ms,
                                             uint32_t failures) {
    if (!consumer_ready) return 0;
    if (!resetting && prewarms >= AC_LEGACY_FRAME_PREWARM_READS) return 0;
    return AcLegacy_CaptureAttemptDueForMode(now_ms, last_attempt_ms, failures, 0, 0);
}

static inline int AcLegacy_IsProducerReady(
        const AcLegacyFrameDescriptor* d, uint32_t expected_epoch) {
    return d && d->frame_version == AC_LEGACY_FRAME_PROTOCOL_VERSION &&
        d->bridge_epoch != 0u && d->bridge_epoch == expected_epoch &&
        (d->flags & AC_LEGACY_FRAME_PRODUCER_READY) != 0u &&
        (d->flags & (AC_LEGACY_FRAME_FAILED | AC_LEGACY_FRAME_RESETTING |
                     AC_LEGACY_FRAME_PREWARMING)) == 0u &&
        d->prewarm_count >= AC_LEGACY_FRAME_PREWARM_READS;
}

static inline AcLegacyFrameFreshness AcLegacy_ClassifyFrameAge(
        uint32_t age_ms) {
    if (age_ms >= AC_LEGACY_HARD_STALE_MS) return AC_LEGACY_HARD_STALE;
    if (age_ms >= AC_LEGACY_SOFT_STALE_MS) return AC_LEGACY_SOFT_STALE;
    return AC_LEGACY_FRESH;
}

/* Portal transitions can temporarily starve D3D9 presentation while both
 * clients load the destination. Keep the ordinary fail-closed threshold for
 * all other stalls, and bound the portal exception well below its 30 second
 * destination-readiness fail-safe.
 *
 * #1441/#1413: the argument is the producer's *forward-progress* age -- the time
 * since its published frame_sequence last advanced -- NOT the accepted frame's
 * capture age. Under GPU contention a healthy producer publishes slowly (e.g.
 * ~3 fps) and the two-phase capture pipeline back-dates each accepted frame's
 * capture tick by ~2 EndScene calls, so accepted-capture age crosses this
 * threshold on a jitter spike even though the producer never actually stalled.
 * Progress age resets on every publish, so a slow-but-alive producer never trips
 * it and only a genuinely wedged producer (no publish for hard_stale_ms) does. */
static inline int AcLegacy_ShouldExitForFrameAge(uint32_t age_ms,
                                                 int portal_hold) {
    const uint32_t hard_stale_ms = portal_hold
        ? AC_LEGACY_PORTAL_HARD_STALE_MS : AC_LEGACY_HARD_STALE_MS;
    return age_ms >= hard_stale_ms;
}

/* The first publish can legitimately wait for hidden-client radius restoration
 * and readback. Once the producer advances, use the ordinary no-progress window.
 * The absolute cap applies throughout and stays below the writer-stall guard. */
#define AC_LEGACY_ENTRY_ABSOLUTE_DEADLINE_MS 2900u
static inline int AcLegacy_ShouldExitEntryForProgress(
        uint32_t elapsed_ms, uint32_t producer_no_progress_ms,
        int awaiting_first_publish) {
    const uint32_t stall_ms = awaiting_first_publish
        ? AC_LEGACY_HIDDEN_CLIENT_RESTORE_DEADLINE_MS : AC_LEGACY_HARD_STALE_MS;
    return producer_no_progress_ms >= stall_ms ||
        elapsed_ms >= AC_LEGACY_ENTRY_ABSOLUTE_DEADLINE_MS;
}

/* Consumer-acceptance watchdog (#1441). The producer-progress gate above keeps a
 * slow-but-alive producer in Original View, but it cannot see a consumer-side
 * stall: the producer keeps publishing fresh frames (frame_sequence advancing)
 * while the consumer repeatedly fails to read/upload them (a persistent
 * ReadLegacyFrame or texture-upload failure, or a sustained request mismatch),
 * which would otherwise freeze the view forever. This is the backstop for that
 * case: the producer is ahead of what we last accepted AND we have not accepted a
 * frame for at least the stall window. It is deliberately keyed on an
 * available-but-unconsumed frame -- never on the old accepted-capture age -- so a
 * merely slow producer (whose frames are consumed the same tick they appear) can
 * never trip it, and a portal pause (no newer frame published) leaves it dormant.
 * The window sits well above the worst healthy contended accept interval. */
#define AC_LEGACY_CONSUMER_ACCEPT_STALL_MS 2000u
static inline int AcLegacy_ShouldExitForConsumerStall(
        int producer_ahead, uint32_t no_accept_ms) {
    return producer_ahead && no_accept_ms >= AC_LEGACY_CONSUMER_ACCEPT_STALL_MS;
}

static inline AcLegacyDescriptorValidation AcLegacy_ValidateDescriptor(
        const AcLegacyFrameDescriptor* d, uint32_t expected_epoch,
        uint32_t expected_request, uint32_t baseline_sequence) {
    const uint32_t known = AC_LEGACY_FRAME_PRODUCER_READY |
        AC_LEGACY_FRAME_PRESENT | AC_LEGACY_FRAME_PREWARMING |
        AC_LEGACY_FRAME_RESETTING | AC_LEGACY_FRAME_FAILED |
        AC_LEGACY_FRAME_CLIENT_UI_HIDDEN;
    if (!d || d->frame_version != AC_LEGACY_FRAME_PROTOCOL_VERSION)
        return AC_LEGACY_VALIDATE_VERSION;
    if ((d->flags & ~known) != 0u ||
        (d->flags & (AC_LEGACY_FRAME_PRODUCER_READY |
                     AC_LEGACY_FRAME_PRESENT)) !=
            (AC_LEGACY_FRAME_PRODUCER_READY | AC_LEGACY_FRAME_PRESENT) ||
        (d->flags & (AC_LEGACY_FRAME_FAILED | AC_LEGACY_FRAME_RESETTING |
                     AC_LEGACY_FRAME_PREWARMING)) != 0u)
        return AC_LEGACY_VALIDATE_FLAGS;
    if (d->prewarm_count < AC_LEGACY_FRAME_PREWARM_READS ||
        d->failure != AC_LEGACY_FAILURE_NONE)
        return AC_LEGACY_VALIDATE_FLAGS;
    if (expected_epoch == 0u || expected_request == 0u ||
        d->bridge_epoch != expected_epoch || d->request_seq != expected_request)
        return AC_LEGACY_VALIDATE_IDENTITY;
    if (!AcLegacy_FrameSequenceAdvanced(d->frame_sequence, baseline_sequence))
        return AC_LEGACY_VALIDATE_SEQUENCE;
    if (d->width == 0u || d->height == 0u ||
        d->width > AC_LEGACY_FRAME_MAX_W || d->height > AC_LEGACY_FRAME_MAX_H ||
        d->pitch != d->width * 4u || d->pitch * d->height > AC_LEGACY_FRAME_MAX_BYTES)
        return AC_LEGACY_VALIDATE_DIMENSIONS;
    if ((d->format != 21u && d->format != 22u) ||
        d->color_space != AC_LEGACY_COLOR_SRGB)
        return AC_LEGACY_VALIDATE_FORMAT;
    if (d->slot_index >= AC_LEGACY_FRAME_SLOT_COUNT)
        return AC_LEGACY_VALIDATE_SLOT;
    return AC_LEGACY_VALIDATE_OK;
}

static inline int AcLegacy_SlotMatchesDescriptor(
        const AcLegacyFrameSlot* slot, const AcLegacyFrameDescriptor* d) {
    return slot && d && slot->request_seq == d->request_seq &&
        slot->bridge_epoch == d->bridge_epoch &&
        slot->frame_sequence == d->frame_sequence &&
        slot->width == d->width && slot->height == d->height &&
        slot->pitch == d->pitch && slot->format == d->format;
}
