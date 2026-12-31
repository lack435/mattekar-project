#pragma once

#include "AcCorpseFootprint.h"
#include "Math/Transform.h"
#include "UObject/WeakObjectPtr.h"

class USkinnedAsset;
class USkinnedMeshComponent;

/**
 * Boxes a corpse's rigs around where their bones lie (FAcCorpseBoneBoxV1), and keeps each rig's box while nothing it
 * is measured from moved (#10483): a fight leaves dozens of corpses lying still, and reading every bone of each one
 * took a third of a millisecond a frame. The whole pose is compared, not the engine's bone revision: that moves once
 * per frame, so a second pose in one frame would not show.
 */
class FAcCorpseBoneMeasure final
{
public:
	/** The box of Skinned's bones on ActorTransform's plan axes about its origin. */
	FAcCorpseBoneBoxV1 Measure(const USkinnedMeshComponent& Skinned, const FTransform& ActorTransform);

	/** How many times the bones were read, for the tests. */
	int32 GetReadCount() const { return ReadCount; }

private:
	struct FMeasured
	{
		TWeakObjectPtr<const USkinnedMeshComponent> Skinned = nullptr;
		TWeakObjectPtr<const USkinnedMeshComponent> Leader = nullptr;
		TWeakObjectPtr<const USkinnedAsset> Asset = nullptr;
		TWeakObjectPtr<const USkinnedAsset> LeaderAsset = nullptr;
		FTransform ComponentTransform{FTransform::Identity};
		FTransform ActorTransform{FTransform::Identity};
		TArray<FTransform> Pose;
		FAcCorpseBoneBoxV1 Box{0.0, 0.0};
	};
	TArray<FMeasured> Measured;
	int32 ReadCount = 0;
};
