// audio_mode_policy.h -- pure ADR 0025 audio ownership transition policy.
#pragma once

#include <stdint.h>
#include "ac_bridge_protocol.h"

struct AcAudioModePolicyState {
    uint32_t flags;
    uint32_t fault_code;
    uint32_t suppress_cutover_seq;
    uint32_t pending_drain_gen;
    uint32_t pending_drain_mode;
    uint32_t acked_mode_gen;
    uint32_t acked_mode;
    uint32_t suppressed;
    uint32_t bump_generation;
    uint32_t rejected;
};

// mode_gen is a wrapping uint32 sequence. The producer advances it by a bounded
// amount, so signed subtraction gives the usual serial-number ordering across wrap.
static inline int AcAudio_ModeGenIsNewer(uint32_t mode_gen, uint32_t last_mode_gen)
{
    if (mode_gen == 0u) return 0;
    return (int32_t)(mode_gen - last_mode_gen) > 0;
}

static inline int AcAudio_ModeRequestActionable(
    uint32_t mode_gen,
    uint32_t desired_mode,
    uint32_t last_mode_gen,
    uint32_t last_mode,
    int allow_same_generation_mode_change)
{
    if (mode_gen == 0u) return 0;
    const int32_t distance = (int32_t)(mode_gen - last_mode_gen);
    return distance > 0 || (allow_same_generation_mode_change &&
                            distance == 0 && desired_mode != last_mode);
}

static inline int AcAudio_ModeRequestDeferredByPending(
    uint32_t mode_gen,
    uint32_t desired_mode,
    uint32_t pending_drain_gen,
    uint32_t pending_drain_mode)
{
	if (pending_drain_gen == 0u ||
		(mode_gen == pending_drain_gen && desired_mode == pending_drain_mode))
		return 0;
	// A newer REPLAY request is the fail-closed cancellation of an in-flight EMITTING
	// transition. Suppression is already armed, so replacing the pending identity keeps
	// the client silent and completes the same drain under the safer owner. Every other
	// differing request remains serialized behind the active drain.
	if (pending_drain_mode == AC_AUDIO_MODE_EMITTING &&
		desired_mode == AC_AUDIO_MODE_REPLAY &&
		AcAudio_ModeGenIsNewer(mode_gen, pending_drain_gen))
		return 0;
	return 1;
}

static inline int AcAudio_SameGenerationFallbackAllowed(
    uint32_t acked_mode_gen,
    uint32_t acked_mode,
    uint32_t flags,
    uint32_t last_mode_gen,
    uint32_t pending_drain_gen,
    int require_newer_after_reset)
{
    return !require_newer_after_reset && pending_drain_gen == 0u &&
           acked_mode_gen != 0u && acked_mode_gen == last_mode_gen &&
           acked_mode == AC_AUDIO_MODE_REJECTED && (flags & AC_AUDIO_FAULT) == 0u;
}

static inline int AcAudio_SameGenerationFallbackAccepted(
    uint32_t mode_gen,
    uint32_t desired_mode,
    uint32_t last_mode_gen,
    uint32_t last_mode,
    int allow_same_generation_fallback)
{
    return allow_same_generation_fallback && mode_gen != 0u &&
           mode_gen == last_mode_gen && desired_mode != last_mode;
}

enum AcAudioEgressDisposition {
    AC_AUDIO_EGRESS_FOREIGN = 0,
    AC_AUDIO_EGRESS_AUTHORIZED = 1,
    AC_AUDIO_EGRESS_MODE_VIOLATION = 2,
};

static inline AcAudioEgressDisposition AcAudio_ClassifyEgress(
    uintptr_t actual_return,
    uintptr_t authorized_return,
    int direct_emission_authorized)
{
    if (authorized_return == 0u || actual_return != authorized_return)
        return AC_AUDIO_EGRESS_FOREIGN;
    return direct_emission_authorized ? AC_AUDIO_EGRESS_AUTHORIZED
                                      : AC_AUDIO_EGRESS_MODE_VIOLATION;
}

