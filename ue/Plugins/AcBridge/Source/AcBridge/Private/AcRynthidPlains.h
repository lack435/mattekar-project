#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"

class AActor;
class UAcWorldStreamer;
class UStaticMeshComponent;
struct FAcScenePlacement;

namespace AcRynthidPlains
{
	/** Off by default. Set ac.RynthidTrial before loading the entrance. */
	bool IsTrialBlock(uint32 LandblockWord);

	/** Draw a complete trial model or Setup while keeping the source as the camera body. */
	bool TryPresent(UAcWorldStreamer& Streamer, uint32 LandblockWord, const FAcScenePlacement& Placement, UStaticMeshComponent& Source);

	/** Add loose, non-colliding ash skirts at the entrance. */
	void DressGround(UAcWorldStreamer& Streamer, uint32 LandblockWord, TArray<TWeakObjectPtr<AActor>>& OutActors);
}
