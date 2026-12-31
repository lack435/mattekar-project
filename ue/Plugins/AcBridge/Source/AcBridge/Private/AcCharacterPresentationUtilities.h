#pragma once

#include "AcCharacterPresentationDomain.h" // shared character types
#include "Templates/Function.h"

struct AcBridgeFrame;

namespace AcCharacterPresentationPrivate
{
	/**
	 * What a static item's recolor depends on: its mesh, its weenie, its texture changes and its palette's colours.
	 * Not where the frame lists that palette: the list shifts whenever anything with colours comes or goes, and
	 * every item in view was rebuilt each time (materials, weather wrappers and render state).
	 */
	uint32 ItemRecolorSignature(const class UStaticMesh* Mesh, uint32 WeenieClassId, bool bHasPalette, uint32 PaletteHash,
		const TArray<int32>* OverrideIndices, const struct AcBridgeFrame& Frame);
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
