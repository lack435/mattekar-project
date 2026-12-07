#include "AcLegacyViewUtilities.h"

#include "AcBridgeReaderTypes.h" // FAcLegacyFrameDescriptorState (+ ac_bridge_protocol.h)

THIRD_PARTY_INCLUDES_START
#include "ac_legacy_frame_policy.h" // AcLegacyFrameDescriptor, AcLegacy_Percentile95Index
THIRD_PARTY_INCLUDES_END

namespace AcLegacyViewPrivate
{
	const FName OriginalViewToggleAction(TEXT("original_view.toggle"));

	float Percentile95(const TArray<float>& Samples)
	{
		if (Samples.IsEmpty()) return 0.0f;
		TArray<float> Sorted = Samples;
		Sorted.Sort();
		const int32 Index = FMath::Clamp(static_cast<int32>(
			AcLegacy_Percentile95Index(static_cast<uint32>(Sorted.Num()))),
			0, Sorted.Num() - 1);
		return Sorted[Index];
	}

	// Reconstruct the portable descriptor from the process-owned copy so the shared
	// policy helpers (producer-readiness, fresh-frame classification) grade the exact
	// same bytes the consumer would act on. One builder keeps the acceptance path and
	// the #564 stuck-window snapshot from drifting apart.
	AcLegacyFrameDescriptor MakeRawDescriptor(const FAcLegacyFrameDescriptorState& S)
	{
		AcLegacyFrameDescriptor Raw = {};
		Raw.frame_version = S.FrameVersion;
		Raw.flags = S.Flags;
		Raw.request_seq = S.RequestSeq;
		Raw.bridge_epoch = S.BridgeEpoch;
		Raw.frame_sequence = S.FrameSequence;
		Raw.width = S.Width;
		Raw.height = S.Height;
		Raw.pitch = S.Pitch;
		Raw.format = S.Format;
		Raw.color_space = S.ColorSpace;
		Raw.slot_index = S.SlotIndex;
		Raw.capture_tick_ms = S.CaptureTickMs;
		Raw.failure = S.Failure;
		Raw.prewarm_count = S.PrewarmCount;
		Raw.dropped_frames = S.DroppedFrames;
		return Raw;
	}
}
