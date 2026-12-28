#pragma once

#include "Containers/ArrayView.h"
#include "Math/Transform.h"
#include "UObject/NameTypes.h"

/** Presentation only. Bend the fitted water before skinning and sampling the spill points. */
class FAcCreatureWaterPose final
{
public:
	bool Initialize(TConstArrayView<FName> Bones);
	void Apply(TArrayView<FTransform> InOutPose, const FTransform& World, double Seconds);

private:
	struct FParcel
	{
		FVector Position = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
	};

	struct FArm
	{
		int32 Shoulder = INDEX_NONE;
		int32 Forearm = INDEX_NONE;
		FParcel Elbow;
		FParcel Wrist;
	};

	int32 Pelvis = INDEX_NONE;
	int32 Thighs[2] = {INDEX_NONE, INDEX_NONE};
	int32 Shins[2] = {INDEX_NONE, INDEX_NONE};
	int32 Torso = INDEX_NONE;
	FParcel Brow;
	FArm Arms[2];
	FVector LastOrigin = FVector::ZeroVector;
	double LastSeconds = -1.0;
};
