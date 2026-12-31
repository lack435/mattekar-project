#include "AcRetainedPartAnimInstance.h"

#include "AcGarmentSeams.h"
#include "AcLowerBodySplit.h"
#include "Animation/AnimSingleNodeInstanceProxy.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"

struct FAcRetainedPartAnimProxy : FAnimSingleNodeInstanceProxy
{
	explicit FAcRetainedPartAnimProxy(UAnimInstance* Instance) : FAnimSingleNodeInstanceProxy(Instance) {}
	int32 FirstPart = 0;
	TArray<FTransform> LocalParts;
	/** The presented mesh's garment seams (a Restored outfit's, #4520), read on the game thread each update. */
	TSharedPtr<const FAcGarmentSeams> Seams;
	TArray<FTransform> Ghosts;
	TArray<FTransform> Hinges;
	/** Where the hinged plates and mail are, and the world's clock now and when they were last posed (s). */
	TArray<FAcGarmentHingeMotion> HingeMotions;
	const FAcGarmentSeams* MotionSeams = nullptr;
	double NowSeconds = 0;
	double PosedSeconds = 0;
	bool bSwinging = false;
	TArray<FTransform> BlendFrom;
	float BlendWeight = 0.0f;
	TArray<FTransform> Legs;
	FAcLowerBodySplit LowerBodySplit;
	float LegsWeight = 0.0f;
	TArray<int32> HeadBones;
	float HeadYawDegrees = 0.0f;

	/** The evaluated pose, by mesh bone index, for FAcLowerBodySplit::Apply. */
	struct FMeshPose
	{
		FCompactPose& Pose;
		FTransform* Find(int32 MeshBone)
		{
			const FCompactPoseBoneIndex Bone = Pose.GetBoneContainer().MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshBone));
			return Bone.GetInt() != INDEX_NONE ? &Pose[Bone] : nullptr;
		}
	};

	void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override
	{
		FAnimSingleNodeInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
		Seams.Reset();
		bSwinging = false;
		const UWorld* World = InAnimInstance ? InAnimInstance->GetWorld() : nullptr;
		NowSeconds = World ? World->GetTimeSeconds() : 0.0;
		if (const USkeletalMeshComponent* Component = InAnimInstance ? InAnimInstance->GetSkelMeshComponent() : nullptr)
		{
			if (USkeletalMesh* Mesh = Component->GetSkeletalMeshAsset())
			{
				if (const UAcGarmentSeamData* SeamData = Mesh->GetAssetUserData<UAcGarmentSeamData>())
				{
					Seams = SeamData->GetSeams();
				}
			}
		}
	}

	bool Evaluate(FPoseContext& Output) override
	{
		FAnimSingleNodeInstanceProxy::Evaluate(Output);
		// Cookless rigs are flat: part i is mesh bone i+1, parented to the identity root.
		const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
		for (int32 Index = 0; Index < LocalParts.Num(); ++Index)
		{
			const FCompactPoseBoneIndex Bone = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(FirstPart + Index + 1));
			if (Bone.GetInt() != INDEX_NONE)
			{
				Output.Pose[Bone].SetTranslation(LocalParts[Index].GetTranslation());
				Output.Pose[Bone].SetRotation(LocalParts[Index].GetRotation());
			}
		}
		if (BlendWeight > 0.0f)
		{
			for (const FCompactPoseBoneIndex Bone : Output.Pose.ForEachBoneIndex())
			{
				const int32 MeshBone = Bones.MakeMeshPoseIndex(Bone).GetInt();
				if (BlendFrom.IsValidIndex(MeshBone))
				{
					Output.Pose[Bone].BlendWith(BlendFrom[MeshBone], BlendWeight);
				}
			}
		}
		// After the clip's cross-fade: the legs follow the live locomotion, never the pose being faded out.
		if (LegsWeight > 0.0f)
		{
			FMeshPose MeshPose{Output.Pose};
			LowerBodySplit.Apply(MeshPose, Legs, LegsWeight);
		}
		if (HeadYawDegrees != 0.0f && !HeadBones.IsEmpty())
		{
			TurnHead(Output);
		}
		if (Seams)
		{
			PoseSeams(*Seams, Output);
		}
		return true;
	}

	/** The rig is flat, so what rides the head is carried round its axis by hand. */
	void TurnHead(FPoseContext& Output) const
	{
		FMeshPose MeshPose{Output.Pose};
		const FTransform* Head = MeshPose.Find(HeadBones[0]);
		if (!Head)
		{
			return;
		}
		const FVector Axis = Head->GetTranslation();
		const FQuat Turn(FVector::UpVector, FMath::DegreesToRadians(HeadYawDegrees));
		for (const int32 MeshBone : HeadBones)
		{
			if (FTransform* Bone = MeshPose.Find(MeshBone))
			{
				Bone->SetTranslation(Axis + Turn.RotateVector(Bone->GetTranslation() - Axis));
				Bone->SetRotation(Turn * Bone->GetRotation());
			}
		}
	}

	/** Each hinged plate, then each seam ghost, from the evaluated parts: a ghost stands on its source part while their joint holds, riding its island's once
	 *  retail carries them apart. A part the current level of detail drops stands at its reference pose. */
	void PoseSeams(const FAcGarmentSeams& GarmentSeams, FPoseContext& Output)
	{
		const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
		auto PoseOf = [&](int32 Bone)
		{
			const FCompactPoseBoneIndex Compact = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(Bone));
			if (Compact.GetInt() != INDEX_NONE)
			{
				return Output.Pose[Compact];
			}
			return GarmentSeams.Reference.IsValidIndex(Bone) ? GarmentSeams.Reference[Bone] : FTransform::Identity;
		};
		if (MotionSeams != &GarmentSeams)
		{
			HingeMotions.Reset();   // another outfit: its plates start at rest
			MotionSeams = &GarmentSeams;
		}
		bSwinging = GarmentSeams.PoseHinges(PoseOf, FMath::Max(NowSeconds - PosedSeconds, 0.0), HingeMotions, Hinges);
		PosedSeconds = NowSeconds;
		for (int32 Index = 0; Index < Hinges.Num(); ++Index)
		{
			const FCompactPoseBoneIndex Bone = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(GarmentSeams.Hinges[Index].Bone));
			if (Bone.GetInt() != INDEX_NONE)
			{
				Output.Pose[Bone] = Hinges[Index];
			}
		}
		GarmentSeams.Pose(PoseOf, Ghosts);
		for (int32 Index = 0; Index < Ghosts.Num(); ++Index)
		{
			const FCompactPoseBoneIndex Bone = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(GarmentSeams.Ghosts[Index].Bone));
			if (Bone.GetInt() != INDEX_NONE)
			{
				Output.Pose[Bone] = Ghosts[Index];
			}
		}
	}
};

