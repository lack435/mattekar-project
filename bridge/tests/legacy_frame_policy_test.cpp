#include <cassert>
#include <cstdint>

#include "ac_legacy_frame_policy.h"

static AcLegacyFrameDescriptor Valid() {
    AcLegacyFrameDescriptor d = {};
    d.frame_version = AC_LEGACY_FRAME_PROTOCOL_VERSION;
    d.flags = AC_LEGACY_FRAME_PRODUCER_READY | AC_LEGACY_FRAME_PRESENT;
    d.request_seq = 7;
    d.bridge_epoch = 9;
    d.frame_sequence = 11;
    d.width = 1024;
    d.height = 768;
    d.pitch = 4096;
    d.format = 22;
    d.color_space = AC_LEGACY_COLOR_SRGB;
    d.slot_index = 1;
    d.prewarm_count = AC_LEGACY_FRAME_PREWARM_READS;
    return d;
}

int main() {
    AcLegacyFrameDescriptor d = Valid();
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) == AC_LEGACY_VALIDATE_OK);

    d.width = AC_LEGACY_FRAME_MAX_W + 1;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_DIMENSIONS);
    d = Valid();
    d.pitch -= 4;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_DIMENSIONS);
    d = Valid();
    d.flags |= 1u << 31;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_FLAGS);
    // v155: a frame the bridge took with the client's UI held off is still a valid frame.
    d = Valid();
    d.flags |= AC_LEGACY_FRAME_CLIENT_UI_HIDDEN;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) == AC_LEGACY_VALIDATE_OK);
    d = Valid();
    d.prewarm_count = AC_LEGACY_FRAME_PREWARM_READS - 1;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_FLAGS);
    d = Valid();
    d.failure = AC_LEGACY_FAILURE_READBACK;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_FLAGS);
    d = Valid();
    d.frame_sequence = 10;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_SEQUENCE);
    d = Valid();
    d.bridge_epoch = 8;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_IDENTITY);
    d = Valid();
    d.request_seq = 8;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_IDENTITY);
    d = Valid();
    d.format = 20;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_FORMAT);

    // Natural uint32 rollover remains monotonic under the bounded window.
    d = Valid();
    d.frame_sequence = 1;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, UINT32_MAX) ==
           AC_LEGACY_VALIDATE_OK);

    assert(AcLegacy_CaptureRetryDelayMs(0u) == 33u);
    assert(AcLegacy_CaptureRetryDelayMs(3u) == 33u);
    assert(AcLegacy_CaptureRetryDelayMs(4u) == 66u);
    assert(AcLegacy_CaptureRetryDelayMs(7u) == 528u);
    assert(AcLegacy_CaptureRetryDelayMs(8u) == 1000u);
    assert(AcLegacy_CaptureRetryDelayMs(100u) == 1000u);
    assert(!AcLegacy_CaptureAttemptDue(132u, 100u, 0u, 0));
    assert(AcLegacy_CaptureAttemptDue(133u, 100u, 0u, 0));
    assert(AcLegacy_CaptureAttemptDue(50u, 0u, 100u, 0));
    assert(!AcLegacy_CaptureAttemptDue(1u, UINT32_MAX - 15u, 0u, 0));
    assert(AcLegacy_CaptureAttemptDue(17u, UINT32_MAX - 15u, 0u, 0));
    assert(!AcLegacy_CaptureAttemptDue(132u, 100u, 100u, 1));
    assert(AcLegacy_CaptureAttemptDue(133u, 100u, 100u, 1));
    assert(!AcLegacy_CaptureAttemptDueForMode(109u, 100u, 0u, 0, 1));
    assert(AC_LEGACY_ACTIVE_CAPTURE_INTERVAL_MS == 10u);
    assert(AC_LEGACY_PERFORMANCE_SAMPLE_CAPACITY == 256u);
    assert(AcLegacy_CaptureAttemptDueForMode(110u, 100u, 0u, 0, 1));
    assert(!AcLegacy_CaptureAttemptDueForMode(109u, 100u, 0u, 1, 1));
    assert(AcLegacy_CaptureAttemptDueForMode(110u, 100u, 0u, 1, 1));
    assert(!AcLegacy_CaptureAttemptDueForMode(132u, 100u, 0u, 0, 0));
    assert(AcLegacy_CaptureAttemptDueForMode(133u, 100u, 0u, 0, 0));
    assert(!AcLegacy_CaptureAttemptDueForMode(132u, 100u, 1u, 0, 1));
    assert(AcLegacy_CaptureAttemptDueForMode(133u, 100u, 1u, 0, 1));

    // SIM_ONLY recovery render: only with a consumer, only while RESETTING or PREWARMING,
    // only when the dormant attempt is due, and backed off by failures like the attempt itself.
    assert(!AcLegacy_RecoveryRenderDue(0, 1, 0u, 1000u, 0u, 0u));
    assert(!AcLegacy_RecoveryRenderDue(1, 0, AC_LEGACY_FRAME_PREWARM_READS, 1000u, 0u, 0u));
    assert(AcLegacy_RecoveryRenderDue(1, 1, AC_LEGACY_FRAME_PREWARM_READS, 1000u, 0u, 0u));
    assert(AcLegacy_RecoveryRenderDue(1, 0, 3u, 1000u, 0u, 0u));
    assert(!AcLegacy_RecoveryRenderDue(1, 0, 3u, 132u, 100u, 0u));
    assert(AcLegacy_RecoveryRenderDue(1, 0, 3u, 133u, 100u, 0u));
    assert(!AcLegacy_RecoveryRenderDue(1, 1, 0u, 1099u, 100u, 100u));
    assert(AcLegacy_RecoveryRenderDue(1, 1, 0u, 1100u, 100u, 100u));

    AcLegacyCapturePipelineState pipeline = {};
    AcLegacy_CapturePipelineReset(&pipeline);
    assert(pipeline.pending_target == -1);
    pipeline.pending_target = 0;
    pipeline.pending_capture_tick_ms = 100u;
    assert(AcLegacy_CaptureObserveRequest(&pipeline, 7u) == 1);
    assert(pipeline.request_seq == 7u);
    assert(pipeline.pending_target == -1);
    assert(pipeline.pending_capture_tick_ms == 0u);
    pipeline.pending_target = 1;
    pipeline.pending_capture_tick_ms = 123u;
    assert(AcLegacy_CaptureObserveRequest(&pipeline, 7u) == 0);
    assert(pipeline.pending_target == 1);
    assert(AcLegacy_CaptureObserveRequest(&pipeline, 8u) == 1);
    assert(pipeline.pending_target == -1);
    assert(AcLegacy_Percentile95Index(1u) == 0u);
    assert(AcLegacy_Percentile95Index(20u) == 18u);
    assert(AcLegacy_Percentile95Index(256u) == 243u);

    // Frame jumps are expected when the consumer lags and drops intermediates.
    d = Valid();
    d.frame_sequence = 101;
    d.dropped_frames = 89;
    assert(AcLegacy_ValidateDescriptor(&d, 9, 7, 10) ==
           AC_LEGACY_VALIDATE_OK);

    d = Valid();
    assert(AcLegacy_IsProducerReady(&d, 9));
    d.flags = AC_LEGACY_FRAME_RESETTING;
    assert(!AcLegacy_IsProducerReady(&d, 9));
    d = Valid();
    d.flags = AC_LEGACY_FRAME_FAILED;
    assert(!AcLegacy_IsProducerReady(&d, 9));
    assert(AcLegacy_ClassifyFrameAge(349) == AC_LEGACY_FRESH);
    assert(AcLegacy_ClassifyFrameAge(350) == AC_LEGACY_SOFT_STALE);
    assert(AcLegacy_ClassifyFrameAge(979) == AC_LEGACY_SOFT_STALE);
    assert(AcLegacy_ClassifyFrameAge(980) == AC_LEGACY_HARD_STALE);
    assert(!AcLegacy_ShouldExitForFrameAge(979, 0));
    assert(AcLegacy_ShouldExitForFrameAge(980, 0));
    assert(!AcLegacy_ShouldExitForFrameAge(980, 1));
    assert(!AcLegacy_ShouldExitForFrameAge(4999, 1));
    assert(AcLegacy_ShouldExitForFrameAge(5000, 1));

    // #1441/#1413: entry frame-acquisition leg is progress-aware. The cap covers the
    // hidden-client restore budget and stays under the ~3 s writer-stall guard.
    assert(AC_LEGACY_ENTRY_ABSOLUTE_DEADLINE_MS == 2900u);
    assert(AC_LEGACY_ENTRY_ABSOLUTE_DEADLINE_MS >=
           AC_LEGACY_HIDDEN_CLIENT_RESTORE_DEADLINE_MS);
    assert(AC_LEGACY_ENTRY_ABSOLUTE_DEADLINE_MS < 3000u);
    // Intel Tufa and Shoushi may still be restoring terrain after the
    // steady-state stall window, before their first producer advance.
    assert(!AcLegacy_ShouldExitEntryForProgress(1016u, 1016u, 1));
    assert(!AcLegacy_ShouldExitEntryForProgress(1422u, 1422u, 1));
    assert(!AcLegacy_ShouldExitEntryForProgress(1999u, 1999u, 1));
    assert(AcLegacy_ShouldExitEntryForProgress(2000u, 2000u, 1));
    // A slow-but-alive producer (recent progress) is NOT expired even well past the old
    // flat 2 s deadline -- this is the exact case that used to spuriously fail entry.
    assert(!AcLegacy_ShouldExitEntryForProgress(2000u, 330u, 0));
    assert(!AcLegacy_ShouldExitEntryForProgress(2899u, 979u, 0));
    // After progress, the ordinary no-progress timeout applies again.
    assert(AcLegacy_ShouldExitEntryForProgress(1220u, AC_LEGACY_HARD_STALE_MS, 0));
    // The absolute cap applies even to a producer that advanced recently.
    assert(AcLegacy_ShouldExitEntryForProgress(AC_LEGACY_ENTRY_ABSOLUTE_DEADLINE_MS, 0u, 0));
    assert(!AcLegacy_ShouldExitEntryForProgress(2899u, 0u, 0));

    // #1441 consumer-acceptance watchdog: fires only when the producer is ahead of the
    // last accepted frame AND no accept has landed for the stall window.
    assert(AC_LEGACY_CONSUMER_ACCEPT_STALL_MS == 2000u);
    // A slow-but-alive producer whose frames ARE consumed (never ahead) is safe forever.
    assert(!AcLegacy_ShouldExitForConsumerStall(0, 10000u));
    // A newer frame available but briefly unconsumed (transient read miss) is tolerated.
    assert(!AcLegacy_ShouldExitForConsumerStall(1, 1999u));
    // A newer frame the consumer has failed to accept for the whole window is a stall.
    assert(AcLegacy_ShouldExitForConsumerStall(1, 2000u));
    assert(AcLegacy_ShouldExitForConsumerStall(1, 60000u));

    // #564 fresh-frame classifier: names the exact clause AcceptFreshFrame enforces.
    d = Valid();  // PRESENT, request_seq=7, frame_sequence=11
    assert(AcLegacy_ClassifyFreshFrame(&d, 7u, 10u, 5u) == AC_LEGACY_FRESH_ACCEPT);
    assert(AcLegacy_ClassifyFreshFrame(nullptr, 7u, 10u, 5u) ==
           AC_LEGACY_FRESH_NO_DESCRIPTOR);
    d = Valid();
    d.flags &= ~AC_LEGACY_FRAME_PRESENT;  // dormant producer-ready descriptor
    assert(AcLegacy_ClassifyFreshFrame(&d, 7u, 10u, 5u) ==
           AC_LEGACY_FRESH_NOT_PRESENT);
    d = Valid();
    assert(AcLegacy_ClassifyFreshFrame(&d, 8u, 10u, 5u) ==
           AC_LEGACY_FRESH_REQUEST_MISMATCH);
    d = Valid();
    assert(AcLegacy_ClassifyFreshFrame(&d, 7u, 11u, 5u) ==
           AC_LEGACY_FRESH_SEQUENCE_NOT_ADVANCED);  // not strictly past baseline
    d = Valid();
    d.frame_sequence = 0u;  // a status/prewarm descriptor never advances
    assert(AcLegacy_ClassifyFreshFrame(&d, 7u, 0u, 0u) ==
           AC_LEGACY_FRESH_SEQUENCE_NOT_ADVANCED);
    d = Valid();
    assert(AcLegacy_ClassifyFreshFrame(&d, 7u, 10u, 11u) ==
           AC_LEGACY_FRESH_ALREADY_ACCEPTED);  // == the last frame we consumed
    // Reason tokens are stable and never null.
    assert(AcLegacy_FreshFrameReasonName(AC_LEGACY_FRESH_ACCEPT)[0] == 'a');
    assert(AcLegacy_FreshFrameReasonName(AC_LEGACY_FRESH_REQUEST_MISMATCH)[0] == 'r');
    // The classifier's ACCEPT verdict matches the exact boolean AcceptFreshFrame used
    // before the refactor, across a small matrix (guards drift between the two).
    for (uint32_t present = 0; present <= 1u; ++present)
    for (uint32_t req = 6u; req <= 8u; ++req)
    for (uint32_t seq = 9u; seq <= 12u; ++seq) {
        d = Valid();
        if (present) d.flags |= AC_LEGACY_FRAME_PRESENT;
        else d.flags &= ~AC_LEGACY_FRAME_PRESENT;
        d.request_seq = req;
        d.frame_sequence = seq;
        const int legacy_accept = present != 0u && req == 7u &&
            AcLegacy_FrameSequenceAdvanced(seq, 10u) && seq != 11u;
        const int classify_accept =
            AcLegacy_ClassifyFreshFrame(&d, 7u, 10u, 11u) == AC_LEGACY_FRESH_ACCEPT;
        assert(legacy_accept == classify_accept);
    }

    static AcLegacyFrameSlot slot = {};
    slot.request_seq = d.request_seq;
    slot.bridge_epoch = d.bridge_epoch;
    slot.frame_sequence = d.frame_sequence;
    slot.width = d.width;
    slot.height = d.height;
    slot.pitch = d.pitch;
    slot.format = d.format;
    assert(AcLegacy_SlotMatchesDescriptor(&slot, &d));
    ++slot.frame_sequence;
    assert(!AcLegacy_SlotMatchesDescriptor(&slot, &d));
    return 0;
}