static inline int AcAudio_DrainEvidenceComplete(
    int ring_snapshot_complete,
    int all_live_voices_retained,
    int all_stop_refs_acquired,
    int all_stop_and_rewind_succeeded)
{
    return ring_snapshot_complete && all_live_voices_retained &&
           all_stop_refs_acquired && all_stop_and_rewind_succeeded;
}

static inline int AcAudio_MayReleaseRetainedDropouts(int ring_snapshot_complete)
{
    return ring_snapshot_complete != 0;
}

static inline int AcAudio_ResetRequestUnresolved(
    int request_pointer_present,
    int coherent_request_read)
{
    return request_pointer_present && !coherent_request_read;
}

static inline AcAudioModePolicyState AcAudio_ApplyDrainStallFault(
    AcAudioModePolicyState state,
    uint32_t sound_event_seq)
{
    const int was_suppressed = (state.flags & AC_AUDIO_SUPPRESSED) != 0u;
    state.flags &= ~(uint32_t)(AC_AUDIO_RING_DRAINED | AC_AUDIO_EMITTING);
    state.flags |= AC_AUDIO_SUPPRESSED | AC_AUDIO_FAULT;
    state.fault_code = AC_AUDIO_FAULT_DRAIN_STALL;
    state.pending_drain_gen = 0u;
    state.pending_drain_mode = AC_AUDIO_MODE_REJECTED;
    state.suppressed = 1u;
    if (!was_suppressed) state.suppress_cutover_seq = sound_event_seq;
    return state;
}

// Apply one already-actionable request to the bridge-owned control mirror. The
// caller performs the render-thread suppression store, generation bump, and
// seqlocked publication described by the returned state.
static inline AcAudioModePolicyState AcAudio_ApplyModeRequest(
    AcAudioModePolicyState state,
    uint32_t desired_mode,
    uint32_t mode_gen,
    uint32_t sound_event_seq)
{
    state.bump_generation = 0u;
    state.rejected = 0u;

    if (desired_mode == AC_AUDIO_MODE_REPLAY) {
        const int was_suppressed = (state.flags & AC_AUDIO_SUPPRESSED) != 0u;
        state.flags &= ~(uint32_t)(AC_AUDIO_FAULT | AC_AUDIO_RING_DRAINED |
                                  AC_AUDIO_EMITTING);
        state.flags |= AC_AUDIO_SUPPRESSED;
        state.fault_code = AC_AUDIO_FAULT_NONE;
        state.pending_drain_gen = mode_gen;
        state.pending_drain_mode = AC_AUDIO_MODE_REPLAY;
        state.suppressed = 1u;
        state.bump_generation = 1u;
        if (!was_suppressed) state.suppress_cutover_seq = sound_event_seq;
        return state;
    }

    if (desired_mode == AC_AUDIO_MODE_EMITTING) {
        // Keep direct playback muted until the retained client voices have been
        // Stop/rewound. Preserve the REPLAY cutover until EMITTING is certified:
        // a dirty-egress rejection or a newer REPLAY cancellation must retain the
        // existing half-open ownership boundary.
        state.flags &= ~(uint32_t)(AC_AUDIO_FAULT | AC_AUDIO_RING_DRAINED |
                                   AC_AUDIO_EMITTING);
        state.flags |= AC_AUDIO_SUPPRESSED;
        state.fault_code = AC_AUDIO_FAULT_NONE;
        state.pending_drain_gen = mode_gen;
        state.pending_drain_mode = AC_AUDIO_MODE_EMITTING;
        state.suppressed = 1u;
        state.bump_generation = 1u;
        return state;
    }

    // Unknown modes are capability rejections. Preserve the established audible
    // state and sticky fault, but cancel any pending drain this request superseded.
    state.pending_drain_gen = 0u;
    state.pending_drain_mode = AC_AUDIO_MODE_REJECTED;
    state.acked_mode_gen = mode_gen;
    state.acked_mode = AC_AUDIO_MODE_REJECTED;
    state.suppressed = (state.flags & AC_AUDIO_SUPPRESSED) != 0u ? 1u : 0u;
    state.rejected = 1u;
    return state;
}