FAnimInstanceProxy* UAcRetainedPartAnimInstance::CreateAnimInstanceProxy()
{
	return new FAcRetainedPartAnimProxy(this);
}

bool UAcRetainedPartAnimInstance::IsSwinging()
{
	return GetProxyOnGameThread<FAcRetainedPartAnimProxy>().bSwinging;
}

bool UAcRetainedPartAnimInstance::SetRetainedParts(int32 FirstPart, const TArray<FTransform>& LocalParts)
{
	FAcRetainedPartAnimProxy& Proxy = GetProxyOnGameThread<FAcRetainedPartAnimProxy>();
	bool bChanged = Proxy.FirstPart != FirstPart || Proxy.LocalParts.Num() != LocalParts.Num();
	for (int32 Index = 0; !bChanged && Index < LocalParts.Num(); ++Index)
	{
		bChanged = !Proxy.LocalParts[Index].Equals(LocalParts[Index], 0.000001);
	}
	if (bChanged)
	{
		Proxy.FirstPart = FirstPart;
		Proxy.LocalParts = LocalParts;
	}
	return bChanged;
}

void UAcRetainedPartAnimInstance::SetClipBlend(const TArray<FTransform>& From, float Weight)
{
	FAcRetainedPartAnimProxy& Proxy = GetProxyOnGameThread<FAcRetainedPartAnimProxy>();
	Proxy.BlendWeight = FMath::Clamp(Weight, 0.0f, 1.0f);
	if (Proxy.BlendWeight <= 0.0f)
	{
		Proxy.BlendFrom.Reset();
	}
	else
	{
		Proxy.BlendFrom = From;
	}
}

void UAcRetainedPartAnimInstance::SetLowerBody(const TArray<FTransform>& Legs, const FAcLowerBodySplit& Split, float Weight)
{
	FAcRetainedPartAnimProxy& Proxy = GetProxyOnGameThread<FAcRetainedPartAnimProxy>();
	Proxy.LegsWeight = Split.IsValid() ? FMath::Clamp(Weight, 0.0f, 1.0f) : 0.0f;
	if (Proxy.LegsWeight <= 0.0f)
	{
		Proxy.Legs.Reset();
		Proxy.LowerBodySplit = FAcLowerBodySplit();
	}
	else
	{
		Proxy.Legs = Legs;
		Proxy.LowerBodySplit = Split;
	}
}

void UAcRetainedPartAnimInstance::SetHeadTurn(TConstArrayView<int32> Bones, float YawDegrees)
{
	FAcRetainedPartAnimProxy& Proxy = GetProxyOnGameThread<FAcRetainedPartAnimProxy>();
	Proxy.HeadBones = TArray<int32>(Bones);
	Proxy.HeadYawDegrees = YawDegrees;
}
