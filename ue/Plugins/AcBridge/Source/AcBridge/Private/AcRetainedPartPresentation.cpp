#include "AcRetainedPartPresentation.h"

#include "AcGarmentSeams.h"
#include "AcObjectMirror.h"
#include "AcRetainedPartAnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Util/AcFrameMath.h"

bool AcApplyRetainedPartPresentation(USkeletalMeshComponent& Component, FAcActorMirrorState& State)
{
	UAcRetainedPartAnimInstance* Instance = Cast<UAcRetainedPartAnimInstance>(Component.GetAnimInstance());
	const USkeletalMesh* Mesh = Component.GetSkeletalMeshAsset();
	if (!Instance || !Mesh) { return false; }
	const FAcRetainedPartSampler::FSample& Sample = State.DisplayRetainedParts;
	FAcRetainedPartSampler::FSample& Applied = State.AppliedRetainedParts;
	bool bPoseChanged = false;
	if (Applied.bComplete && (!(Applied.Node.SourceEpoch == Sample.Node.SourceEpoch) ||
		Applied.Node.ObjectEpoch != Sample.Node.ObjectEpoch || Applied.SetupId != Sample.SetupId ||
		Applied.SetupId != State.AppliedRuntimeSetupId))
	{
		Applied = {};
		bPoseChanged = true;
	}
	const int32 PartCount = AcRigBoneCount(*Mesh) - 1;
	if (Sample.bComplete && Sample.SetupId == State.AppliedRuntimeSetupId && Sample.LiveParts == uint32(PartCount) &&
		(Sample.bHeld || (State.bAppliedRuntimeAuthoritative && State.AppliedRuntimeKey == Sample.Node.AnimationId)) &&
		((State.DisplayAnimationCursor.IsValid() && Sample.Matches(State.DisplayAnimationCursor.Node)) ||
			(!State.DisplayAnimationCursor.IsValid() && Sample.bHeld)))
	{
		bPoseChanged |= !Applied.bComplete || Applied.FirstPart != Sample.FirstPart ||
			Applied.LiveParts != Sample.LiveParts || Applied.Poses.Num() != Sample.Poses.Num() ||
			(!Sample.Poses.IsEmpty() && FMemory::Memcmp(Applied.Poses.GetData(), Sample.Poses.GetData(),
				Sample.Poses.Num() * sizeof(AcAnimationPartPose)) != 0);
		Applied = Sample;
	}
	const FTransform& ComponentWorld = Component.GetComponentTransform();
	const FIntVector WorldOrigin = Component.GetWorld() ? Component.GetWorld()->OriginLocation : FIntVector::ZeroValue;
	if (!bPoseChanged && State.RetainedPartInstance == Instance &&
		State.RetainedPartComponentTransform.IsSet() &&
		State.RetainedPartComponentTransform.GetValue().Equals(ComponentWorld, 0.000001) &&
		State.RetainedPartWorldOrigin == WorldOrigin)
	{
		return false;
	}
	TArray<FTransform> LocalParts;
	if (Applied.bComplete && Applied.LiveParts == uint32(PartCount))
	{
		LocalParts.Reserve(Applied.Poses.Num());
		for (const AcAnimationPartPose& Pose : Applied.Poses)
		{
			const FVector AcWorld(((Pose.cell_id >> 24) & 0xFF) * AcUtil::AcLandblockMeters + Pose.origin.x,
				((Pose.cell_id >> 16) & 0xFF) * AcUtil::AcLandblockMeters + Pose.origin.y, Pose.origin.z);
			const FVector Location = AcUtil::AcWorldToUe(AcWorld, Component.GetWorld());
			const FQuat Rotation(Pose.rotation.x, -Pose.rotation.y, Pose.rotation.z, -Pose.rotation.w);
			// Retail already applied owner translation/rotation/scale to each part's origin.
			// Preserve the clip's bone scale; only undo the displayed component for position/rotation.
			LocalParts.Emplace(ComponentWorld.GetRotation().Inverse() * Rotation.GetNormalized(),
				ComponentWorld.InverseTransformPosition(Location), FVector::OneVector);
		}
	}
	const bool bChanged = Instance->SetRetainedParts(Applied.bComplete ? int32(Applied.FirstPart) : 0, LocalParts);
	State.RetainedPartInstance = Instance;
	State.RetainedPartComponentTransform = ComponentWorld;
	State.RetainedPartWorldOrigin = WorldOrigin;
	return bChanged;
}
