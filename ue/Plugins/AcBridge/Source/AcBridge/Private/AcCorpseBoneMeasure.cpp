#include "AcCorpseBoneMeasure.h"

#include "Components/SkinnedMeshComponent.h"
#include "Engine/SkinnedAsset.h"
#include "ReferenceSkeleton.h"

// How far a rig's bones reach from the actor's origin in its reference pose: the creature's own size,
// which bounds (twice over, as a body lying flat reaches farther) where its bones can lie (#7893). At least
// MinReachCm, so a rig whose reference pose is collapsed still keeps a corpse-sized patch.
static double RigReachCm(const USkinnedMeshComponent& Skinned, const FVector& Origin)
{
	constexpr double MinReachCm = 150.0;
	const FTransform& ComponentTransform = Skinned.GetComponentTransform();
	const double Scale = ComponentTransform.GetScale3D().GetAbsMax();
	double Reach = MinReachCm * Scale;
	const USkinnedAsset* Asset = Skinned.GetSkinnedAsset();
	if (!Asset)
	{
		return Reach;
	}
	const FReferenceSkeleton& Skeleton = Asset->GetRefSkeleton();
	const TArray<FTransform>& Pose = Skeleton.GetRefBonePose();
	TArray<FTransform, TInlineAllocator<64>> ComponentSpace;
	ComponentSpace.SetNum(Pose.Num());
	const double ComponentOffset = (ComponentTransform.GetLocation() - Origin).Size();
	for (int32 Bone = 0; Bone < Pose.Num(); ++Bone)
	{
		const int32 Parent = Skeleton.GetParentIndex(Bone);
		ComponentSpace[Bone] = Parent >= 0 && Parent < Bone ? Pose[Bone] * ComponentSpace[Parent] : Pose[Bone];
		const double Distance = ComponentOffset + ComponentSpace[Bone].GetLocation().Size() * Scale;
		if (FMath::IsFinite(Distance))
		{
			Reach = FMath::Max(Reach, Distance);
		}
	}
	return Reach;
}

/** Whether two poses are the same to the bit. */
static bool IsSamePose(const TArray<FTransform>& Kept, const TArray<FTransform>& Now)
{
	if (Kept.Num() != Now.Num())
	{
		return false;
	}
	for (int32 Bone = 0; Bone < Now.Num(); ++Bone)
	{
		if (!Kept[Bone].Identical(&Now[Bone], 0))
		{
			return false;
		}
	}
	return true;
}

FAcCorpseBoneBoxV1 FAcCorpseBoneMeasure::Measure(const USkinnedMeshComponent& Skinned, const FTransform& ActorTransform)
{
	// A follower's bones lie where its leader's do.
	const USkinnedMeshComponent* Leader = Skinned.LeaderPoseComponent.Get();
	const TArray<FTransform>& Pose = (Leader ? *Leader : Skinned).GetComponentSpaceTransforms();
	const USkinnedAsset* Asset = Skinned.GetSkinnedAsset();
	const USkinnedAsset* LeaderAsset = Leader ? Leader->GetSkinnedAsset() : nullptr;
	const FTransform& ComponentTransform = Skinned.GetComponentTransform();
	FMeasured* Known = Measured.FindByPredicate(
		[&Skinned](const FMeasured& Entry) { return Entry.Skinned == &Skinned; });
	if (Known && Known->Leader == Leader && Known->Asset == Asset && Known->LeaderAsset == LeaderAsset &&
		Known->ComponentTransform.Identical(&ComponentTransform, 0) &&
		Known->ActorTransform.Identical(&ActorTransform, 0) && IsSamePose(Known->Pose, Pose))
	{
		return Known->Box;
	}

	// A rig's bones sit at its parts' joints; this much past them covers a limb's thickness and ends.
	constexpr double CorpseLimbCm = 25.0;
	const FVector Origin = ActorTransform.GetLocation();
	const float Yaw = FMath::DegreesToRadians(ActorTransform.Rotator().Yaw);
	const FVector AxisX(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0);
	const FVector AxisY(-AxisX.Y, AxisX.X, 0.0);
	FAcCorpseBoneBoxV1 Box(RigReachCm(Skinned, Origin), CorpseLimbCm * ActorTransform.GetScale3D().GetMax());
	for (int32 Bone = 0; Bone < Skinned.GetNumBones(); ++Bone)
	{
		Box.AddBone(Skinned.GetBoneLocation(Skinned.GetBoneName(Bone)) - Origin, AxisX, AxisY);
	}
	++ReadCount;
	if (!Known)
	{
		Measured.RemoveAllSwap([](const FMeasured& Entry) { return !Entry.Skinned.IsValid(); });
		Known = &Measured.AddDefaulted_GetRef();
	}
	Known->Skinned = &Skinned;
	Known->Leader = Leader;
	Known->Asset = Asset;
	Known->LeaderAsset = LeaderAsset;
	Known->ComponentTransform = ComponentTransform;
	Known->ActorTransform = ActorTransform;
	Known->Pose = Pose;
	Known->Box = Box;
	return Box;
}
