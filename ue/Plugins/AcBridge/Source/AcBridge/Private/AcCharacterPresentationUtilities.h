#pragma once

#include "AcCharacterPresentationDomain.h" // shared character types
#include "Templates/Function.h"

struct AcBridgeFrame;

namespace AcCharacterPresentationPrivate
{
	uint32 OverrideSetSignature(uint32 SetupId, const TArray<int32>& OverrideIndices,
		const AcBridgeFrame* Frame);
	uint32 PartSwapSetSignature(uint32 SetupId, const TArray<int32>& SwapIndices,
		const AcBridgeFrame* Frame);
	bool DecodeSkeletalHexDigest(const FString& Text, TArray<uint8>& Out);
	/** Whether an incomplete runtime composition should be applied again (#4502): one of the content
	 *  keys it waits on is no longer pending, or it waits on a revision and either cache's moved. */
	bool ShouldRetryIncompleteComposition(const FAcActorMirrorState& State, uint64 ContentRevision,
		uint64 SkeletalRevision, TFunctionRef<bool(uint64 Key)> IsKeyPending);
}