// A dirty resident sentinel makes direct emission unsafe. Reject the pending
// EMITTING transaction while restoring the already-established REPLAY state;
// the UE side will issue a newer REPLAY generation after observing REJECTED.
static inline AcAudioModePolicyState AcAudio_RejectEmissionForDirtyEgress(
    AcAudioModePolicyState state,
    uint32_t rejected_gen)
{
    state.flags &= ~(uint32_t)(AC_AUDIO_EMITTING | AC_AUDIO_FAULT |
                               AC_AUDIO_EGRESS_CLEAN);
    state.flags |= AC_AUDIO_SUPPRESSED | AC_AUDIO_RING_DRAINED;
    state.fault_code = AC_AUDIO_FAULT_NONE;
    state.acked_mode_gen = rejected_gen;
    state.acked_mode = AC_AUDIO_MODE_REJECTED;
    state.pending_drain_gen = 0u;
    state.pending_drain_mode = AC_AUDIO_MODE_REJECTED;
    state.suppressed = 1u;
    state.rejected = 1u;
    return state;
}

// A resident sentinel violation may arrive immediately after an EMITTING ack was
// published. Re-close the ownership boundary and invalidate that ack immediately;
// waiting for the next render tick would leave a certified direct-emission window.
// A pending REPLAY cancellation is preserved so its drain can finish normally.
static inline AcAudioModePolicyState AcAudio_ApplyEgressViolation(
    AcAudioModePolicyState state,
    uint32_t sound_event_seq)
{
    const int was_suppressed = (state.flags & AC_AUDIO_SUPPRESSED) != 0u;
    state.flags &= ~(uint32_t)(AC_AUDIO_EMITTING | AC_AUDIO_RING_DRAINED |
                               AC_AUDIO_EGRESS_CLEAN);
    state.flags |= AC_AUDIO_SUPPRESSED;
    state.suppressed = 1u;
    if (!was_suppressed)
        state.suppress_cutover_seq = sound_event_seq;

    if (state.pending_drain_gen != 0u &&
        state.pending_drain_mode == AC_AUDIO_MODE_EMITTING) {
        state.acked_mode_gen = state.pending_drain_gen;
        state.acked_mode = AC_AUDIO_MODE_REJECTED;
        state.pending_drain_gen = 0u;
        state.pending_drain_mode = AC_AUDIO_MODE_REJECTED;
        state.rejected = 1u;
    } else if (state.pending_drain_gen == 0u &&
               (state.acked_mode == AC_AUDIO_MODE_EMITTING ||
                state.acked_mode == AC_AUDIO_MODE_REPLAY)) {
        state.acked_mode = AC_AUDIO_MODE_REJECTED;
        state.rejected = 1u;
    }
    return state;
}

static inline AcAudioModePolicyState AcAudio_CompleteModeDrain(
    AcAudioModePolicyState state,
    uint32_t drained_mode,
    uint32_t drained_gen)
{
    state.acked_mode_gen = drained_gen;
    state.acked_mode = drained_mode;
    state.pending_drain_gen = 0u;
    state.pending_drain_mode = AC_AUDIO_MODE_REJECTED;
    if (drained_mode == AC_AUDIO_MODE_REPLAY) {
        state.flags |= AC_AUDIO_SUPPRESSED | AC_AUDIO_RING_DRAINED;
        state.flags &= ~(uint32_t)AC_AUDIO_EMITTING;
        state.suppressed = 1u;
    } else if (drained_mode == AC_AUDIO_MODE_EMITTING) {
        state.flags &= ~(uint32_t)(AC_AUDIO_SUPPRESSED | AC_AUDIO_RING_DRAINED);
        state.flags |= AC_AUDIO_EMITTING;
        state.suppress_cutover_seq = 0u;
        state.suppressed = 0u;
    }
    return state;
}
