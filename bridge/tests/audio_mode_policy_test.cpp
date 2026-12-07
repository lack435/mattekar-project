#include <assert.h>
#include <stdint.h>

#include "audio_mode_policy.h"

static AcAudioModePolicyState BaseState() {
    AcAudioModePolicyState state = {};
    state.flags = AC_AUDIO_HOOKS_INSTALLED | AC_AUDIO_GATES_NEUTRAL |
                  AC_AUDIO_EGRESS_CLEAN;
    state.acked_mode_gen = 4u;
    state.acked_mode = AC_AUDIO_MODE_EMITTING;
    return state;
}

int main() {
    assert(AcAudio_ModeRequestActionable(1u, AC_AUDIO_MODE_REPLAY, 0u, 0u, 1));
    assert(!AcAudio_ModeRequestActionable(0u, AC_AUDIO_MODE_REPLAY, 0u, 0u, 1));
    assert(!AcAudio_ModeRequestActionable(7u, AC_AUDIO_MODE_REPLAY,
                                          7u, AC_AUDIO_MODE_REPLAY, 1));
    assert(AcAudio_ModeRequestActionable(7u, AC_AUDIO_MODE_EMITTING,
                                         7u, AC_AUDIO_MODE_REPLAY, 1));
    assert(!AcAudio_ModeRequestActionable(7u, AC_AUDIO_MODE_EMITTING,
                                          7u, AC_AUDIO_MODE_REPLAY, 0));
    assert(!AcAudio_ModeRequestActionable(6u, AC_AUDIO_MODE_REPLAY,
                                          7u, AC_AUDIO_MODE_REPLAY, 1));
    assert(AcAudio_ModeRequestActionable(1u, AC_AUDIO_MODE_REPLAY,
                                         UINT32_MAX, AC_AUDIO_MODE_REPLAY, 1));
    assert(AcAudio_ModeGenIsNewer(1u, UINT32_MAX));
    assert(!AcAudio_ModeGenIsNewer(UINT32_MAX, 1u));
    assert(!AcAudio_ModeGenIsNewer(0x80000001u, 1u));
    assert(!AcAudio_ModeRequestDeferredByPending(
        7u, AC_AUDIO_MODE_REPLAY, 0u, AC_AUDIO_MODE_REJECTED));
    assert(!AcAudio_ModeRequestDeferredByPending(
        7u, AC_AUDIO_MODE_REPLAY, 7u, AC_AUDIO_MODE_REPLAY));
    assert(AcAudio_ModeRequestDeferredByPending(
        7u, AC_AUDIO_MODE_EMITTING, 7u, AC_AUDIO_MODE_REPLAY));
	assert(!AcAudio_ModeRequestDeferredByPending(
		8u, AC_AUDIO_MODE_REPLAY, 7u, AC_AUDIO_MODE_EMITTING));
	assert(AcAudio_ModeRequestDeferredByPending(
		6u, AC_AUDIO_MODE_REPLAY, 7u, AC_AUDIO_MODE_EMITTING));
	assert(AcAudio_ModeRequestDeferredByPending(
		8u, AC_AUDIO_MODE_EMITTING, 7u, AC_AUDIO_MODE_REPLAY));
    assert(AcAudio_ModeRequestDeferredByPending(
        8u, 42u, 7u, AC_AUDIO_MODE_REPLAY));
    assert(AcAudio_SameGenerationFallbackAllowed(
        7u, AC_AUDIO_MODE_REJECTED, AC_AUDIO_HOOKS_INSTALLED, 7u, 0u, 0));
    assert(!AcAudio_SameGenerationFallbackAllowed(
        7u, AC_AUDIO_MODE_REPLAY, AC_AUDIO_HOOKS_INSTALLED, 7u, 0u, 0));
    assert(!AcAudio_SameGenerationFallbackAllowed(
        7u, AC_AUDIO_MODE_REJECTED, AC_AUDIO_HOOKS_INSTALLED | AC_AUDIO_FAULT,
        7u, 0u, 0));
    assert(!AcAudio_SameGenerationFallbackAllowed(
        7u, AC_AUDIO_MODE_REJECTED, AC_AUDIO_HOOKS_INSTALLED, 7u, 0u, 1));
    assert(!AcAudio_SameGenerationFallbackAllowed(
        6u, AC_AUDIO_MODE_REJECTED, AC_AUDIO_HOOKS_INSTALLED, 7u, 0u, 0));
    assert(!AcAudio_SameGenerationFallbackAllowed(
        7u, AC_AUDIO_MODE_REJECTED, AC_AUDIO_HOOKS_INSTALLED, 7u, 7u, 0));
    assert(AcAudio_SameGenerationFallbackAccepted(
        7u, AC_AUDIO_MODE_EMITTING, 7u, AC_AUDIO_MODE_REPLAY, 1));
    assert(!AcAudio_SameGenerationFallbackAccepted(
        7u, AC_AUDIO_MODE_REPLAY, 7u, AC_AUDIO_MODE_REPLAY, 1));
    assert(!AcAudio_SameGenerationFallbackAccepted(
        7u, AC_AUDIO_MODE_EMITTING, 7u, AC_AUDIO_MODE_REPLAY, 0));

    AcAudioModePolicyState state = BaseState();
    state = AcAudio_ApplyModeRequest(state, AC_AUDIO_MODE_REPLAY, 5u, 123u);
    assert(state.bump_generation == 1u);
    assert(state.suppressed == 1u);
    assert(state.pending_drain_gen == 5u);
    assert(state.pending_drain_mode == AC_AUDIO_MODE_REPLAY);
    assert(state.suppress_cutover_seq == 123u);
    assert((state.flags & AC_AUDIO_SUPPRESSED) != 0u);
    assert((state.flags & AC_AUDIO_EMITTING) == 0u);
    assert((state.flags & AC_AUDIO_RING_DRAINED) == 0u);
    assert(state.acked_mode_gen == 4u); // REPLAY is not acked before its drain.

    state.flags |= AC_AUDIO_RING_DRAINED;
    state.suppress_cutover_seq = 123u;
    state = AcAudio_ApplyModeRequest(state, AC_AUDIO_MODE_REPLAY, 6u, 456u);
    assert(state.suppress_cutover_seq == 123u); // active-REPLAY re-drain keeps the boundary
    assert((state.flags & AC_AUDIO_RING_DRAINED) == 0u);

    state.flags |= AC_AUDIO_FAULT;
    state.fault_code = AC_AUDIO_FAULT_DRAIN_STALL;
    state = AcAudio_ApplyModeRequest(state, AC_AUDIO_MODE_EMITTING, 7u, 789u);
    assert(state.bump_generation == 1u);
    assert(state.suppressed == 1u);
    assert(state.pending_drain_gen == 7u);
    assert(state.pending_drain_mode == AC_AUDIO_MODE_EMITTING);
    assert(state.suppress_cutover_seq == 123u);
    assert(state.fault_code == AC_AUDIO_FAULT_NONE);
    assert(state.acked_mode_gen == 4u); // EMITTING is not acked before its drain.
    assert((state.flags & AC_AUDIO_SUPPRESSED) != 0u);
    assert((state.flags & (AC_AUDIO_EMITTING | AC_AUDIO_RING_DRAINED |
                           AC_AUDIO_FAULT)) == 0u);

    AcAudioModePolicyState dirtyEmission = state;
    dirtyEmission.flags &= ~(uint32_t)AC_AUDIO_EGRESS_CLEAN;
    dirtyEmission = AcAudio_RejectEmissionForDirtyEgress(dirtyEmission, 7u);
    assert(dirtyEmission.acked_mode_gen == 7u);
    assert(dirtyEmission.acked_mode == AC_AUDIO_MODE_REJECTED);
    assert(dirtyEmission.pending_drain_gen == 0u);
    assert(dirtyEmission.pending_drain_mode == AC_AUDIO_MODE_REJECTED);
    assert(dirtyEmission.suppressed == 1u);
    assert(dirtyEmission.suppress_cutover_seq == 123u);
    assert((dirtyEmission.flags & AC_AUDIO_READY_REPLAY) == AC_AUDIO_READY_REPLAY);
    assert((dirtyEmission.flags & (AC_AUDIO_EMITTING | AC_AUDIO_FAULT |
                                    AC_AUDIO_EGRESS_CLEAN)) == 0u);

    AcAudioModePolicyState violated = BaseState();
    violated.flags |= AC_AUDIO_EMITTING;
    violated = AcAudio_ApplyEgressViolation(violated, 777u);
    assert(violated.acked_mode_gen == 4u);
    assert(violated.acked_mode == AC_AUDIO_MODE_REJECTED);
    assert(violated.rejected == 1u);
    assert(violated.suppressed == 1u);
    assert(violated.suppress_cutover_seq == 777u);
    assert((violated.flags & AC_AUDIO_SUPPRESSED) != 0u);
    assert((violated.flags & (AC_AUDIO_EMITTING | AC_AUDIO_RING_DRAINED |
                              AC_AUDIO_EGRESS_CLEAN)) == 0u);

    AcAudioModePolicyState replayViolation = BaseState();
    replayViolation.flags |= AC_AUDIO_SUPPRESSED | AC_AUDIO_RING_DRAINED;
    replayViolation.acked_mode = AC_AUDIO_MODE_REPLAY;
    replayViolation.suppress_cutover_seq = 444u;
    replayViolation = AcAudio_ApplyEgressViolation(replayViolation, 1000u);
    assert(replayViolation.acked_mode == AC_AUDIO_MODE_REJECTED);
    assert(replayViolation.rejected == 1u);
    assert(replayViolation.suppress_cutover_seq == 444u);
    assert((replayViolation.flags & AC_AUDIO_RING_DRAINED) == 0u);

    AcAudioModePolicyState pendingViolation = BaseState();
    pendingViolation.flags |= AC_AUDIO_SUPPRESSED;
    pendingViolation.pending_drain_gen = 5u;
    pendingViolation.pending_drain_mode = AC_AUDIO_MODE_EMITTING;
    pendingViolation.suppress_cutover_seq = 123u;
    pendingViolation = AcAudio_ApplyEgressViolation(pendingViolation, 888u);
    assert(pendingViolation.acked_mode_gen == 5u);
    assert(pendingViolation.acked_mode == AC_AUDIO_MODE_REJECTED);
    assert(pendingViolation.pending_drain_gen == 0u);
    assert(pendingViolation.suppress_cutover_seq == 123u);

    AcAudioModePolicyState replayCancellation = BaseState();
    replayCancellation.flags |= AC_AUDIO_EMITTING;
    replayCancellation.pending_drain_gen = 6u;
    replayCancellation.pending_drain_mode = AC_AUDIO_MODE_REPLAY;
    replayCancellation = AcAudio_ApplyEgressViolation(replayCancellation, 999u);
    assert(replayCancellation.acked_mode == AC_AUDIO_MODE_EMITTING);
    assert(replayCancellation.pending_drain_gen == 6u);
    assert(replayCancellation.pending_drain_mode == AC_AUDIO_MODE_REPLAY);
    assert(replayCancellation.rejected == 0u);

    const AcAudioModePolicyState emitting = state;
    state.pending_drain_gen = 99u;
    state = AcAudio_ApplyModeRequest(state, 42u, 8u, 999u);
    assert(state.rejected == 1u);
    assert(state.bump_generation == 0u);
    assert(state.pending_drain_gen == 0u);
    assert(state.pending_drain_mode == AC_AUDIO_MODE_REJECTED);
    assert(state.acked_mode_gen == 8u);
    assert(state.acked_mode == AC_AUDIO_MODE_REJECTED);
    assert(state.flags == emitting.flags);
    assert(state.suppressed == 1u);

    assert(AcAudio_ClassifyEgress(0x1234u, 0x1234u, 1) ==
           AC_AUDIO_EGRESS_AUTHORIZED);
    assert(AcAudio_ClassifyEgress(0x1234u, 0x1234u, 0) ==
           AC_AUDIO_EGRESS_MODE_VIOLATION);
    assert(AcAudio_ClassifyEgress(0x5678u, 0x1234u, 1) ==
           AC_AUDIO_EGRESS_FOREIGN);

    assert(AcAudio_DrainEvidenceComplete(1, 1, 1, 1));
    assert(!AcAudio_DrainEvidenceComplete(0, 1, 1, 1));
    assert(!AcAudio_DrainEvidenceComplete(1, 0, 1, 1));
    assert(!AcAudio_DrainEvidenceComplete(1, 1, 0, 1)); // AddRef snapshot failure
    assert(!AcAudio_DrainEvidenceComplete(1, 1, 1, 0)); // Stop/rewind failure
    assert(AcAudio_MayReleaseRetainedDropouts(1));
    assert(!AcAudio_MayReleaseRetainedDropouts(0));
    assert(AcAudio_ResetRequestUnresolved(1, 0));
    assert(!AcAudio_ResetRequestUnresolved(1, 1));
    assert(!AcAudio_ResetRequestUnresolved(0, 0));

    AcAudioModePolicyState faulted = BaseState();
    faulted = AcAudio_ApplyDrainStallFault(faulted, 321u);
    assert(faulted.suppressed == 1u);
    assert(faulted.fault_code == AC_AUDIO_FAULT_DRAIN_STALL);
    assert(faulted.pending_drain_gen == 0u);
    assert(faulted.pending_drain_mode == AC_AUDIO_MODE_REJECTED);
    assert(faulted.suppress_cutover_seq == 321u);
    assert((faulted.flags & (AC_AUDIO_SUPPRESSED | AC_AUDIO_FAULT)) ==
           (AC_AUDIO_SUPPRESSED | AC_AUDIO_FAULT));
    assert((faulted.flags & (AC_AUDIO_EMITTING | AC_AUDIO_RING_DRAINED)) == 0u);
    faulted.suppress_cutover_seq = 321u;
    faulted = AcAudio_ApplyDrainStallFault(faulted, 654u);
    assert(faulted.suppress_cutover_seq == 321u);

    AcAudioModePolicyState completed = AcAudio_CompleteModeDrain(
        state, AC_AUDIO_MODE_EMITTING, 8u);
    assert(completed.acked_mode_gen == 8u);
    assert(completed.acked_mode == AC_AUDIO_MODE_EMITTING);
    assert(completed.pending_drain_gen == 0u);
    assert(completed.pending_drain_mode == AC_AUDIO_MODE_REJECTED);
    assert(completed.suppressed == 0u);
    assert((completed.flags & AC_AUDIO_READY_EMITTING) == AC_AUDIO_READY_EMITTING);
    assert((completed.flags & (AC_AUDIO_SUPPRESSED | AC_AUDIO_RING_DRAINED)) == 0u);
    return 0;
}
